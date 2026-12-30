#include "scripting/jit/Emitter.h"

#include <cmath>
#include <cstring>
#include <math.h>
#include <string_view>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

namespace intrinsics_detail {

bool IsContiguousVec3(const Vec3IntrinsicConfig& cfg) noexcept {
    return cfg.xOffset == 0 && cfg.yOffset == 4 && cfg.zOffset == 8;
}

bool HasSingleParamOfType(asCScriptFunction* callee, int expectedTypeId) noexcept {
    if (callee->GetParamCount() != 1) {
        return false;
    }
    int paramTypeId = 0;
    callee->GetParam(0, &paramTypeId);
    return paramTypeId == expectedTypeId;
}

bool IsVectorValueParam(asCScriptFunction* callee, int vecTypeId) noexcept {
    if (callee->GetParamCount() != 1) {
        return false;
    }
    int paramTypeId = 0;
    asDWORD flags = 0;
    callee->GetParam(0, &paramTypeId, &flags);
    return paramTypeId == vecTypeId && (flags & asTM_INREF) != 0;
}

} // namespace intrinsics_detail

void JitEmitter::EmitEntVarsValidate(const asmjit::x86::Gp& wrapper, const asmjit::x86::Gp& raw, bool forWrite,
                                     const asmjit::Label& slowPath) {
    m_cc.test(wrapper, wrapper);
    m_cc.jz(slowPath);
    m_cc.mov(raw, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.rawPtrOffset),
                                   static_cast<std::uint32_t>(kPtrBytes)));
    m_cc.test(raw, raw);
    m_cc.jz(slowPath);

    if (!m_config.entVars.unchecked) {
        asmjit::x86::Gp epPtr = m_cc.new_gp_ptr("ev_ep_ptr");
        m_cc.mov(epPtr, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.liveEpochPtrOffset),
                                         static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(epPtr, epPtr);
        m_cc.jz(slowPath);
        if constexpr (kPtrBytes == 8) {
            asmjit::x86::Gp epVal = m_cc.new_gp64("ev_ep_val");
            m_cc.mov(epVal, asmjit::x86::qword_ptr(epPtr));
            m_cc.cmp(epVal,
                     asmjit::x86::qword_ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.cachedEpochOffset)));
            m_cc.jne(slowPath);
        } else {
            asmjit::x86::Gp epLo = m_cc.new_gp32("ev_ep_lo");
            asmjit::x86::Gp epHi = m_cc.new_gp32("ev_ep_hi");
            m_cc.mov(epLo, asmjit::x86::dword_ptr(epPtr, 0));
            m_cc.cmp(epLo,
                     asmjit::x86::dword_ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.cachedEpochOffset)));
            m_cc.jne(slowPath);
            m_cc.mov(epHi, asmjit::x86::dword_ptr(epPtr, 4));
            m_cc.cmp(epHi, asmjit::x86::dword_ptr(wrapper,
                                                  static_cast<std::int32_t>(m_config.entVars.cachedEpochOffset) + 4));
            m_cc.jne(slowPath);
        }

        asmjit::x86::Gp freePtr = m_cc.new_gp_ptr("ev_free_ptr");
        m_cc.mov(freePtr, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.liveFreePtrOffset),
                                           static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(freePtr, freePtr);
        m_cc.jz(slowPath);
        m_cc.cmp(asmjit::x86::dword_ptr(freePtr), asmjit::imm(0));
        m_cc.jne(slowPath);

        asmjit::x86::Gp serPtr = m_cc.new_gp_ptr("ev_ser_ptr");
        asmjit::x86::Gp serVal = m_cc.new_gp32("ev_ser_val");
        m_cc.mov(serPtr, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.liveSerialPtrOffset),
                                          static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(serPtr, serPtr);
        m_cc.jz(slowPath);
        m_cc.mov(serVal, asmjit::x86::dword_ptr(serPtr));
        m_cc.cmp(serVal,
                 asmjit::x86::dword_ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.cachedSerialOffset)));
        m_cc.jne(slowPath);

        if (forWrite) {
            asmjit::x86::Gp loadPtr = m_cc.new_gp_ptr("ev_load_ptr");
            asmjit::Label notLoading = m_cc.new_label();
            m_cc.mov(loadPtr, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.isLoadingPtrOffset),
                                               static_cast<std::uint32_t>(kPtrBytes)));
            m_cc.test(loadPtr, loadPtr);
            m_cc.jz(notLoading);
            m_cc.cmp(asmjit::x86::byte_ptr(loadPtr), asmjit::imm(0));
            m_cc.jne(slowPath);
            m_cc.bind(notLoading);
        }
    }
}

void JitEmitter::EmitSysFuncSlowPath(const asDWORD* ip, asDWORD funcId, const asmjit::Label& done) {
    EmitFlushSp();
    asmjit::x86::Gp stop = m_cc.new_gp32("intr_stop");
    asmjit::InvokeNode* call = nullptr;
    m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallSysFunc),
                asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
    call->set_arg(0, m_regsPtr);
    call->set_arg(1, asmjit::imm(ip));
    call->set_arg(2, asmjit::imm(funcId));
    call->set_ret(0, stop);
    EmitReturnIfNonZero(stop);
    EmitReloadRegs();
    m_cc.jmp(done);
}

