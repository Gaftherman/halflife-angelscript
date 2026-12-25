#include "scripting/jit/Emitter.h"

#include <cstring>
#include <string_view>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

bool JitEmitter::TryEmitHl1Intrinsic(std::size_t index, const DecodedInst& inst, asCScriptFunction* callee) {
    (void)index;
    const asDWORD* ip = m_bc + inst.wordOffset;
    const char* name = callee->GetName();
    if (name == nullptr) {
        return false;
    }

    if (m_config.mathIntrinsic && callee->GetObjectType() == nullptr) {
        const std::string_view fnName(name);
        if ((fnName == "sqrt" || fnName == "sqrtf") && callee->GetParamCount() == 1) {
            int typeId = 0;
            callee->GetParam(0, &typeId);
            if (typeId == asTYPEID_FLOAT && callee->GetReturnTypeId() == asTYPEID_FLOAT) {
                asmjit::x86::Vec x = m_cc.new_xmm("sqrt_x");
                asmjit::x86::Vec zero = m_cc.new_xmm("sqrt_zero");
                m_cc.movss(x, SpSlot(0, 4));
                m_cc.add(m_spPtr, asmjit::imm(4));
                m_cc.xorps(zero, zero);
                // MAXSS dst, src returns src on NaN, matching x <= 0 ? 0 : sqrt(x).
                m_cc.maxss(zero, x);
                m_cc.sqrtss(zero, zero);
                m_cc.movss(RegPtr(kRegValueRegister, 4), zero);
                return true;
            }
            if (typeId == asTYPEID_DOUBLE && callee->GetReturnTypeId() == asTYPEID_DOUBLE) {
                asmjit::x86::Vec x = m_cc.new_xmm("sqrtd_x");
                asmjit::x86::Vec zero = m_cc.new_xmm("sqrtd_zero");
                m_cc.movsd(x, SpSlot(0, 8));
                m_cc.add(m_spPtr, asmjit::imm(8));
                m_cc.xorpd(zero, zero);
                m_cc.maxsd(zero, x);
                m_cc.sqrtsd(zero, zero);
                m_cc.movsd(RegPtr(kRegValueRegister, 8), zero);
                return true;
            }
        }
        if ((fnName == "fabs" || fnName == "fabsf" || fnName == "abs") && callee->GetParamCount() == 1) {
            int typeId = 0;
            callee->GetParam(0, &typeId);
            if (typeId == asTYPEID_FLOAT && callee->GetReturnTypeId() == asTYPEID_FLOAT) {
                asmjit::x86::Gp bits = m_cc.new_gp32("fabs_bits");
                m_cc.mov(bits, SpSlot(0, 4));
                m_cc.add(m_spPtr, asmjit::imm(4));
                m_cc.and_(bits, asmjit::imm(0x7FFFFFFFu));
                m_cc.mov(RegPtr(kRegValueRegister, 4), bits);
                return true;
            }
        }
    }

    if (m_config.vec3Intrinsic && callee->GetObjectType() != nullptr) {
        const char* objName = callee->GetObjectType()->GetName();
        const std::string_view fnName(name);
        if (objName != nullptr && std::string_view(objName) == "Vector") {
            if ((fnName == "Length" || fnName == "Length2D") && callee->GetParamCount() == 0 &&
                callee->GetReturnTypeId() == asTYPEID_FLOAT) {
                asmjit::x86::Gp a = m_cc.new_gp_ptr("v_a");
                asmjit::Label ok = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jnz(ok);
                EmitFlushSp();
                asmjit::x86::Gp stop = m_cc.new_gp32("v_stop");
                asmjit::InvokeNode* call = nullptr;
                m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallSysFunc),
                            asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
                call->set_arg(0, m_regsPtr);
                call->set_arg(1, asmjit::imm(ip));
                call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
                call->set_ret(0, stop);
                EmitReturnIfNonZero(stop);
                EmitReloadRegs();
                m_cc.jmp(done);

                m_cc.bind(ok);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                asmjit::x86::Vec vx = m_cc.new_xmm("v_x");
                asmjit::x86::Vec vy = m_cc.new_xmm("v_y");
                m_cc.movss(vx, asmjit::x86::dword_ptr(a, 0));
                m_cc.mulss(vx, vx);
                m_cc.movss(vy, asmjit::x86::dword_ptr(a, 4));
                m_cc.mulss(vy, vy);
                m_cc.addss(vx, vy);
                if (fnName == "Length") {
                    asmjit::x86::Vec vz = m_cc.new_xmm("v_z");
                    m_cc.movss(vz, asmjit::x86::dword_ptr(a, 8));
                    m_cc.mulss(vz, vz);
                    m_cc.addss(vx, vz);
                }
                m_cc.sqrtss(vx, vx);
                m_cc.movss(RegPtr(kRegValueRegister, 4), vx);
                m_cc.bind(done);
                return true;
            }
            if (fnName == "DotProduct" && callee->GetParamCount() == 1 && callee->GetReturnTypeId() == asTYPEID_FLOAT) {
                int paramTypeId = 0;
                callee->GetParam(0, &paramTypeId);
                if (paramTypeId != callee->GetObjectType()->GetTypeId()) {
                    return false;
                }
                asmjit::x86::Gp a = m_cc.new_gp_ptr("vd_a");
                asmjit::x86::Gp b = m_cc.new_gp_ptr("vd_b");
                asmjit::Label slow = m_cc.new_label();
                asmjit::Label ok = m_cc.new_label();
                asmjit::Label done = m_cc.new_label();
                m_cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.mov(b, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                m_cc.test(a, a);
                m_cc.jz(slow);
                m_cc.test(b, b);
                m_cc.jnz(ok);

                m_cc.bind(slow);
                EmitFlushSp();
                asmjit::x86::Gp stop = m_cc.new_gp32("vd_stop");
                asmjit::InvokeNode* call = nullptr;
                m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallSysFunc),
                            asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
                call->set_arg(0, m_regsPtr);
                call->set_arg(1, asmjit::imm(ip));
                call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
                call->set_ret(0, stop);
                EmitReturnIfNonZero(stop);
                EmitReloadRegs();
                m_cc.jmp(done);

                m_cc.bind(ok);
                m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes * 2)));
                asmjit::x86::Vec ax = m_cc.new_xmm("vd_ax");
                asmjit::x86::Vec ay = m_cc.new_xmm("vd_ay");
                asmjit::x86::Vec az = m_cc.new_xmm("vd_az");
                m_cc.movss(ax, asmjit::x86::dword_ptr(a, 0));
                m_cc.mulss(ax, asmjit::x86::dword_ptr(b, 0));
                m_cc.movss(ay, asmjit::x86::dword_ptr(a, 4));
                m_cc.mulss(ay, asmjit::x86::dword_ptr(b, 4));
                m_cc.movss(az, asmjit::x86::dword_ptr(a, 8));
                m_cc.mulss(az, asmjit::x86::dword_ptr(b, 8));
                m_cc.addss(ax, ay);
                m_cc.addss(ax, az);
                m_cc.movss(RegPtr(kRegValueRegister, 4), ax);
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
            const std::string_view nsView(objNs != nullptr ? objNs : "");
            if (objName != nullptr && m_config.arrayAccess.templateName == objName &&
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
            const auto it = m_entVarsFieldMap.find(name);
            if (it != m_entVarsFieldMap.end()) {
                const auto& field = m_config.entVars.fields[it->second];
                const bool isGetter =
                    (field.kind == EntVarsFieldKind::FloatGet || field.kind == EntVarsFieldKind::IntGet) &&
                    callee->GetParamCount() == 0;
                const bool isSetter =
                    (field.kind == EntVarsFieldKind::FloatSet || field.kind == EntVarsFieldKind::IntSet) &&
                    callee->GetParamCount() == 1;
                if (isGetter || isSetter) {
                    asmjit::x86::Gp wrapper = m_cc.new_gp_ptr("ev_wrap");
                    asmjit::x86::Gp raw = m_cc.new_gp_ptr("ev_raw");
                    asmjit::Label slowPath = m_cc.new_label();
                    asmjit::Label done = m_cc.new_label();

                    m_cc.mov(wrapper, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                    m_cc.test(wrapper, wrapper);
                    m_cc.jz(slowPath);
                    m_cc.mov(raw, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(m_config.entVars.rawPtrOffset),
                                                   static_cast<std::uint32_t>(kPtrBytes)));
                    m_cc.test(raw, raw);
                    m_cc.jz(slowPath);

                    if (!m_config.entVars.unchecked) {
                        asmjit::x86::Gp epPtr = m_cc.new_gp_ptr("ev_ep_ptr");
                        m_cc.mov(epPtr, asmjit::x86::ptr(wrapper,
                                                         static_cast<std::int32_t>(m_config.entVars.liveEpochPtrOffset),
                                                         static_cast<std::uint32_t>(kPtrBytes)));
                        m_cc.test(epPtr, epPtr);
                        m_cc.jz(slowPath);
                        if constexpr (kPtrBytes == 8) {
                            asmjit::x86::Gp epVal = m_cc.new_gp64("ev_ep_val");
                            m_cc.mov(epVal, asmjit::x86::qword_ptr(epPtr));
                            m_cc.cmp(epVal, asmjit::x86::qword_ptr(wrapper, static_cast<std::int32_t>(
                                                                                m_config.entVars.cachedEpochOffset)));
                            m_cc.jne(slowPath);
                        } else {
                            asmjit::x86::Gp epLo = m_cc.new_gp32("ev_ep_lo");
                            asmjit::x86::Gp epHi = m_cc.new_gp32("ev_ep_hi");
                            m_cc.mov(epLo, asmjit::x86::dword_ptr(epPtr, 0));
                            m_cc.cmp(epLo, asmjit::x86::dword_ptr(
                                               wrapper, static_cast<std::int32_t>(m_config.entVars.cachedEpochOffset)));
                            m_cc.jne(slowPath);
                            m_cc.mov(epHi, asmjit::x86::dword_ptr(epPtr, 4));
                            m_cc.cmp(epHi,
                                     asmjit::x86::dword_ptr(
                                         wrapper, static_cast<std::int32_t>(m_config.entVars.cachedEpochOffset) + 4));
                            m_cc.jne(slowPath);
                        }

                        asmjit::x86::Gp freePtr = m_cc.new_gp_ptr("ev_free_ptr");
                        m_cc.mov(freePtr, asmjit::x86::ptr(
                                              wrapper, static_cast<std::int32_t>(m_config.entVars.liveFreePtrOffset),
                                              static_cast<std::uint32_t>(kPtrBytes)));
                        m_cc.test(freePtr, freePtr);
                        m_cc.jz(slowPath);
                        m_cc.cmp(asmjit::x86::dword_ptr(freePtr), asmjit::imm(0));
                        m_cc.jne(slowPath);

                        asmjit::x86::Gp serPtr = m_cc.new_gp_ptr("ev_ser_ptr");
                        asmjit::x86::Gp serVal = m_cc.new_gp32("ev_ser_val");
                        m_cc.mov(serPtr, asmjit::x86::ptr(
                                             wrapper, static_cast<std::int32_t>(m_config.entVars.liveSerialPtrOffset),
                                             static_cast<std::uint32_t>(kPtrBytes)));
                        m_cc.test(serPtr, serPtr);
                        m_cc.jz(slowPath);
                        m_cc.mov(serVal, asmjit::x86::dword_ptr(serPtr));
                        m_cc.cmp(serVal, asmjit::x86::dword_ptr(
                                             wrapper, static_cast<std::int32_t>(m_config.entVars.cachedSerialOffset)));
                        m_cc.jne(slowPath);
                    }

                    if (isSetter) {
                        if (!m_config.entVars.unchecked) {
                            asmjit::x86::Gp loadPtr = m_cc.new_gp_ptr("ev_load_ptr");
                            asmjit::Label notLoading = m_cc.new_label();
                            m_cc.mov(loadPtr,
                                     asmjit::x86::ptr(wrapper,
                                                      static_cast<std::int32_t>(m_config.entVars.isLoadingPtrOffset),
                                                      static_cast<std::uint32_t>(kPtrBytes)));
                            m_cc.test(loadPtr, loadPtr);
                            m_cc.jz(notLoading);
                            m_cc.cmp(asmjit::x86::byte_ptr(loadPtr), asmjit::imm(0));
                            m_cc.jne(slowPath);
                            m_cc.bind(notLoading);
                        }

                        asmjit::x86::Gp val = m_cc.new_gp32("ev_sval");
                        m_cc.mov(val, SpSlot(static_cast<int>(kPtrBytes), 4));
                        m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes + 4)));
                        m_cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(field.rawOffset)), val);
                    } else {
                        m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                        asmjit::x86::Gp val = m_cc.new_gp32("ev_gval");
                        m_cc.mov(val, asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(field.rawOffset)));
                        m_cc.mov(RegPtr(kRegValueRegister, 4), val);
                        m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                    }
                    m_cc.jmp(done);

                    m_cc.bind(slowPath);
                    EmitFlushSp();
                    asmjit::x86::Gp stop = m_cc.new_gp32("ev_stop");
                    asmjit::InvokeNode* call = nullptr;
                    m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallSysFunc),
                                asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
                    call->set_arg(0, m_regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                    call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
                    call->set_ret(0, stop);
                    EmitReturnIfNonZero(stop);
                    EmitReloadRegs();
                    m_cc.bind(done);
                    return true;
                }
            }
        }
    }

    return false;
}

} // namespace hl::scripting::jit