bool JitEmitter::TryEmitHl1Intrinsic(std::size_t index, const DecodedInst& inst, asCScriptFunction* callee) {
    (void)index;
    const asDWORD* ip = m_bc + inst.wordOffset;
    const asDWORD funcId = ReadBcDWordArg(ip, 1);

    if (m_config.mathIntrinsic && !m_mathIntrinsicMap.empty() && callee->GetObjectType() == nullptr &&
        callee->sysFuncIntf != nullptr && callee->GetName() != nullptr &&
        (callee->GetNamespace() == nullptr || callee->GetNamespace()[0] == '\0')) {
        const auto it = m_mathIntrinsicMap.find(callee->GetName());
        if (it != m_mathIntrinsicMap.end()) {
            const MathIntrinsicEntry& entry = m_config.mathIntrinsics[it->second];
            const asPWORD fnAddr = FuncPtrToUInt(callee->sysFuncIntf->func);
            if (entry.funcPtr != fnAddr) {
                return false;
            }
            const MathIntrinsicKind kind = entry.kind;
            auto isUnaryFloat = [&]() {
                if (callee->GetParamCount() != 1 || callee->GetReturnTypeId() != asTYPEID_FLOAT)
                    return false;
                int p0 = 0;
                callee->GetParam(0, &p0);
                return p0 == asTYPEID_FLOAT;
            };
            auto isUnaryDouble = [&]() {
                if (callee->GetParamCount() != 1 || callee->GetReturnTypeId() != asTYPEID_DOUBLE)
                    return false;
                int p0 = 0;
                callee->GetParam(0, &p0);
                return p0 == asTYPEID_DOUBLE;
            };
            auto isBinaryFloat = [&]() {
                if (callee->GetParamCount() != 2 || callee->GetReturnTypeId() != asTYPEID_FLOAT)
                    return false;
                int p0 = 0, p1 = 0;
                callee->GetParam(0, &p0);
                callee->GetParam(1, &p1);
                return p0 == asTYPEID_FLOAT && p1 == asTYPEID_FLOAT;
            };
            if (kind == MathIntrinsicKind::SqrtClampZeroF32 && isUnaryFloat()) {
                asmjit::x86::Vec x = m_cc.new_xmm("sqrt_x");
                asmjit::x86::Vec zero = m_cc.new_xmm("sqrt_zero");
                asmjit::x86::Vec posZero = m_cc.new_xmm("sqrt_pzero");
                m_cc.movss(x, SpSlot(0, 4));
                m_cc.add(m_spPtr, asmjit::imm(4));
                m_cc.xorps(zero, zero);
                m_cc.xorps(posZero, posZero);
                // MAXSS(+0, -0) yields -0 and MAXSS(+0, NaN) yields NaN; adding +0 normalizes -0 to +0.
                m_cc.maxss(zero, x);
                m_cc.addss(zero, posZero);
                m_cc.sqrtss(zero, zero);
                m_cc.movss(RegPtr(kRegValueRegister, 4), zero);
                return true;
            }
            if (kind == MathIntrinsicKind::SqrtF64 && isUnaryDouble()) {
                asmjit::x86::Vec x = m_cc.new_xmm("sqrtd_x");
                asmjit::x86::Vec zero = m_cc.new_xmm("sqrtd_zero");
                asmjit::x86::Vec posZero = m_cc.new_xmm("sqrtd_pzero");
                m_cc.movsd(x, SpSlot(0, 8));
                m_cc.add(m_spPtr, asmjit::imm(8));
                m_cc.xorpd(zero, zero);
                m_cc.xorpd(posZero, posZero);
                m_cc.maxsd(zero, x);
                m_cc.addsd(zero, posZero);
                m_cc.sqrtsd(zero, zero);
                m_cc.movsd(RegPtr(kRegValueRegister, 8), zero);
                return true;
            }
            if (kind == MathIntrinsicKind::FabsF32 && isUnaryFloat()) {
                asmjit::x86::Gp bits = m_cc.new_gp32("fabs_bits");
                m_cc.mov(bits, SpSlot(0, 4));
                m_cc.add(m_spPtr, asmjit::imm(4));
                m_cc.and_(bits, asmjit::imm(0x7FFFFFFFu));
                m_cc.mov(RegPtr(kRegValueRegister, 4), bits);
                return true;
            }
            if (kind == MathIntrinsicKind::SinF32 && isUnaryFloat()) {
                asmjit::x86::Vec x = m_cc.new_xmm("sin_x");
                asmjit::x86::Vec r = m_cc.new_xmm("sin_r");
                m_cc.movss(x, SpSlot(0, 4));
                m_cc.add(m_spPtr, asmjit::imm(4));
                EmitFlushSp();
                asmjit::InvokeNode* call = nullptr;
                m_cc.invoke(asmjit::Out(call), asmjit::imm(static_cast<float (*)(float)>(&::sinf)),
                            asmjit::FuncSignature::build<float, float>());
                call->set_arg(0, x);
                call->set_ret(0, r);
                m_cc.movss(RegPtr(kRegValueRegister, 4), r);
                return true;
            }
            if (kind == MathIntrinsicKind::CosF32 && isUnaryFloat()) {
                asmjit::x86::Vec x = m_cc.new_xmm("cos_x");
                asmjit::x86::Vec r = m_cc.new_xmm("cos_r");
                m_cc.movss(x, SpSlot(0, 4));
                m_cc.add(m_spPtr, asmjit::imm(4));
                EmitFlushSp();
                asmjit::InvokeNode* call = nullptr;
                m_cc.invoke(asmjit::Out(call), asmjit::imm(static_cast<float (*)(float)>(&::cosf)),
                            asmjit::FuncSignature::build<float, float>());
                call->set_arg(0, x);
                call->set_ret(0, r);
                m_cc.movss(RegPtr(kRegValueRegister, 4), r);
                return true;
            }
            if (kind == MathIntrinsicKind::Atan2F32 && isBinaryFloat()) {
                asmjit::x86::Vec y = m_cc.new_xmm("at_y");
                asmjit::x86::Vec x = m_cc.new_xmm("at_x");
                asmjit::x86::Vec r = m_cc.new_xmm("at_r");
                m_cc.movss(y, SpSlot(0, 4));
                m_cc.movss(x, SpSlot(4, 4));
                m_cc.add(m_spPtr, asmjit::imm(8));
                EmitFlushSp();
                asmjit::InvokeNode* call = nullptr;
                m_cc.invoke(asmjit::Out(call), asmjit::imm(static_cast<float (*)(float, float)>(&::atan2f)),
                            asmjit::FuncSignature::build<float, float, float>());
                call->set_arg(0, y);
                call->set_arg(1, x);
                call->set_ret(0, r);
                m_cc.movss(RegPtr(kRegValueRegister, 4), r);
                return true;
            }
            if ((kind == MathIntrinsicKind::FloorF32 || kind == MathIntrinsicKind::CeilF32) && isUnaryFloat()) {
                asmjit::x86::Vec x = m_cc.new_xmm("rnd_x");
                m_cc.movss(x, SpSlot(0, 4));
                m_cc.add(m_spPtr, asmjit::imm(4));
                if (m_useSse41) {
                    const std::uint8_t mode = (kind == MathIntrinsicKind::FloorF32) ? 0x09u : 0x0Au;
                    m_cc.roundss(x, x, asmjit::imm(mode));
                } else {
                    auto fnPtr = (kind == MathIntrinsicKind::FloorF32) ? static_cast<float (*)(float)>(&::floorf)
                                                                       : static_cast<float (*)(float)>(&::ceilf);
                    asmjit::x86::Vec r = m_cc.new_xmm("rnd_r");
                    EmitFlushSp();
                    asmjit::InvokeNode* call = nullptr;
                    m_cc.invoke(asmjit::Out(call), asmjit::imm(fnPtr), asmjit::FuncSignature::build<float, float>());
                    call->set_arg(0, x);
                    call->set_ret(0, r);
                    x = r;
                }
                m_cc.movss(RegPtr(kRegValueRegister, 4), x);
                return true;
            }
        }
    }

    if (m_config.podCtorIntrinsic && !m_config.podCtors.empty() && callee->GetObjectType() != nullptr) {
        asITypeInfo* objType = callee->GetObjectType();
        const char* objNs = objType->GetNamespace();
        const char* objName = objType->GetName();
        auto* asObjType = static_cast<asCObjectType*>(objType);
        if (objName != nullptr && (objNs == nullptr || objNs[0] == '\0') &&
            asObjType->beh.constructors.Exists(callee->id)) {
            for (const auto& entry : m_config.podCtors) {
                if (entry.typeName != objName || entry.sizeBytes == 0 || (entry.sizeBytes % 4) != 0) {
                    continue;
                }
                if (entry.kind == PodCtorKind::ZeroInit && callee->GetParamCount() == 0) {
                    asmjit::x86::Gp self = m_cc.new_gp_ptr("pod_self");
                    asmjit::Label slow = m_cc.new_label();
                    asmjit::Label done = m_cc.new_label();
                    m_cc.mov(self, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                    m_cc.test(self, self);
                    m_cc.jz(slow);
                    m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                    for (std::uint32_t off = 0; off < entry.sizeBytes; off += 4) {
                        m_cc.mov(asmjit::x86::dword_ptr(self, static_cast<std::int32_t>(off)), asmjit::imm(0));
                    }
                    m_cc.jmp(done);
                    m_cc.bind(slow);
                    EmitSysFuncSlowPath(ip, funcId, done);
                    m_cc.bind(done);
                    return true;
                }
                if ((entry.kind == PodCtorKind::FillInt32 || entry.kind == PodCtorKind::FirstWordAndZero) &&
                    callee->GetParamCount() == 0) {
                    asmjit::x86::Gp self = m_cc.new_gp_ptr("pod_fself");
                    asmjit::Label slow = m_cc.new_label();
                    asmjit::Label done = m_cc.new_label();
                    m_cc.mov(self, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                    m_cc.test(self, self);
                    m_cc.jz(slow);
                    m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                    m_cc.mov(asmjit::x86::dword_ptr(self, 0), asmjit::imm(static_cast<asDWORD>(entry.fillValue)));
                    const std::uint32_t rest =
                        (entry.kind == PodCtorKind::FillInt32) ? static_cast<std::uint32_t>(entry.fillValue) : 0u;
                    for (std::uint32_t off = 4; off < entry.sizeBytes; off += 4) {
                        m_cc.mov(asmjit::x86::dword_ptr(self, static_cast<std::int32_t>(off)), asmjit::imm(rest));
                    }
                    m_cc.jmp(done);
                    m_cc.bind(slow);
                    EmitSysFuncSlowPath(ip, funcId, done);
                    m_cc.bind(done);
                    return true;
                }
                if (entry.kind == PodCtorKind::Vec3XYZ && callee->GetParamCount() == 3) {
                    int t0 = 0, t1 = 0, t2 = 0;
                    callee->GetParam(0, &t0);
                    callee->GetParam(1, &t1);
                    callee->GetParam(2, &t2);
                    if (t0 == asTYPEID_FLOAT && t1 == asTYPEID_FLOAT && t2 == asTYPEID_FLOAT) {
                        asmjit::x86::Gp self = m_cc.new_gp_ptr("pod_vself");
                        asmjit::x86::Gp vx = m_cc.new_gp32("pod_vx");
                        asmjit::x86::Gp vy = m_cc.new_gp32("pod_vy");
                        asmjit::x86::Gp vz = m_cc.new_gp32("pod_vz");
                        asmjit::Label slow = m_cc.new_label();
                        asmjit::Label done = m_cc.new_label();
                        m_cc.mov(self, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        m_cc.test(self, self);
                        m_cc.jz(slow);
                        m_cc.mov(vx, SpSlot(static_cast<int>(kPtrBytes), 4));
                        m_cc.mov(vy, SpSlot(static_cast<int>(kPtrBytes) + 4, 4));
                        m_cc.mov(vz, SpSlot(static_cast<int>(kPtrBytes) + 8, 4));
                        m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes + 12)));
                        m_cc.mov(asmjit::x86::dword_ptr(self, static_cast<std::int32_t>(m_config.vec3.xOffset)), vx);
                        m_cc.mov(asmjit::x86::dword_ptr(self, static_cast<std::int32_t>(m_config.vec3.yOffset)), vy);
                        m_cc.mov(asmjit::x86::dword_ptr(self, static_cast<std::int32_t>(m_config.vec3.zOffset)), vz);
                        m_cc.jmp(done);
                        m_cc.bind(slow);
                        EmitSysFuncSlowPath(ip, funcId, done);
                        m_cc.bind(done);
                        return true;
                    }
                }
                if (entry.kind == PodCtorKind::IntFloat && callee->GetParamCount() == 2 && entry.sizeBytes >= 8) {
                    int t0 = 0, t1 = 0;
                    callee->GetParam(0, &t0);
                    callee->GetParam(1, &t1);
                    if (t0 == asTYPEID_INT32 && t1 == asTYPEID_FLOAT) {
                        asmjit::x86::Gp self = m_cc.new_gp_ptr("pod_ifself");
                        asmjit::x86::Gp i0 = m_cc.new_gp32("pod_if0");
                        asmjit::x86::Gp f1 = m_cc.new_gp32("pod_if1");
                        asmjit::Label slow = m_cc.new_label();
                        asmjit::Label done = m_cc.new_label();
                        m_cc.mov(self, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        m_cc.test(self, self);
                        m_cc.jz(slow);
                        m_cc.mov(i0, SpSlot(static_cast<int>(kPtrBytes), 4));
                        m_cc.mov(f1, SpSlot(static_cast<int>(kPtrBytes) + 4, 4));
                        m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes + 8)));
                        m_cc.mov(asmjit::x86::dword_ptr(self, 0), i0);
                        m_cc.mov(asmjit::x86::dword_ptr(self, 4), f1);
                        m_cc.jmp(done);
                        m_cc.bind(slow);
                        EmitSysFuncSlowPath(ip, funcId, done);
                        m_cc.bind(done);
                        return true;
                    }
                }
            }
        }
    }

    if (m_config.vec3Intrinsic && m_config.vec3.IsValid() && callee->GetObjectType() != nullptr) {
        asITypeInfo* objType = callee->GetObjectType();
        const char* objName = objType->GetName();
        const char* name = callee->GetName();
        if (objName != nullptr && name != nullptr && m_config.vec3.typeName == objName) {
            const std::string_view fnName(name);
            const int vecTypeId = objType->GetTypeId();
            const std::int32_t ox = static_cast<std::int32_t>(m_config.vec3.xOffset);
            const std::int32_t oy = static_cast<std::int32_t>(m_config.vec3.yOffset);
            const std::int32_t oz = static_cast<std::int32_t>(m_config.vec3.zOffset);
            const bool retOnStack = callee->DoesReturnOnStack();

            auto loadVec = [&](const asmjit::x86::Vec& dst, const asmjit::x86::Gp& base) {
                if (m_useSse41 && intrinsics_detail::IsContiguousVec3(m_config.vec3)) {
                    asmjit::x86::Vec vz = m_cc.new_xmm("vz_ld");
                    m_cc.movq(dst, asmjit::x86::qword_ptr(base, 0));
                    m_cc.movss(vz, asmjit::x86::dword_ptr(base, 8));
                    m_cc.insertps(dst, vz, asmjit::imm(0x20));
                } else {
                    asmjit::x86::Vec vy = m_cc.new_xmm("vy_ld");
                    asmjit::x86::Vec vz = m_cc.new_xmm("vz_ld");
                    m_cc.movss(dst, asmjit::x86::dword_ptr(base, ox));
                    m_cc.movss(vy, asmjit::x86::dword_ptr(base, oy));
                    m_cc.movss(vz, asmjit::x86::dword_ptr(base, oz));
                    m_cc.unpcklps(dst, vy);
                    m_cc.movlhps(dst, vz);
                }
            };
            auto storeVec = [&](const asmjit::x86::Gp& dstPtr, const asmjit::x86::Vec& src) {
                if (intrinsics_detail::IsContiguousVec3(m_config.vec3)) {
                    asmjit::x86::Vec hi = m_cc.new_xmm("v_st_hi");
                    m_cc.movq(asmjit::x86::qword_ptr(dstPtr, 0), src);
                    m_cc.pshufd(hi, src, asmjit::imm(0xAA));
                    m_cc.movss(asmjit::x86::dword_ptr(dstPtr, 8), hi);
                } else {
                    asmjit::x86::Vec vy = m_cc.new_xmm("vy_st");
                    asmjit::x86::Vec vz = m_cc.new_xmm("vz_st");
                    m_cc.pshufd(vy, src, asmjit::imm(0x55));
                    m_cc.pshufd(vz, src, asmjit::imm(0xAA));
                    m_cc.movss(asmjit::x86::dword_ptr(dstPtr, ox), src);
                    m_cc.movss(asmjit::x86::dword_ptr(dstPtr, oy), vy);
                    m_cc.movss(asmjit::x86::dword_ptr(dstPtr, oz), vz);
                }
            };

            if ((fnName == "Length" || fnName == "Length2D") && callee->GetParamCount() == 0 &&
                callee->GetReturnTypeId() == asTYPEID_FLOAT) {
                asmjit::x86::Gp a = m_cc.new_gp_ptr("v_a");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jz(slow);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                if (m_useSse41 && fnName == "Length" && intrinsics_detail::IsContiguousVec3(m_config.vec3)) {
                    asmjit::x86::Vec v = m_cc.new_xmm("v_len");
                    loadVec(v, a);
                    m_cc.dpps(v, v, asmjit::imm(0x71));
                    m_cc.sqrtss(v, v);
                    m_cc.movss(RegPtr(kRegValueRegister, 4), v);
                } else {
                    asmjit::x86::Vec vx = m_cc.new_xmm("v_x");
                    asmjit::x86::Vec vy = m_cc.new_xmm("v_y");
                    m_cc.movss(vx, asmjit::x86::dword_ptr(a, ox));
                    m_cc.mulss(vx, vx);
                    m_cc.movss(vy, asmjit::x86::dword_ptr(a, oy));
                    m_cc.mulss(vy, vy);
                    m_cc.addss(vx, vy);
                    if (fnName == "Length") {
                        asmjit::x86::Vec vz = m_cc.new_xmm("v_z");
                        m_cc.movss(vz, asmjit::x86::dword_ptr(a, oz));
                        m_cc.mulss(vz, vz);
                        m_cc.addss(vx, vz);
                    }
                    m_cc.sqrtss(vx, vx);
                    m_cc.movss(RegPtr(kRegValueRegister, 4), vx);
                }
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }

            if (fnName == "DotProduct" && callee->GetReturnTypeId() == asTYPEID_FLOAT &&
                intrinsics_detail::IsVectorValueParam(callee, vecTypeId)) {
                asmjit::x86::Gp a = m_cc.new_gp_ptr("vd_a");
                asmjit::x86::Gp b = m_cc.new_gp_ptr("vd_b");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.mov(b, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jz(slow);
                m_cc.test(b, b);
                m_cc.jz(slow);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 2)));
                if (m_useSse41 && intrinsics_detail::IsContiguousVec3(m_config.vec3)) {
                    asmjit::x86::Vec va = m_cc.new_xmm("vd_va");
                    asmjit::x86::Vec vb = m_cc.new_xmm("vd_vb");
                    loadVec(va, a);
                    loadVec(vb, b);
                    m_cc.dpps(va, vb, asmjit::imm(0x71));
                    m_cc.movss(RegPtr(kRegValueRegister, 4), va);
                } else {
                    asmjit::x86::Vec ax = m_cc.new_xmm("vd_ax");
                    asmjit::x86::Vec ay = m_cc.new_xmm("vd_ay");
                    asmjit::x86::Vec az = m_cc.new_xmm("vd_az");
                    m_cc.movss(ax, asmjit::x86::dword_ptr(a, ox));
                    m_cc.mulss(ax, asmjit::x86::dword_ptr(b, ox));
                    m_cc.movss(ay, asmjit::x86::dword_ptr(a, oy));
                    m_cc.mulss(ay, asmjit::x86::dword_ptr(b, oy));
                    m_cc.movss(az, asmjit::x86::dword_ptr(a, oz));
                    m_cc.mulss(az, asmjit::x86::dword_ptr(b, oz));
                    m_cc.addss(ax, ay);
                    m_cc.addss(ax, az);
                    m_cc.movss(RegPtr(kRegValueRegister, 4), ax);
                }
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }

            if ((fnName == "opAdd" || fnName == "opSub") && retOnStack && callee->GetReturnTypeId() == vecTypeId &&
                intrinsics_detail::IsVectorValueParam(callee, vecTypeId)) {
                asmjit::x86::Gp a = m_cc.new_gp_ptr("vop_a");
                asmjit::x86::Gp retPtr = m_cc.new_gp_ptr("vop_ret");
                asmjit::x86::Gp b = m_cc.new_gp_ptr("vop_b");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.mov(retPtr, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.mov(b, SpSlot(static_cast<int>(kPtrBytes * 2), static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jz(slow);
                m_cc.test(retPtr, retPtr);
                m_cc.jz(slow);
                m_cc.test(b, b);
                m_cc.jz(slow);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 3)));
                m_cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::x86::Vec va = m_cc.new_xmm("vop_va");
                asmjit::x86::Vec vb = m_cc.new_xmm("vop_vb");
                loadVec(va, a);
                loadVec(vb, b);
                if (m_useAvx) {
                    if (fnName == "opAdd") {
                        m_cc.vaddps(va, va, vb);
                    } else {
                        m_cc.vsubps(va, va, vb);
                    }
                } else {
                    if (fnName == "opAdd") {
                        m_cc.addps(va, vb);
                    } else {
                        m_cc.subps(va, vb);
                    }
                }
                storeVec(retPtr, va);
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }

            if ((fnName == "opMul" || fnName == "opMul_r" || fnName == "opDiv") && retOnStack &&
                callee->GetReturnTypeId() == vecTypeId &&
                intrinsics_detail::HasSingleParamOfType(callee, asTYPEID_FLOAT)) {
                asmjit::x86::Gp a = m_cc.new_gp_ptr("vms_a");
                asmjit::x86::Gp retPtr = m_cc.new_gp_ptr("vms_ret");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.mov(retPtr, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jz(slow);
                m_cc.test(retPtr, retPtr);
                m_cc.jz(slow);
                asmjit::x86::Vec s = m_cc.new_xmm("vms_s");
                m_cc.movss(s, SpSlot(static_cast<int>(kPtrBytes * 2), 4));
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 2 + 4)));
                m_cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::x86::Vec va = m_cc.new_xmm("vms_va");
                loadVec(va, a);
                m_cc.shufps(s, s, asmjit::imm(0x00));
                if (m_useAvx) {
                    if (fnName == "opDiv") {
                        m_cc.vdivps(va, va, s);
                    } else {
                        m_cc.vmulps(va, va, s);
                    }
                } else {
                    if (fnName == "opDiv") {
                        m_cc.divps(va, s);
                    } else {
                        m_cc.mulps(va, s);
                    }
                }
                storeVec(retPtr, va);
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }

            if (fnName == "opNeg" && retOnStack && callee->GetParamCount() == 0 &&
                callee->GetReturnTypeId() == vecTypeId) {
                asmjit::x86::Gp a = m_cc.new_gp_ptr("vneg_a");
                asmjit::x86::Gp retPtr = m_cc.new_gp_ptr("vneg_ret");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.mov(retPtr, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jz(slow);
                m_cc.test(retPtr, retPtr);
                m_cc.jz(slow);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 2)));
                m_cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::x86::Gp sx = m_cc.new_gp32("vn_x");
                asmjit::x86::Gp sy = m_cc.new_gp32("vn_y");
                asmjit::x86::Gp sz = m_cc.new_gp32("vn_z");
                m_cc.mov(sx, asmjit::x86::dword_ptr(a, ox));
                m_cc.mov(sy, asmjit::x86::dword_ptr(a, oy));
                m_cc.mov(sz, asmjit::x86::dword_ptr(a, oz));
                m_cc.xor_(sx, asmjit::imm(0x80000000u));
                m_cc.xor_(sy, asmjit::imm(0x80000000u));
                m_cc.xor_(sz, asmjit::imm(0x80000000u));
                m_cc.mov(asmjit::x86::dword_ptr(retPtr, ox), sx);
                m_cc.mov(asmjit::x86::dword_ptr(retPtr, oy), sy);
                m_cc.mov(asmjit::x86::dword_ptr(retPtr, oz), sz);
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }

            if (fnName == "opEquals" && callee->GetReturnTypeId() == asTYPEID_BOOL &&
                intrinsics_detail::IsVectorValueParam(callee, vecTypeId)) {
                asmjit::x86::Gp a = m_cc.new_gp_ptr("veq_a");
                asmjit::x86::Gp b = m_cc.new_gp_ptr("veq_b");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label notEq = m_cc.new_label();
                asmjit::Label eqDone = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.mov(b, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jz(slow);
                m_cc.test(b, b);
                m_cc.jz(slow);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 2)));
                asmjit::x86::Vec va = m_cc.new_xmm("veq_va");
                m_cc.movss(va, asmjit::x86::dword_ptr(a, ox));
                m_cc.ucomiss(va, asmjit::x86::dword_ptr(b, ox));
                m_cc.jp(notEq);
                m_cc.jne(notEq);
                m_cc.movss(va, asmjit::x86::dword_ptr(a, oy));
                m_cc.ucomiss(va, asmjit::x86::dword_ptr(b, oy));
                m_cc.jp(notEq);
                m_cc.jne(notEq);
                m_cc.movss(va, asmjit::x86::dword_ptr(a, oz));
                m_cc.ucomiss(va, asmjit::x86::dword_ptr(b, oz));
                m_cc.jp(notEq);
                m_cc.jne(notEq);
                m_cc.mov(RegPtr(kRegValueRegister, 4), asmjit::imm(1));
                m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                m_cc.jmp(eqDone);
                m_cc.bind(notEq);
                m_cc.mov(RegPtr(kRegValueRegister, 4), asmjit::imm(0));
                m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                m_cc.bind(eqDone);
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }

            if (fnName == "Normalize" && retOnStack && callee->GetParamCount() == 0 &&
                callee->GetReturnTypeId() == vecTypeId) {
                asmjit::x86::Gp a = m_cc.new_gp_ptr("vnrm_a");
                asmjit::x86::Gp retPtr = m_cc.new_gp_ptr("vnrm_ret");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label zeroLen = m_cc.new_label();
                asmjit::Label normDone = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.mov(retPtr, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jz(slow);
                m_cc.test(retPtr, retPtr);
                m_cc.jz(slow);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 2)));
                m_cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::x86::Vec va = m_cc.new_xmm("vnrm_va");
                asmjit::x86::Vec len = m_cc.new_xmm("vnrm_len");
                asmjit::x86::Vec zero = m_cc.new_xmm("vnrm_z");
                loadVec(va, a);
                if (m_useSse41 && intrinsics_detail::IsContiguousVec3(m_config.vec3)) {
                    m_cc.movaps(len, va);
                    m_cc.dpps(len, len, asmjit::imm(0x71));
                    m_cc.sqrtss(len, len);
                } else {
                    asmjit::x86::Vec vx = m_cc.new_xmm("vn_x");
                    asmjit::x86::Vec vy = m_cc.new_xmm("vn_y");
                    asmjit::x86::Vec vz = m_cc.new_xmm("vn_z");
                    m_cc.movss(vx, asmjit::x86::dword_ptr(a, ox));
                    m_cc.mulss(vx, vx);
                    m_cc.movss(vy, asmjit::x86::dword_ptr(a, oy));
                    m_cc.mulss(vy, vy);
                    m_cc.movss(vz, asmjit::x86::dword_ptr(a, oz));
                    m_cc.mulss(vz, vz);
                    m_cc.addss(vx, vy);
                    m_cc.addss(vx, vz);
                    m_cc.sqrtss(len, vx);
                }
                m_cc.xorps(zero, zero);
                m_cc.ucomiss(len, zero);
                m_cc.jp(zeroLen);
                m_cc.jbe(zeroLen);
                asmjit::x86::Gp oneBits = m_cc.new_gp32("vnrm_1");
                asmjit::x86::Vec inv = m_cc.new_xmm("vnrm_inv");
                m_cc.mov(oneBits, asmjit::imm(0x3F800000u));
                m_cc.movd(inv, oneBits);
                m_cc.divss(inv, len);
                m_cc.shufps(inv, inv, asmjit::imm(0x00));
                m_cc.mulps(va, inv);
                storeVec(retPtr, va);
                m_cc.jmp(normDone);
                m_cc.bind(zeroLen);
                m_cc.mov(asmjit::x86::dword_ptr(retPtr, ox), asmjit::imm(0));
                m_cc.mov(asmjit::x86::dword_ptr(retPtr, oy), asmjit::imm(0));
                m_cc.mov(asmjit::x86::dword_ptr(retPtr, oz), asmjit::imm(0));
                m_cc.bind(normDone);
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }
        }
    }

    if (m_config.arrayAccessFastPath && m_config.arrayAccess.IsValid()) {
        asITypeInfo* objType = callee->GetObjectType();
        if (objType != nullptr && objType->GetSubTypeCount() == 1) {
            const char* objName = objType->GetName();
            const char* objNs = objType->GetNamespace();
            const char* name = callee->GetName();
            const std::string_view nsView(objNs != nullptr ? objNs : "");
            if (objName != nullptr && name != nullptr && m_config.arrayAccess.templateName == objName &&
                m_config.arrayAccess.templateNamespace == nsView && m_config.arrayAccess.indexMethod == name &&
                callee->GetParamCount() == 1 && callee->GetReturnTypeId() != asTYPEID_VOID) {
                asDWORD flags = 0;
                const int retTypeId = callee->GetReturnTypeId(&flags);
                if ((flags & asTM_INOUTREF) != 0) {
                    const int elemSize = m_engine->GetSizeOfPrimitiveType(retTypeId);
                    const bool isHandle = (retTypeId & asTYPEID_OBJHANDLE) != 0;
                    const int stride = isHandle ? static_cast<int>(kPtrBytes) : elemSize;
                    if (stride == 1 || stride == 2 || stride == 4 || stride == 8) {
                        asmjit::x86::Gp arr = m_cc.new_gp_ptr("arr_ptr");
                        asmjit::x86::Gp idx = m_cc.new_gp32("arr_idx");
                        asmjit::x86::Gp buf = m_cc.new_gp_ptr("arr_buf");
                        asmjit::x86::Gp cnt = m_cc.new_gp32("arr_cnt");
                        asmjit::Label ok = m_cc.new_label();
                        asmjit::Label nullObj = m_cc.new_label();
                        asmjit::Label oob = m_cc.new_label();
                        asmjit::Label done = m_cc.new_label();

                        m_cc.mov(arr, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        m_cc.mov(idx, SpSlot(static_cast<int>(kPtrBytes), 4));
                        m_cc.test(arr, arr);
                        m_cc.jz(nullObj);
                        m_cc.mov(buf,
                                 asmjit::x86::ptr(arr, static_cast<std::int32_t>(m_config.arrayAccess.bufferOffset),
                                                  static_cast<std::uint32_t>(kPtrBytes)));
                        m_cc.test(buf, buf);
                        m_cc.jz(oob);
                        m_cc.mov(cnt, asmjit::x86::dword_ptr(
                                          buf, static_cast<std::int32_t>(m_config.arrayAccess.countOffset)));
                        m_cc.cmp(idx, cnt);
                        m_cc.jb(ok);

                        m_cc.bind(oob);
                        EmitFlushSp();
                        asmjit::InvokeNode* oobCall = nullptr;
                        m_cc.invoke(asmjit::Out(oobCall), asmjit::imm(&JitArrayOutOfBounds),
                                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                        oobCall->set_arg(0, m_regsPtr);
                        oobCall->set_arg(1, asmjit::imm(ip));
                        m_cc.jmp(m_exitLabel);

                        m_cc.bind(nullObj);
                        EmitFlushSp();
                        asmjit::InvokeNode* nullCall = nullptr;
                        m_cc.invoke(asmjit::Out(nullCall), asmjit::imm(&JitChkRef),
                                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                        nullCall->set_arg(0, m_regsPtr);
                        nullCall->set_arg(1, asmjit::imm(ip));
                        m_cc.jmp(m_exitLabel);

                        m_cc.bind(ok);
                        m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes + 4)));
                        asmjit::x86::Gp idxZ = m_cc.new_gp_ptr("arr_idxz");
                        if constexpr (kPtrBytes == 8) {
                            m_cc.mov(idxZ.r32(), idx);
                        } else {
                            m_cc.mov(idxZ, idx);
                        }
                        if (stride > 1) {
                            m_cc.imul(idxZ, idxZ, asmjit::imm(stride));
                        }
                        m_cc.add(buf, asmjit::imm(static_cast<std::int32_t>(m_config.arrayAccess.dataOffset)));
                        m_cc.add(buf, idxZ);
                        m_cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), buf);
                        m_cc.bind(done);
                        return true;
                    }
                }
            }
        }
    }

    if (m_config.entVars.IsValid()) {
        asITypeInfo* objType = callee->GetObjectType();
        if (objType != nullptr && m_config.entVars.typeName == objType->GetName()) {
            auto* asObjType = static_cast<asCObjectType*>(objType);
            if (m_config.entVars.inlineRefcount && callee->id == asObjType->beh.addref) {
                asmjit::x86::Gp obj = m_cc.new_gp_ptr("ev_ar_obj");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(obj, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(obj, obj);
                m_cc.jz(slow);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                m_cc.inc(asmjit::x86::dword_ptr(obj, static_cast<std::int32_t>(m_config.entVars.refCountOffset)));
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }
            if (m_config.entVars.inlineRefcount && callee->id == asObjType->beh.release) {
                asmjit::x86::Gp obj = m_cc.new_gp_ptr("ev_rel_obj");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(obj, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(obj, obj);
                m_cc.jz(slow);
                // Delegate refCount == 1 to Release() so the final decrement deletes cleanly.
                m_cc.cmp(asmjit::x86::dword_ptr(obj, static_cast<std::int32_t>(m_config.entVars.refCountOffset)),
                         asmjit::imm(1));
                m_cc.jle(slow);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                m_cc.dec(asmjit::x86::dword_ptr(obj, static_cast<std::int32_t>(m_config.entVars.refCountOffset)));
                m_cc.jmp(done);
                m_cc.bind(slow);
                EmitSysFuncSlowPath(ip, funcId, done);
                m_cc.bind(done);
                return true;
            }

            const char* name = callee->GetName();
            if (name != nullptr) {
                const auto it = m_entVarsFieldMap.find(name);
                if (it != m_entVarsFieldMap.end()) {
                    const auto& field = m_config.entVars.fields[it->second];
                    const bool isScalarGet =
                        (field.kind == EntVarsFieldKind::FloatGet || field.kind == EntVarsFieldKind::IntGet) &&
                        callee->GetParamCount() == 0;
                    const bool isScalarSet =
                        (field.kind == EntVarsFieldKind::FloatSet || field.kind == EntVarsFieldKind::IntSet) &&
                        callee->GetParamCount() == 1;
                    const bool isVecGet = (field.kind == EntVarsFieldKind::VecGet) && callee->GetParamCount() == 0 &&
                                          callee->DoesReturnOnStack();
                    const bool isVecSet = (field.kind == EntVarsFieldKind::VecSet) && callee->GetParamCount() == 1;
                    if (isScalarGet || isScalarSet || isVecGet || isVecSet) {
                        asmjit::x86::Gp wrapper = m_cc.new_gp_ptr("ev_wrap");
                        asmjit::x86::Gp raw = m_cc.new_gp_ptr("ev_raw");
                        asmjit::Label slowPath = m_cc.new_label();
                        asmjit::Label done = m_cc.new_label();

                        m_cc.mov(wrapper, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        EmitEntVarsValidate(wrapper, raw, isScalarSet || isVecSet, slowPath);

                        if (isScalarSet) {
                            asmjit::x86::Gp val = m_cc.new_gp32("ev_sval");
                            m_cc.mov(val, SpSlot(static_cast<int>(kPtrBytes), 4));
                            m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes + 4)));
                            m_cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(field.rawOffset)), val);
                        } else if (isScalarGet) {
                            m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                            asmjit::x86::Gp val = m_cc.new_gp32("ev_gval");
                            m_cc.mov(val, asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(field.rawOffset)));
                            m_cc.mov(RegPtr(kRegValueRegister, 4), val);
                            m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                        } else if (isVecGet) {
                            asmjit::x86::Gp retPtr = m_cc.new_gp_ptr("ev_vret");
                            m_cc.mov(retPtr,
                                     SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                            m_cc.test(retPtr, retPtr);
                            m_cc.jz(slowPath);
                            m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 2)));
                            m_cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                            asmjit::x86::Vec lo = m_cc.new_xmm("ev_vlo");
                            asmjit::x86::Gp z = m_cc.new_gp32("ev_vz");
                            m_cc.movq(lo, asmjit::x86::qword_ptr(raw, static_cast<std::int32_t>(field.rawOffset)));
                            m_cc.mov(z, asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(field.rawOffset) + 8));
                            m_cc.movq(asmjit::x86::qword_ptr(retPtr, 0), lo);
                            m_cc.mov(asmjit::x86::dword_ptr(retPtr, 8), z);
                        } else {
                            asmjit::x86::Gp srcPtr = m_cc.new_gp_ptr("ev_vsrc");
                            m_cc.mov(srcPtr,
                                     SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                            m_cc.test(srcPtr, srcPtr);
                            m_cc.jz(slowPath);
                            m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 2)));
                            asmjit::x86::Vec lo = m_cc.new_xmm("ev_svlo");
                            asmjit::x86::Gp z = m_cc.new_gp32("ev_svz");
                            m_cc.movq(lo, asmjit::x86::qword_ptr(srcPtr, 0));
                            m_cc.mov(z, asmjit::x86::dword_ptr(srcPtr, 8));
                            m_cc.movq(asmjit::x86::qword_ptr(raw, static_cast<std::int32_t>(field.rawOffset)), lo);
                            m_cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(field.rawOffset) + 8), z);
                        }
                        m_cc.jmp(done);
                        m_cc.bind(slowPath);
                        EmitSysFuncSlowPath(ip, funcId, done);
                        m_cc.bind(done);
                        return true;
                    }
                }
            }
        }
    }

    return false;
}

} // namespace hl::scripting::jit
