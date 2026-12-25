#include "scripting/jit/EmitTier2.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <math.h>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

namespace tier2_detail {

enum class VStackKind : std::uint8_t { PSF = 0, VAR, PshVPtr, PshV4, PshC4, PshRPtr, PshNull, PshGPtr, PGA };

struct VStackItem {
    VStackKind kind = VStackKind::PshC4;
    short slot = 0;
    asDWORD imm32 = 0;
    asPWORD ptr = 0;
};

enum class EvOpKind : std::uint8_t { None = 0, FloatGet, FloatSet, IntGet, IntSet, VecGet, VecSet, AddRef, Release };

struct EvCallInfo {
    EvOpKind kind = EvOpKind::None;
    std::size_t rawOffset = 0;
};

enum class VecOpKind : std::uint8_t {
    None = 0,
    ZeroInit,
    InitXYZ,
    Add,
    Sub,
    Mul,
    MulR,
    Div,
    Neg,
    Eq,
    Length,
    Length2D,
    Dot,
    Normalize
};

bool IsContiguousVec3(const Vec3IntrinsicConfig& cfg) noexcept {
    return cfg.xOffset == 0 && cfg.yOffset == 4 && cfg.zOffset == 8;
}

bool IsBranchOpcode(asEBCInstr op) noexcept {
    switch (op) {
    case asBC_JMP:
    case asBC_JZ:
    case asBC_JNZ:
    case asBC_JS:
    case asBC_JNS:
    case asBC_JP:
    case asBC_JNP:
    case asBC_JLowZ:
    case asBC_JLowNZ:
        return true;
    default:
        return false;
    }
}

bool IsSupportedTier2Opcode(asEBCInstr op) noexcept {
    switch (op) {
    case asBC_JitEntry:
    case asBC_LABEL:
    case asBC_Block:
    case asBC_SUSPEND:
    case asBC_RET:
    case asBC_JMP:
    case asBC_JZ:
    case asBC_JNZ:
    case asBC_JS:
    case asBC_JNS:
    case asBC_JP:
    case asBC_JNP:
    case asBC_TZ:
    case asBC_TNZ:
    case asBC_TS:
    case asBC_TNS:
    case asBC_TP:
    case asBC_TNP:
    case asBC_ADDi:
    case asBC_SUBi:
    case asBC_MULi:
    case asBC_ADDIi:
    case asBC_SUBIi:
    case asBC_MULIi:
    case asBC_DIVi:
    case asBC_MODi:
    case asBC_DIVu:
    case asBC_MODu:
    case asBC_NEGi:
    case asBC_IncVi:
    case asBC_DecVi:
    case asBC_BNOT:
    case asBC_BAND:
    case asBC_BOR:
    case asBC_BXOR:
    case asBC_BSLL:
    case asBC_BSRL:
    case asBC_BSRA:
    case asBC_ADDIf:
    case asBC_SUBIf:
    case asBC_MULIf:
    case asBC_ADDf:
    case asBC_SUBf:
    case asBC_MULf:
    case asBC_DIVf:
    case asBC_NEGf:
    case asBC_CMPi:
    case asBC_CMPIi:
    case asBC_CMPu:
    case asBC_CMPIu:
    case asBC_CMPf:
    case asBC_CMPIf:
    case asBC_iTOf:
    case asBC_fTOi:
    case asBC_sbTOi:
    case asBC_swTOi:
    case asBC_ubTOi:
    case asBC_uwTOi:
    case asBC_iTOb:
    case asBC_iTOw:
    case asBC_ClrHi:
    case asBC_PopPtr:
    case asBC_PopRPtr:
    case asBC_PshRPtr:
    case asBC_PshNull:
    case asBC_PshC4:
    case asBC_PshV4:
    case asBC_PshVPtr:
    case asBC_PshG4:
    case asBC_PshGPtr:
    case asBC_PGA:
    case asBC_PSF:
    case asBC_VAR:
    case asBC_GETREF:
    case asBC_GETOBJREF:
    case asBC_GETOBJ:
    case asBC_ChkRefS:
    case asBC_ADDSi:
    case asBC_RDSPtr:
    case asBC_LDG:
    case asBC_INCi:
    case asBC_DECi:
    case asBC_SetV1:
    case asBC_SetV2:
    case asBC_SetV4:
    case asBC_ClrVPtr:
    case asBC_CpyVtoV4:
    case asBC_CpyVtoR4:
    case asBC_CpyRtoV4:
    case asBC_CpyGtoV4:
    case asBC_CpyVtoG4:
    case asBC_COPY:
    case asBC_LoadVObjR:
    case asBC_LoadRObjR:
    case asBC_LoadThisR:
    case asBC_RDR4:
    case asBC_WRTV4:
    case asBC_CHKREF:
    case asBC_ChkNullV:
    case asBC_ChkNullS:
    case asBC_CmpPtr:
    case asBC_FREE:
    case asBC_CALLSYS:
    case asBC_Thiscall1:
        return true;
    default:
        return false;
    }
}

struct ArrayOpInfo {
    bool matched = false;
    int stride = 0;
};

struct Tier2Context {
    asmjit::x86::Compiler& cc;
    asCScriptEngine* engine = nullptr;
    const asDWORD* bc = nullptr;
    const FunctionAnalysis& analysis;
    const JitConfig& config;
    const CpuCapabilities& caps;
    JitCompilerStats& stats;

    bool useAvx = false;
    bool useSse41 = false;

    std::unordered_map<std::string, std::size_t> evFieldMap;
    std::unordered_map<std::string, std::size_t> mathMap;

    std::unordered_map<short, asmjit::x86::Gp> intRegs;
    std::unordered_map<short, asmjit::x86::Vec> floatRegs;
    std::unordered_map<short, asmjit::x86::Vec> vecRegs;
    std::unordered_set<short> vecWords;

    std::vector<short> planVecSlots;
    std::vector<short> planIntSlots;
    std::vector<short> planFloatSlots;

    struct HoistedLoopPlan {
        std::size_t headerIndex = 0;
        std::size_t backedgeIndex = 0;
        std::vector<short> wrapperSlots;
    };

    std::vector<HoistedLoopPlan> hoistedLoopPlans;

    struct HoistedEvGuard {
        short wrapperSlot = 0;
        asmjit::x86::Gp rawReg;
        asmjit::x86::Gp statusReg;
    };

    struct HoistedLoopInfo {
        std::size_t headerIndex = 0;
        std::size_t backedgeIndex = 0;
        std::unordered_map<short, HoistedEvGuard> guards;
    };

    std::vector<HoistedLoopInfo> hoistedLoops;

    asmjit::x86::Gp regsPtr;
    asmjit::x86::Gp jitArg;
    asmjit::x86::Gp fpPtr;
    asmjit::x86::Gp spPtr;
    asmjit::x86::Gp pollCounter;
    bool hasPollCounter = false;

    std::vector<asmjit::Label> instLabels;
    asmjit::Label exitLabel;

    std::vector<VStackItem> vStack;
    bool lastWasExit = false;

    EvCallInfo ClassifyEntVars(asCScriptFunction* callee) const {
        EvCallInfo out;
        if (!config.entVars.IsValid() || callee == nullptr || callee->GetObjectType() == nullptr) {
            return out;
        }
        asITypeInfo* objType = callee->GetObjectType();
        if (objType->GetName() == nullptr || config.entVars.typeName != objType->GetName()) {
            return out;
        }
        auto* asObjType = static_cast<asCObjectType*>(objType);
        if (config.entVars.inlineRefcount && callee->id == asObjType->beh.addref) {
            out.kind = EvOpKind::AddRef;
            return out;
        }
        if (config.entVars.inlineRefcount && callee->id == asObjType->beh.release) {
            out.kind = EvOpKind::Release;
            return out;
        }
        const char* name = callee->GetName();
        if (name == nullptr) {
            return out;
        }
        const auto it = evFieldMap.find(name);
        if (it == evFieldMap.end()) {
            return out;
        }
        const auto& f = config.entVars.fields[it->second];
        out.rawOffset = f.rawOffset;
        switch (f.kind) {
        case EntVarsFieldKind::FloatGet:
            if (callee->GetParamCount() == 0)
                out.kind = EvOpKind::FloatGet;
            break;
        case EntVarsFieldKind::FloatSet:
            if (callee->GetParamCount() == 1)
                out.kind = EvOpKind::FloatSet;
            break;
        case EntVarsFieldKind::IntGet:
            if (callee->GetParamCount() == 0)
                out.kind = EvOpKind::IntGet;
            break;
        case EntVarsFieldKind::IntSet:
            if (callee->GetParamCount() == 1)
                out.kind = EvOpKind::IntSet;
            break;
        case EntVarsFieldKind::VecGet:
            if (callee->GetParamCount() == 0 && callee->DoesReturnOnStack())
                out.kind = EvOpKind::VecGet;
            break;
        case EntVarsFieldKind::VecSet:
            if (callee->GetParamCount() == 1)
                out.kind = EvOpKind::VecSet;
            break;
        }
        return out;
    }

    VecOpKind ClassifyVec3(asCScriptFunction* callee) const {
        if (!config.vec3Intrinsic || !config.vec3.IsValid() || callee == nullptr ||
            callee->GetObjectType() == nullptr) {
            return VecOpKind::None;
        }
        asITypeInfo* objType = callee->GetObjectType();
        const char* objNs = objType->GetNamespace();
        const char* objName = objType->GetName();
        if (objName == nullptr || (objNs != nullptr && objNs[0] != '\0') || config.vec3.typeName != objName) {
            return VecOpKind::None;
        }
        auto* asObjType = static_cast<asCObjectType*>(objType);
        if (asObjType->beh.constructors.Exists(callee->id)) {
            if (callee->GetParamCount() == 0) {
                return VecOpKind::ZeroInit;
            }
            if (callee->GetParamCount() == 3) {
                int t0 = 0, t1 = 0, t2 = 0;
                callee->GetParam(0, &t0);
                callee->GetParam(1, &t1);
                callee->GetParam(2, &t2);
                if (t0 == asTYPEID_FLOAT && t1 == asTYPEID_FLOAT && t2 == asTYPEID_FLOAT) {
                    return VecOpKind::InitXYZ;
                }
            }
            return VecOpKind::None;
        }
        const char* name = callee->GetName();
        if (name == nullptr) {
            return VecOpKind::None;
        }
        const std::string_view fn(name);
        const int vecTypeId = objType->GetTypeId();
        const bool retOnStack = callee->DoesReturnOnStack();
        if ((fn == "opAdd" || fn == "opSub") && retOnStack && callee->GetReturnTypeId() == vecTypeId &&
            callee->GetParamCount() == 1) {
            int p = 0;
            asDWORD fl = 0;
            callee->GetParam(0, &p, &fl);
            if (p == vecTypeId && (fl & asTM_INREF) != 0) {
                return fn == "opAdd" ? VecOpKind::Add : VecOpKind::Sub;
            }
        }
        if ((fn == "opMul" || fn == "opMul_r" || fn == "opDiv") && retOnStack &&
            callee->GetReturnTypeId() == vecTypeId && callee->GetParamCount() == 1) {
            int p = 0;
            callee->GetParam(0, &p);
            if (p == asTYPEID_FLOAT) {
                return fn == "opDiv" ? VecOpKind::Div : (fn == "opMul_r" ? VecOpKind::MulR : VecOpKind::Mul);
            }
        }
        if (fn == "opNeg" && retOnStack && callee->GetParamCount() == 0 && callee->GetReturnTypeId() == vecTypeId) {
            return VecOpKind::Neg;
        }
        if (fn == "Normalize" && retOnStack && callee->GetParamCount() == 0 && callee->GetReturnTypeId() == vecTypeId) {
            return VecOpKind::Normalize;
        }
        if (fn == "opEquals" && callee->GetReturnTypeId() == asTYPEID_BOOL && callee->GetParamCount() == 1) {
            int p = 0;
            asDWORD fl = 0;
            callee->GetParam(0, &p, &fl);
            if (p == vecTypeId && (fl & asTM_INREF) != 0) {
                return VecOpKind::Eq;
            }
        }
        if ((fn == "Length" || fn == "Length2D") && callee->GetParamCount() == 0 &&
            callee->GetReturnTypeId() == asTYPEID_FLOAT) {
            return fn == "Length" ? VecOpKind::Length : VecOpKind::Length2D;
        }
        if (fn == "DotProduct" && callee->GetReturnTypeId() == asTYPEID_FLOAT && callee->GetParamCount() == 1) {
            int p = 0;
            asDWORD fl = 0;
            callee->GetParam(0, &p, &fl);
            if (p == vecTypeId && (fl & asTM_INREF) != 0) {
                return VecOpKind::Dot;
            }
        }
        return VecOpKind::None;
    }

    bool ClassifyMath(asCScriptFunction* callee, MathIntrinsicKind& outKind) const {
        if (!config.mathIntrinsic || mathMap.empty() || callee == nullptr || callee->GetObjectType() != nullptr ||
            callee->sysFuncIntf == nullptr || callee->GetName() == nullptr ||
            (callee->GetNamespace() != nullptr && callee->GetNamespace()[0] != '\0')) {
            return false;
        }
        const auto it = mathMap.find(callee->GetName());
        if (it == mathMap.end()) {
            return false;
        }
        const MathIntrinsicEntry& entry = config.mathIntrinsics[it->second];
        if (entry.funcPtr != FuncPtrToUInt(callee->sysFuncIntf->func)) {
            return false;
        }
        if (entry.kind == MathIntrinsicKind::SqrtF64) {
            if (callee->GetParamCount() != 1 || callee->GetReturnTypeId() != asTYPEID_DOUBLE)
                return false;
            int p0 = 0;
            callee->GetParam(0, &p0);
            if (p0 != asTYPEID_DOUBLE)
                return false;
        } else if (entry.kind == MathIntrinsicKind::Atan2F32) {
            if (callee->GetParamCount() != 2 || callee->GetReturnTypeId() != asTYPEID_FLOAT)
                return false;
            int p0 = 0, p1 = 0;
            callee->GetParam(0, &p0);
            callee->GetParam(1, &p1);
            if (p0 != asTYPEID_FLOAT || p1 != asTYPEID_FLOAT)
                return false;
        } else {
            if (callee->GetParamCount() != 1 || callee->GetReturnTypeId() != asTYPEID_FLOAT)
                return false;
            int p0 = 0;
            callee->GetParam(0, &p0);
            if (p0 != asTYPEID_FLOAT)
                return false;
        }
        outKind = entry.kind;
        return true;
    }

    ArrayOpInfo ClassifyArrayOp(asCScriptFunction* callee) const {
        ArrayOpInfo out;
        if (!config.arrayAccessFastPath || !config.arrayAccess.IsValid() || callee == nullptr) {
            return out;
        }
        asITypeInfo* objType = callee->GetObjectType();
        if (objType == nullptr || objType->GetSubTypeCount() != 1) {
            return out;
        }
        const char* objName = objType->GetName();
        const char* objNs = objType->GetNamespace();
        const char* name = callee->GetName();
        const std::string_view nsView(objNs != nullptr ? objNs : "");
        if (objName == nullptr || name == nullptr || config.arrayAccess.templateName != objName ||
            config.arrayAccess.templateNamespace != nsView || config.arrayAccess.indexMethod != name ||
            callee->GetParamCount() != 1 || callee->GetReturnTypeId() == asTYPEID_VOID) {
            return out;
        }
        asDWORD flags = 0;
        const int retTypeId = callee->GetReturnTypeId(&flags);
        if ((flags & asTM_INOUTREF) == 0) {
            return out;
        }
        const int elemSize = engine->GetSizeOfPrimitiveType(retTypeId);
        const bool isHandle = (retTypeId & asTYPEID_OBJHANDLE) != 0;
        const int stride = isHandle ? static_cast<int>(kPtrBytes) : elemSize;
        if (stride == 1 || stride == 2 || stride == 4 || stride == 8) {
            out.matched = true;
            out.stride = stride;
        }
        return out;
    }

    asmjit::x86::Mem FpSlot(short off, std::uint32_t sz) const noexcept {
        return asmjit::x86::ptr(fpPtr, -static_cast<std::int32_t>(off) * static_cast<std::int32_t>(kWordBytes), sz);
    }
    asmjit::x86::Mem SpSlot(int byteOff, std::uint32_t sz) const noexcept {
        return asmjit::x86::ptr(spPtr, byteOff, sz);
    }
    asmjit::x86::Mem RegPtr(std::size_t fieldOff, std::uint32_t sz) const noexcept {
        return asmjit::x86::ptr(regsPtr, static_cast<std::int32_t>(fieldOff), sz);
    }

    void LoadVecFromMem(const asmjit::x86::Vec& dst, const asmjit::x86::Gp& base, std::int32_t baseOff = 0) {
        const std::int32_t ox = baseOff + static_cast<std::int32_t>(config.vec3.xOffset);
        const std::int32_t oy = baseOff + static_cast<std::int32_t>(config.vec3.yOffset);
        const std::int32_t oz = baseOff + static_cast<std::int32_t>(config.vec3.zOffset);
        if (useSse41 && IsContiguousVec3(config.vec3)) {
            asmjit::x86::Vec vz = cc.new_xmm("t2_vz");
            cc.movq(dst, asmjit::x86::qword_ptr(base, baseOff));
            cc.movss(vz, asmjit::x86::dword_ptr(base, baseOff + 8));
            cc.insertps(dst, vz, asmjit::imm(0x20));
        } else {
            asmjit::x86::Vec vy = cc.new_xmm("t2_vy");
            asmjit::x86::Vec vz = cc.new_xmm("t2_vz");
            cc.movss(dst, asmjit::x86::dword_ptr(base, ox));
            cc.movss(vy, asmjit::x86::dword_ptr(base, oy));
            cc.movss(vz, asmjit::x86::dword_ptr(base, oz));
            cc.unpcklps(dst, vy);
            cc.movlhps(dst, vz);
        }
    }

    void StoreVecToMem(const asmjit::x86::Gp& base, const asmjit::x86::Vec& src, std::int32_t baseOff = 0) {
        const std::int32_t ox = baseOff + static_cast<std::int32_t>(config.vec3.xOffset);
        const std::int32_t oy = baseOff + static_cast<std::int32_t>(config.vec3.yOffset);
        const std::int32_t oz = baseOff + static_cast<std::int32_t>(config.vec3.zOffset);
        if (IsContiguousVec3(config.vec3)) {
            asmjit::x86::Vec hi = cc.new_xmm("t2_sv_hi");
            cc.movq(asmjit::x86::qword_ptr(base, baseOff), src);
            cc.movhlps(hi, src);
            cc.movss(asmjit::x86::dword_ptr(base, baseOff + 8), hi);
        } else {
            asmjit::x86::Vec vy = cc.new_xmm("t2_sv_y");
            asmjit::x86::Vec vz = cc.new_xmm("t2_sv_z");
            cc.shufps(vy, src, asmjit::imm(0x55));
            cc.movhlps(vz, src);
            cc.movss(asmjit::x86::dword_ptr(base, ox), src);
            cc.movss(asmjit::x86::dword_ptr(base, oy), vy);
            cc.movss(asmjit::x86::dword_ptr(base, oz), vz);
        }
    }

    void SyncAllRegsToFrame() {
        for (const auto& kv : intRegs) {
            cc.mov(FpSlot(kv.first, 4), kv.second);
        }
        for (const auto& kv : floatRegs) {
            cc.movss(FpSlot(kv.first, 4), kv.second);
        }
        for (const auto& kv : vecRegs) {
            const std::int32_t baseOff = -static_cast<std::int32_t>(kv.first) * static_cast<std::int32_t>(kWordBytes);
            StoreVecToMem(fpPtr, kv.second, baseOff);
        }
    }

    void ReloadAllRegsFromFrame() {
        for (const auto& kv : intRegs) {
            cc.mov(kv.second, FpSlot(kv.first, 4));
        }
        for (const auto& kv : floatRegs) {
            cc.movss(kv.second, FpSlot(kv.first, 4));
        }
        for (const auto& kv : vecRegs) {
            const std::int32_t baseOff = -static_cast<std::int32_t>(kv.first) * static_cast<std::int32_t>(kWordBytes);
            LoadVecFromMem(kv.second, fpPtr, baseOff);
        }
    }

    void EmitMaterializeItem(const VStackItem& item, int byteOffset) {
        switch (item.kind) {
        case VStackKind::PshC4:
            cc.mov(SpSlot(byteOffset, 4), asmjit::imm(item.imm32));
            break;
        case VStackKind::PshNull:
            cc.mov(SpSlot(byteOffset, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
            break;
        case VStackKind::PshV4: {
            if (auto it = intRegs.find(item.slot); it != intRegs.end()) {
                cc.mov(SpSlot(byteOffset, 4), it->second);
            } else if (auto fit = floatRegs.find(item.slot); fit != floatRegs.end()) {
                cc.movss(SpSlot(byteOffset, 4), fit->second);
            } else {
                asmjit::x86::Gp v = cc.new_gp32("mat_v4");
                cc.mov(v, FpSlot(item.slot, 4));
                cc.mov(SpSlot(byteOffset, 4), v);
            }
            break;
        }
        case VStackKind::PshVPtr: {
            asmjit::x86::Gp p = cc.new_gp_ptr("mat_vp");
            cc.mov(p, FpSlot(item.slot, static_cast<std::uint32_t>(kPtrBytes)));
            cc.mov(SpSlot(byteOffset, static_cast<std::uint32_t>(kPtrBytes)), p);
            break;
        }
        case VStackKind::PSF: {
            if (auto vit = vecRegs.find(item.slot); vit != vecRegs.end()) {
                const std::int32_t baseOff =
                    -static_cast<std::int32_t>(item.slot) * static_cast<std::int32_t>(kWordBytes);
                StoreVecToMem(fpPtr, vit->second, baseOff);
            }
            asmjit::x86::Gp p = cc.new_gp_ptr("mat_psf");
            cc.lea(p, FpSlot(item.slot, static_cast<std::uint32_t>(kPtrBytes)));
            cc.mov(SpSlot(byteOffset, static_cast<std::uint32_t>(kPtrBytes)), p);
            break;
        }
        case VStackKind::VAR: {
            asmjit::x86::Gp v = cc.new_gp_ptr("mat_var");
            cc.mov(v, asmjit::imm(static_cast<asPWORD>(static_cast<std::intptr_t>(item.slot))));
            cc.mov(SpSlot(byteOffset, static_cast<std::uint32_t>(kPtrBytes)), v);
            break;
        }
        case VStackKind::PshRPtr: {
            asmjit::x86::Gp p = cc.new_gp_ptr("mat_rp");
            cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
            cc.mov(SpSlot(byteOffset, static_cast<std::uint32_t>(kPtrBytes)), p);
            break;
        }
        case VStackKind::PshGPtr: {
            asmjit::x86::Gp gp = cc.new_gp_ptr("mat_gp");
            asmjit::x86::Gp val = cc.new_gp_ptr("mat_gv");
            cc.mov(gp, asmjit::imm(item.ptr));
            cc.mov(val, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
            cc.mov(SpSlot(byteOffset, static_cast<std::uint32_t>(kPtrBytes)), val);
            break;
        }
        case VStackKind::PGA: {
            asmjit::x86::Gp gp = cc.new_gp_ptr("mat_pga");
            cc.mov(gp, asmjit::imm(item.ptr));
            cc.mov(SpSlot(byteOffset, static_cast<std::uint32_t>(kPtrBytes)), gp);
            break;
        }
        }
    }

    int ItemSizeBytes(const VStackItem& item) const noexcept {
        return (item.kind == VStackKind::PshC4 || item.kind == VStackKind::PshV4) ? 4 : static_cast<int>(kPtrBytes);
    }

    int FindStackIndexAtByteOffset(const std::vector<VStackItem>& st, int targetByteOff) const noexcept {
        int curOff = 0;
        for (std::size_t i = st.size(); i > 0; --i) {
            if (curOff == targetByteOff) {
                return static_cast<int>(i - 1);
            }
            curOff += ItemSizeBytes(st[i - 1]);
            if (curOff > targetByteOff) {
                break;
            }
        }
        return -1;
    }

    int FindVStackIndexAtByteOffset(int targetByteOff) const noexcept {
        return FindStackIndexAtByteOffset(vStack, targetByteOff);
    }

    void FlushVStack() {
        if (vStack.empty()) {
            return;
        }
        int totalBytes = 0;
        for (const auto& it : vStack) {
            totalBytes += ItemSizeBytes(it);
        }
        cc.sub(spPtr, asmjit::imm(totalBytes));
        int curOff = 0;
        for (std::size_t i = vStack.size(); i > 0; --i) {
            const auto& it = vStack[i - 1];
            EmitMaterializeItem(it, curOff);
            curOff += ItemSizeBytes(it);
        }
        vStack.clear();
    }

    void FlushVmState() {
        FlushVStack();
        SyncAllRegsToFrame();
        cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
        cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
    }

    void FlushVmStateForThrow() {
        if (!vStack.empty()) {
            int totalBytes = 0;
            for (const auto& it : vStack) {
                totalBytes += ItemSizeBytes(it);
            }
            cc.sub(spPtr, asmjit::imm(totalBytes));
            int curOff = 0;
            for (std::size_t i = vStack.size(); i > 0; --i) {
                EmitMaterializeItem(vStack[i - 1], curOff);
                curOff += ItemSizeBytes(vStack[i - 1]);
            }
        }
        SyncAllRegsToFrame();
        cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
        cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
    }

    void ReloadVmState() {
        cc.mov(spPtr, RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)));
        cc.mov(fpPtr, RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)));
        ReloadAllRegsFromFrame();
    }

    void LoadIntVal(const asmjit::x86::Gp& dst, short slot) {
        if (auto it = intRegs.find(slot); it != intRegs.end()) {
            cc.mov(dst, it->second);
        } else {
            cc.mov(dst, FpSlot(slot, 4));
        }
    }

    void StoreIntVal(short slot, const asmjit::x86::Gp& src) {
        if (auto it = intRegs.find(slot); it != intRegs.end()) {
            cc.mov(it->second, src);
        } else {
            cc.mov(FpSlot(slot, 4), src);
        }
    }

    void LoadFloatVal(const asmjit::x86::Vec& dst, short slot) {
        if (auto it = floatRegs.find(slot); it != floatRegs.end()) {
            cc.movss(dst, it->second);
        } else {
            cc.movss(dst, FpSlot(slot, 4));
        }
    }

    void StoreFloatVal(short slot, const asmjit::x86::Vec& src) {
        if (auto it = floatRegs.find(slot); it != floatRegs.end()) {
            cc.movss(it->second, src);
        } else {
            cc.movss(FpSlot(slot, 4), src);
        }
    }

    void LoadAny32(const asmjit::x86::Gp& dst, short slot) {
        if (auto it = intRegs.find(slot); it != intRegs.end()) {
            cc.mov(dst, it->second);
        } else if (auto fit = floatRegs.find(slot); fit != floatRegs.end()) {
            cc.movd(dst, fit->second);
        } else {
            cc.mov(dst, FpSlot(slot, 4));
        }
    }

    void StoreAny32(short slot, const asmjit::x86::Gp& src) {
        if (auto it = intRegs.find(slot); it != intRegs.end()) {
            cc.mov(it->second, src);
        } else if (auto fit = floatRegs.find(slot); fit != floatRegs.end()) {
            cc.movd(fit->second, src);
        } else {
            cc.mov(FpSlot(slot, 4), src);
        }
    }

    void LoadFloatItem(const VStackItem& it, const asmjit::x86::Vec& dst) {
        if (it.kind == VStackKind::PshC4) {
            asmjit::x86::Gp bits = cc.new_gp32("t2_lfi_b");
            cc.mov(bits, asmjit::imm(it.imm32));
            cc.movd(dst, bits);
        } else if (it.kind == VStackKind::PshV4) {
            if (auto fit = floatRegs.find(it.slot); fit != floatRegs.end()) {
                cc.movss(dst, fit->second);
            } else if (auto iit = intRegs.find(it.slot); iit != intRegs.end()) {
                cc.movd(dst, iit->second);
            } else {
                cc.movss(dst, FpSlot(it.slot, 4));
            }
        }
    }

    asmjit::x86::Vec LoadVecItem(const VStackItem& it, const char* tag) {
        if (auto vit = vecRegs.find(it.slot); vit != vecRegs.end()) {
            return vit->second;
        }
        asmjit::x86::Vec v = cc.new_xmm(tag);
        const std::int32_t baseOff = -static_cast<std::int32_t>(it.slot) * static_cast<std::int32_t>(kWordBytes);
        LoadVecFromMem(v, fpPtr, baseOff);
        return v;
    }

    void StoreVecItem(const VStackItem& it, const asmjit::x86::Vec& src) {
        if (auto vit = vecRegs.find(it.slot); vit != vecRegs.end()) {
            if (vit->second.id() != src.id()) {
                cc.movaps(vit->second, src);
            }
        } else {
            const std::int32_t baseOff = -static_cast<std::int32_t>(it.slot) * static_cast<std::int32_t>(kWordBytes);
            StoreVecToMem(fpPtr, src, baseOff);
        }
    }

    bool EmitEntVarsCheckRaw(const asmjit::x86::Gp& wrapper, const asmjit::x86::Gp& raw,
                             const asmjit::x86::Gp* outStatus, const asmjit::Label& failLabel) {
        cc.test(wrapper, wrapper);
        cc.jz(failLabel);
        cc.mov(raw, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(config.entVars.rawPtrOffset),
                                     static_cast<std::uint32_t>(kPtrBytes)));
        cc.test(raw, raw);
        cc.jz(failLabel);
        if (!config.entVars.unchecked) {
            asmjit::x86::Gp epPtr = cc.new_gp_ptr("h_ep_ptr");
            cc.mov(epPtr, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(config.entVars.liveEpochPtrOffset),
                                           static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(epPtr, epPtr);
            cc.jz(failLabel);
            if constexpr (kPtrBytes == 8) {
                asmjit::x86::Gp epVal = cc.new_gp64("h_ep");
                cc.mov(epVal, asmjit::x86::qword_ptr(epPtr));
                cc.cmp(epVal,
                       asmjit::x86::qword_ptr(wrapper, static_cast<std::int32_t>(config.entVars.cachedEpochOffset)));
                cc.jne(failLabel);
            } else {
                asmjit::x86::Gp lo = cc.new_gp32("h_ep_lo");
                asmjit::x86::Gp hi = cc.new_gp32("h_ep_hi");
                cc.mov(lo, asmjit::x86::dword_ptr(epPtr, 0));
                cc.cmp(lo,
                       asmjit::x86::dword_ptr(wrapper, static_cast<std::int32_t>(config.entVars.cachedEpochOffset)));
                cc.jne(failLabel);
                cc.mov(hi, asmjit::x86::dword_ptr(epPtr, 4));
                cc.cmp(hi, asmjit::x86::dword_ptr(wrapper,
                                                  static_cast<std::int32_t>(config.entVars.cachedEpochOffset) + 4));
                cc.jne(failLabel);
            }
            asmjit::x86::Gp freePtr = cc.new_gp_ptr("h_free_p");
            cc.mov(freePtr, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(config.entVars.liveFreePtrOffset),
                                             static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(freePtr, freePtr);
            cc.jz(failLabel);
            cc.cmp(asmjit::x86::dword_ptr(freePtr), asmjit::imm(0));
            cc.jne(failLabel);

            asmjit::x86::Gp serPtr = cc.new_gp_ptr("h_ser_p");
            asmjit::x86::Gp serVal = cc.new_gp32("h_ser_v");
            cc.mov(serPtr, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(config.entVars.liveSerialPtrOffset),
                                            static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(serPtr, serPtr);
            cc.jz(failLabel);
            cc.mov(serVal, asmjit::x86::dword_ptr(serPtr));
            cc.cmp(serVal,
                   asmjit::x86::dword_ptr(wrapper, static_cast<std::int32_t>(config.entVars.cachedSerialOffset)));
            cc.jne(failLabel);
        }
        if (outStatus != nullptr) {
            if (config.entVars.unchecked) {
                cc.mov(*outStatus, asmjit::imm(2));
            } else {
                asmjit::Label okW = cc.new_label();
                asmjit::Label endW = cc.new_label();
                asmjit::x86::Gp lp = cc.new_gp_ptr("h_ldp");
                cc.mov(lp, asmjit::x86::ptr(wrapper, static_cast<std::int32_t>(config.entVars.isLoadingPtrOffset),
                                            static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(lp, lp);
                cc.jz(okW);
                cc.cmp(asmjit::x86::byte_ptr(lp), asmjit::imm(0));
                cc.je(okW);
                cc.mov(*outStatus, asmjit::imm(1));
                cc.jmp(endW);
                cc.bind(okW);
                cc.mov(*outStatus, asmjit::imm(2));
                cc.bind(endW);
            }
        }
        return true;
    }

    void EmitHoistedLoopValidation(HoistedLoopInfo& hl) {
        for (auto& kv : hl.guards) {
            HoistedEvGuard& g = kv.second;
            asmjit::x86::Gp wrapper = cc.new_gp_ptr("hl_wrap");
            asmjit::Label fail = cc.new_label();
            asmjit::Label next = cc.new_label();
            cc.mov(wrapper, FpSlot(g.wrapperSlot, static_cast<std::uint32_t>(kPtrBytes)));
            EmitEntVarsCheckRaw(wrapper, g.rawReg, config.entVars.unchecked ? nullptr : &g.statusReg, fail);
            cc.jmp(next);
            cc.bind(fail);
            cc.xor_(g.rawReg, g.rawReg);
            if (!config.entVars.unchecked) {
                cc.xor_(g.statusReg, g.statusReg);
            }
            cc.bind(next);
        }
    }

    const HoistedLoopInfo* FindHoistedLoopContaining(std::size_t instIndex) const noexcept {
        for (const auto& hl : hoistedLoops) {
            if (instIndex >= hl.headerIndex && instIndex <= hl.backedgeIndex) {
                return &hl;
            }
        }
        return nullptr;
    }

    static bool IsOutsideLoop(const HoistedLoopInfo& hl, std::size_t instIndex) noexcept {
        return instIndex < hl.headerIndex || instIndex > hl.backedgeIndex;
    }

    const HoistedEvGuard* FindHoistedGuard(std::size_t instIndex, short wrapperSlot) const {
        for (const auto& hl : hoistedLoops) {
            if (instIndex >= hl.headerIndex && instIndex <= hl.backedgeIndex) {
                auto it = hl.guards.find(wrapperSlot);
                if (it != hl.guards.end()) {
                    return &it->second;
                }
            }
        }
        return nullptr;
    }

    bool AnalyzeEligibilityAndPlans() {
        if (analysis.hasTryCatch) {
            return false;
        }
        for (const auto& inst : analysis.insts) {
            if (!IsSupportedTier2Opcode(inst.opcode)) {
                return false;
            }
        }

        // Phase 1: Identify candidate SRA Vector locals (3 contiguous dwords [off, off-1, off-2]).
        std::unordered_set<short> candidateVecs;
        std::unordered_set<short> taintedWords;
        std::unordered_set<short> scalarFloatWords;
        std::unordered_set<short> scalarIntWords;

        auto markWord = [&](short w, std::unordered_set<short>& set) { set.insert(w); };

        for (std::size_t i = 0; i < analysis.insts.size(); ++i) {
            const auto& inst = analysis.insts[i];
            const asDWORD* ip = bc + inst.wordOffset;
            if (inst.opcode == asBC_PSF || inst.opcode == asBC_VAR) {
                const short off = ReadBcSWordArg0(ip);
                if (config.scalarReplaceVec3 && config.vec3.IsValid()) {
                    bool okUse = false;
                    for (std::size_t look = i + 1; look < std::min(i + 16, analysis.insts.size()); ++look) {
                        const auto& ni = analysis.insts[look];
                        if (ni.isJumpTarget || ni.hasJitEntry) {
                            break;
                        }
                        const asDWORD* nip = bc + ni.wordOffset;
                        if (ni.opcode == asBC_CALLSYS) {
                            const asDWORD fid = ReadBcDWordArg(nip, 1);
                            asCScriptFunction* cf =
                                (fid < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[fid] : nullptr;
                            const VecOpKind vk = ClassifyVec3(cf);
                            const EvCallInfo ev = ClassifyEntVars(cf);
                            if (vk != VecOpKind::None || ev.kind == EvOpKind::VecGet || ev.kind == EvOpKind::VecSet) {
                                okUse = true;
                            }
                            break;
                        }
                        if (ni.opcode == asBC_COPY && ReadBcWordArg0(nip) == 3) {
                            okUse = true;
                            break;
                        }
                        if (ni.opcode != asBC_PSF && ni.opcode != asBC_VAR && ni.opcode != asBC_GETREF &&
                            ni.opcode != asBC_GETOBJREF && ni.opcode != asBC_PshVPtr && ni.opcode != asBC_PshC4 &&
                            ni.opcode != asBC_PshV4 && ni.opcode != asBC_PshRPtr && ni.opcode != asBC_ChkNullV &&
                            ni.opcode != asBC_ChkNullS && ni.opcode != asBC_ChkRefS && ni.opcode != asBC_PopPtr) {
                            break;
                        }
                    }
                    if (okUse) {
                        candidateVecs.insert(off);
                    } else {
                        taintedWords.insert(off);
                    }
                } else {
                    taintedWords.insert(off);
                }
            } else if (inst.opcode == asBC_LoadVObjR) {
                const short off = ReadBcSWordArg0(ip);
                const short byteOff = ReadBcSWordArg1(ip);
                const bool okVecField = config.scalarReplaceVec3 && config.vec3.IsValid() &&
                                        (byteOff == static_cast<short>(config.vec3.xOffset) ||
                                         byteOff == static_cast<short>(config.vec3.yOffset) ||
                                         byteOff == static_cast<short>(config.vec3.zOffset)) &&
                                        i + 1 < analysis.insts.size() && !analysis.insts[i + 1].isJumpTarget &&
                                        !analysis.insts[i + 1].hasJitEntry && analysis.insts[i + 1].opcode == asBC_RDR4;
                if (!okVecField) {
                    taintedWords.insert(off);
                }
            } else if (inst.opcode == asBC_PshVPtr || inst.opcode == asBC_ClrVPtr || inst.opcode == asBC_CpyVtoV4 ||
                       inst.opcode == asBC_CpyVtoR4 || inst.opcode == asBC_CpyRtoV4 || inst.opcode == asBC_CpyGtoV4 ||
                       inst.opcode == asBC_CpyVtoG4 || inst.opcode == asBC_SetV1 || inst.opcode == asBC_SetV2 ||
                       inst.opcode == asBC_SetV4 || inst.opcode == asBC_IncVi || inst.opcode == asBC_DecVi ||
                       inst.opcode == asBC_NEGi || inst.opcode == asBC_NEGf || inst.opcode == asBC_BNOT ||
                       inst.opcode == asBC_RDR4 || inst.opcode == asBC_WRTV4 || inst.opcode == asBC_ChkNullV ||
                       inst.opcode == asBC_LoadRObjR || inst.opcode == asBC_FREE) {
                const short off = ReadBcSWordArg0(ip);
                if (inst.opcode == asBC_PshVPtr || inst.opcode == asBC_ClrVPtr || inst.opcode == asBC_ChkNullV ||
                    inst.opcode == asBC_LoadRObjR || inst.opcode == asBC_FREE) {
                    taintedWords.insert(off);
                    if constexpr (kPtrWords == 2) {
                        taintedWords.insert(static_cast<short>(off - 1));
                    }
                }
            }
            if (inst.opcode == asBC_ADDi || inst.opcode == asBC_SUBi || inst.opcode == asBC_MULi ||
                inst.opcode == asBC_DIVi || inst.opcode == asBC_MODi || inst.opcode == asBC_DIVu ||
                inst.opcode == asBC_MODu || inst.opcode == asBC_BAND || inst.opcode == asBC_BOR ||
                inst.opcode == asBC_BXOR || inst.opcode == asBC_BSLL || inst.opcode == asBC_BSRL ||
                inst.opcode == asBC_BSRA) {
                markWord(ReadBcSWordArg0(ip), scalarIntWords);
                markWord(ReadBcSWordArg1(ip), scalarIntWords);
                markWord(ReadBcSWordArg2(ip), scalarIntWords);
            } else if (inst.opcode == asBC_ADDIi || inst.opcode == asBC_SUBIi || inst.opcode == asBC_MULIi) {
                markWord(ReadBcSWordArg0(ip), scalarIntWords);
                markWord(ReadBcSWordArg1(ip), scalarIntWords);
            } else if (inst.opcode == asBC_IncVi || inst.opcode == asBC_DecVi || inst.opcode == asBC_NEGi ||
                       inst.opcode == asBC_BNOT || inst.opcode == asBC_CMPIi || inst.opcode == asBC_CMPIu) {
                markWord(ReadBcSWordArg0(ip), scalarIntWords);
            } else if (inst.opcode == asBC_ADDf || inst.opcode == asBC_SUBf || inst.opcode == asBC_MULf ||
                       inst.opcode == asBC_DIVf) {
                markWord(ReadBcSWordArg0(ip), scalarFloatWords);
                markWord(ReadBcSWordArg1(ip), scalarFloatWords);
                markWord(ReadBcSWordArg2(ip), scalarFloatWords);
            } else if (inst.opcode == asBC_ADDIf || inst.opcode == asBC_SUBIf || inst.opcode == asBC_MULIf) {
                markWord(ReadBcSWordArg0(ip), scalarFloatWords);
                markWord(ReadBcSWordArg1(ip), scalarFloatWords);
            } else if (inst.opcode == asBC_NEGf || inst.opcode == asBC_CMPIf) {
                markWord(ReadBcSWordArg0(ip), scalarFloatWords);
            }
        }

        // Reject any candidate Vector overlapping tainted words or scalar words or another candidate Vector.
        std::vector<short> sortedVecs(candidateVecs.begin(), candidateVecs.end());
        std::sort(sortedVecs.begin(), sortedVecs.end());
        for (const short off : sortedVecs) {
            const short w0 = off;
            const short w1 = static_cast<short>(off - 1);
            const short w2 = static_cast<short>(off - 2);
            if (taintedWords.count(w0) || taintedWords.count(w1) || taintedWords.count(w2) ||
                scalarIntWords.count(w0) || scalarIntWords.count(w1) || scalarIntWords.count(w2) ||
                scalarFloatWords.count(w0) || scalarFloatWords.count(w1) || scalarFloatWords.count(w2) ||
                vecWords.count(w0) || vecWords.count(w1) || vecWords.count(w2)) {
                continue;
            }
            if (planVecSlots.size() >= 16u) {
                break;
            }
            planVecSlots.push_back(off);
            vecWords.insert(w0);
            vecWords.insert(w1);
            vecWords.insert(w2);
        }

        // Promote hot scalar locals (avoid overlapping vecWords or tainted words or mixed int/float).
        if (config.registerLocals) {
            const std::size_t maxIntRegs = (kPtrBytes == 8) ? 6u : 2u;
            const std::size_t maxFloatRegs = (kPtrBytes == 8) ? 4u : 2u;
            std::unordered_set<short> chosenInt;
            for (const short off : analysis.promotedIntLocals) {
                if (planIntSlots.size() >= maxIntRegs)
                    break;
                if (!taintedWords.count(off) && !vecWords.count(off) && !scalarFloatWords.count(off)) {
                    planIntSlots.push_back(off);
                    chosenInt.insert(off);
                }
            }
            for (const short off : analysis.promotedFloatLocals) {
                if (planFloatSlots.size() >= maxFloatRegs)
                    break;
                if (!taintedWords.count(off) && !vecWords.count(off) && !scalarIntWords.count(off) &&
                    !chosenInt.count(off)) {
                    planFloatSlots.push_back(off);
                }
            }
        }

        // Phase 2: Pure-loop entvars_t guard hoisting (LICM).
        if (config.hoistLoopGuards && config.entVars.IsValid()) {
            for (const auto& loop : analysis.loops) {
                if (loop.headerIndex >= loop.backedgeIndex || loop.backedgeIndex >= analysis.insts.size()) {
                    continue;
                }
                bool pure = true;
                std::unordered_set<short> usedEvSlots;
                std::unordered_set<short> writtenSlots;
                std::vector<VStackItem> simStack;

                auto popSim = [&](std::size_t n) {
                    if (simStack.size() >= n) {
                        simStack.resize(simStack.size() - n);
                    } else {
                        simStack.clear();
                    }
                };

                for (std::size_t k = loop.headerIndex; k <= loop.backedgeIndex; ++k) {
                    const auto& ins = analysis.insts[k];
                    const asDWORD* ip = bc + ins.wordOffset;
                    if (ins.isJumpTarget || ins.hasJitEntry) {
                        simStack.clear();
                    }
                    if (ins.opcode == asBC_ClrVPtr || ins.opcode == asBC_SetV4 || ins.opcode == asBC_CpyRtoV4 ||
                        ins.opcode == asBC_CpyVtoV4 || ins.opcode == asBC_CpyGtoV4) {
                        const short w = ReadBcSWordArg0(ip);
                        writtenSlots.insert(w);
                        if constexpr (kPtrWords == 2) {
                            writtenSlots.insert(static_cast<short>(w - 1));
                        }
                        simStack.clear();
                    } else if (ins.opcode == asBC_PSF) {
                        const short w = ReadBcSWordArg0(ip);
                        writtenSlots.insert(w);
                        if constexpr (kPtrWords == 2) {
                            writtenSlots.insert(static_cast<short>(w - 1));
                        }
                        simStack.push_back({VStackKind::PSF, w, 0, 0});
                    } else if (ins.opcode == asBC_VAR) {
                        simStack.push_back({VStackKind::VAR, ReadBcSWordArg0(ip), 0, 0});
                    } else if (ins.opcode == asBC_PshVPtr) {
                        simStack.push_back({VStackKind::PshVPtr, ReadBcSWordArg0(ip), 0, 0});
                    } else if (ins.opcode == asBC_PshV4) {
                        simStack.push_back({VStackKind::PshV4, ReadBcSWordArg0(ip), 0, 0});
                    } else if (ins.opcode == asBC_PshC4) {
                        simStack.push_back({VStackKind::PshC4, 0, ReadBcDWordArg(ip, 1), 0});
                    } else if (ins.opcode == asBC_PshNull) {
                        simStack.push_back({VStackKind::PshNull, 0, 0, 0});
                    } else if (ins.opcode == asBC_PshRPtr) {
                        simStack.push_back({VStackKind::PshRPtr, 0, 0, 0});
                    } else if (ins.opcode == asBC_PshGPtr) {
                        simStack.push_back({VStackKind::PshGPtr, 0, 0, ReadBcPtrArg(ip, 1)});
                    } else if (ins.opcode == asBC_PGA) {
                        simStack.push_back({VStackKind::PGA, 0, 0, ReadBcPtrArg(ip, 1)});
                    } else if (ins.opcode == asBC_PopPtr || ins.opcode == asBC_PopRPtr) {
                        popSim(1);
                    } else if (ins.opcode == asBC_GETREF) {
                        const int byteOff = static_cast<int>(ReadBcWordArg0(ip)) * static_cast<int>(kWordBytes);
                        const int idx = FindStackIndexAtByteOffset(simStack, byteOff);
                        if (idx >= 0 && simStack[static_cast<std::size_t>(idx)].kind == VStackKind::VAR) {
                            const short w = simStack[static_cast<std::size_t>(idx)].slot;
                            writtenSlots.insert(w);
                            if constexpr (kPtrWords == 2) {
                                writtenSlots.insert(static_cast<short>(w - 1));
                            }
                            simStack[static_cast<std::size_t>(idx)].kind = VStackKind::PSF;
                        } else {
                            pure = false;
                            break;
                        }
                    } else if (ins.opcode == asBC_GETOBJ) {
                        const int byteOff = static_cast<int>(ReadBcWordArg0(ip)) * static_cast<int>(kWordBytes);
                        const int idx = FindStackIndexAtByteOffset(simStack, byteOff);
                        if (idx >= 0 && simStack[static_cast<std::size_t>(idx)].kind == VStackKind::VAR) {
                            const short w = simStack[static_cast<std::size_t>(idx)].slot;
                            writtenSlots.insert(w);
                            if constexpr (kPtrWords == 2) {
                                writtenSlots.insert(static_cast<short>(w - 1));
                            }
                            simStack.clear();
                        } else {
                            pure = false;
                            break;
                        }
                    } else if (ins.opcode == asBC_GETOBJREF) {
                        const int byteOff = static_cast<int>(ReadBcWordArg0(ip)) * static_cast<int>(kWordBytes);
                        const int idx = FindStackIndexAtByteOffset(simStack, byteOff);
                        if (idx >= 0 && simStack[static_cast<std::size_t>(idx)].kind == VStackKind::VAR) {
                            simStack[static_cast<std::size_t>(idx)].kind = VStackKind::PshVPtr;
                        } else {
                            simStack.clear();
                        }
                    } else if (ins.opcode == asBC_COPY) {
                        const asWORD dwords = ReadBcWordArg0(ip);
                        if (simStack.size() >= 2 && simStack.back().kind == VStackKind::PSF) {
                            const short dstSlot = simStack.back().slot;
                            for (asWORD dw = 0; dw < dwords; ++dw) {
                                writtenSlots.insert(static_cast<short>(dstSlot - static_cast<short>(dw)));
                            }
                            popSim(1);
                        } else {
                            pure = false;
                            break;
                        }
                    } else if (ins.opcode == asBC_ChkNullV || ins.opcode == asBC_ChkNullS ||
                               ins.opcode == asBC_ChkRefS || ins.opcode == asBC_LABEL || ins.opcode == asBC_Block ||
                               ins.opcode == asBC_SUSPEND) {
                        continue;
                    } else if (ins.opcode == asBC_CALLSYS) {
                        const asDWORD fid = ReadBcDWordArg(ip, 1);
                        asCScriptFunction* cf =
                            (fid < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[fid] : nullptr;
                        if (cf == nullptr) {
                            pure = false;
                            break;
                        }
                        const EvCallInfo ev = ClassifyEntVars(cf);
                        const VecOpKind vk = ClassifyVec3(cf);
                        MathIntrinsicKind mk{};
                        const bool isMath = ClassifyMath(cf, mk);
                        const ArrayOpInfo arr = ClassifyArrayOp(cf);
                        if (ev.kind == EvOpKind::None && vk == VecOpKind::None && !isMath && !arr.matched) {
                            pure = false;
                            break;
                        }
                        if (ev.kind == EvOpKind::Release) {
                            pure = false;
                            break;
                        }
                        if (ev.kind == EvOpKind::FloatGet || ev.kind == EvOpKind::FloatSet ||
                            ev.kind == EvOpKind::IntGet || ev.kind == EvOpKind::IntSet || ev.kind == EvOpKind::VecGet ||
                            ev.kind == EvOpKind::VecSet) {
                            if (!simStack.empty() && simStack.back().kind == VStackKind::PshVPtr) {
                                usedEvSlots.insert(simStack.back().slot);
                            }
                            const std::size_t popN =
                                (ev.kind == EvOpKind::FloatGet || ev.kind == EvOpKind::IntGet) ? 1u : 2u;
                            popSim(popN);
                        } else if (ev.kind == EvOpKind::AddRef) {
                            popSim(1);
                        } else if (vk != VecOpKind::None) {
                            std::size_t popN = 1u;
                            switch (vk) {
                            case VecOpKind::ZeroInit:
                            case VecOpKind::Length:
                            case VecOpKind::Length2D:
                                popN = 1u;
                                break;
                            case VecOpKind::Neg:
                            case VecOpKind::Eq:
                            case VecOpKind::Dot:
                            case VecOpKind::Normalize:
                                popN = 2u;
                                break;
                            case VecOpKind::Add:
                            case VecOpKind::Sub:
                            case VecOpKind::Mul:
                            case VecOpKind::MulR:
                            case VecOpKind::Div:
                                popN = 3u;
                                break;
                            case VecOpKind::InitXYZ:
                                popN = 4u;
                                break;
                            default:
                                break;
                            }
                            popSim(popN);
                        } else if (isMath) {
                            popSim(mk == MathIntrinsicKind::Atan2F32 ? 2u : 1u);
                        } else if (arr.matched) {
                            popSim(2);
                        } else {
                            simStack.clear();
                        }
                    } else if (ins.opcode == asBC_LoadVObjR) {
                        if (k + 1 <= loop.backedgeIndex && analysis.insts[k + 1].opcode == asBC_RDR4) {
                            const asDWORD* nip = bc + analysis.insts[k + 1].wordOffset;
                            writtenSlots.insert(ReadBcSWordArg0(nip));
                            ++k;
                            simStack.clear();
                        } else {
                            pure = false;
                            break;
                        }
                    } else if (ins.opcode == asBC_SetV1 || ins.opcode == asBC_SetV2 || ins.opcode == asBC_IncVi ||
                               ins.opcode == asBC_DecVi || ins.opcode == asBC_NEGi || ins.opcode == asBC_NEGf ||
                               ins.opcode == asBC_BNOT || ins.opcode == asBC_ADDi || ins.opcode == asBC_SUBi ||
                               ins.opcode == asBC_MULi || ins.opcode == asBC_DIVi || ins.opcode == asBC_MODi ||
                               ins.opcode == asBC_DIVu || ins.opcode == asBC_MODu || ins.opcode == asBC_BAND ||
                               ins.opcode == asBC_BOR || ins.opcode == asBC_BXOR || ins.opcode == asBC_BSLL ||
                               ins.opcode == asBC_BSRL || ins.opcode == asBC_BSRA || ins.opcode == asBC_ADDIi ||
                               ins.opcode == asBC_SUBIi || ins.opcode == asBC_MULIi || ins.opcode == asBC_ADDf ||
                               ins.opcode == asBC_SUBf || ins.opcode == asBC_MULf || ins.opcode == asBC_DIVf ||
                               ins.opcode == asBC_ADDIf || ins.opcode == asBC_SUBIf || ins.opcode == asBC_MULIf ||
                               ins.opcode == asBC_iTOf || ins.opcode == asBC_fTOi || ins.opcode == asBC_sbTOi ||
                               ins.opcode == asBC_swTOi || ins.opcode == asBC_ubTOi || ins.opcode == asBC_uwTOi ||
                               ins.opcode == asBC_iTOb || ins.opcode == asBC_iTOw || ins.opcode == asBC_RDR4) {
                        writtenSlots.insert(ReadBcSWordArg0(ip));
                        simStack.clear();
                    } else if (ins.opcode == asBC_CMPi || ins.opcode == asBC_CMPIi || ins.opcode == asBC_CMPu ||
                               ins.opcode == asBC_CMPIu || ins.opcode == asBC_CMPf || ins.opcode == asBC_CMPIf ||
                               ins.opcode == asBC_CmpPtr || ins.opcode == asBC_JMP || ins.opcode == asBC_JZ ||
                               ins.opcode == asBC_JNZ || ins.opcode == asBC_JS || ins.opcode == asBC_JNS ||
                               ins.opcode == asBC_JP || ins.opcode == asBC_JNP || ins.opcode == asBC_TZ ||
                               ins.opcode == asBC_TNZ || ins.opcode == asBC_TS || ins.opcode == asBC_TNS ||
                               ins.opcode == asBC_TP || ins.opcode == asBC_TNP || ins.opcode == asBC_CpyVtoR4 ||
                               ins.opcode == asBC_CpyVtoG4 || ins.opcode == asBC_ClrHi || ins.opcode == asBC_CHKREF ||
                               ins.opcode == asBC_PshG4 || ins.opcode == asBC_LDG || ins.opcode == asBC_JitEntry) {
                        simStack.clear();
                    } else {
                        pure = false;
                        break;
                    }
                }

                if (!pure || usedEvSlots.empty()) {
                    continue;
                }
                bool overlaps = false;
                for (const auto& prevHl : hoistedLoopPlans) {
                    if (!(loop.backedgeIndex < prevHl.headerIndex || loop.headerIndex > prevHl.backedgeIndex)) {
                        overlaps = true;
                        break;
                    }
                }
                if (overlaps) {
                    continue;
                }

                HoistedLoopPlan plan;
                plan.headerIndex = loop.headerIndex;
                plan.backedgeIndex = loop.backedgeIndex;
                for (const short ws : usedEvSlots) {
                    if (writtenSlots.count(ws)) {
                        continue;
                    }
                    if constexpr (kPtrWords == 2) {
                        if (writtenSlots.count(static_cast<short>(ws - 1))) {
                            continue;
                        }
                    }
                    plan.wrapperSlots.push_back(ws);
                }
                if (!plan.wrapperSlots.empty()) {
                    std::sort(plan.wrapperSlots.begin(), plan.wrapperSlots.end());
                    hoistedLoopPlans.push_back(std::move(plan));
                }
            }
        }

        return true;
    }

    asmjit::Label LabelForWordOffset(std::size_t wordOff) const {
        const auto it = analysis.wordOffsetToInst.find(wordOff);
        return (it != analysis.wordOffsetToInst.end()) ? instLabels[it->second] : exitLabel;
    }

    void EmitReturnIfNonZero(const asmjit::x86::Gp& flag) {
        cc.test(flag, flag);
        cc.jnz(exitLabel);
    }

    void EmitSysSlow(const asDWORD* ip, asDWORD funcId, const asmjit::Label& done) {
        FlushVmState();
        asmjit::x86::Gp stop = cc.new_gp32("t2_stop");
        asmjit::InvokeNode* call = nullptr;
        cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallSysFunc),
                  asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(funcId));
        call->set_ret(0, stop);
        EmitReturnIfNonZero(stop);
        ReloadVmState();
        cc.jmp(done);
    }

    void EmitBackedgePoll(const asDWORD* ip) {
        if (config.ignoreSuspend || !config.backedgeSuspendPoll) {
            return;
        }
        if (!hasPollCounter) {
            pollCounter = cc.new_gp32("t2_pcnt");
            cc.mov(pollCounter, asmjit::imm(config.backedgePollStride));
            hasPollCounter = true;
        }
        asmjit::Label skip = cc.new_label();
        cc.dec(pollCounter);
        cc.jnz(skip);
        cc.mov(pollCounter, asmjit::imm(config.backedgePollStride));
        FlushVmState();
        asmjit::x86::Gp stop = cc.new_gp32("t2_pstop");
        asmjit::InvokeNode* call = nullptr;
        cc.invoke(asmjit::Out(call), asmjit::imm(&JitPollSuspendSteps),
                  asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
        call->set_arg(0, regsPtr);
        call->set_arg(1, asmjit::imm(config.backedgePollStride));
        call->set_arg(2, asmjit::imm(ip));
        call->set_ret(0, stop);
        EmitReturnIfNonZero(stop);
        ReloadVmState();
        cc.bind(skip);
    }

    bool TryEmitVecOpVStack(std::size_t index, asCScriptFunction* callee, VecOpKind vk) {
        const asDWORD* ip = bc + analysis.insts[index].wordOffset;
        const asDWORD funcId = ReadBcDWordArg(ip, 1);

        if (vk == VecOpKind::ZeroInit && vStack.size() >= 1 && vStack.back().kind == VStackKind::PSF) {
            const short slot = vStack.back().slot;
            vStack.pop_back();
            if (auto vit = vecRegs.find(slot); vit != vecRegs.end()) {
                // Dead Vector() ctor elimination: skip zero-init if immediately overwritten by VecGet/VecOp.
                bool deadCtor = false;
                for (std::size_t look = index + 1; look < std::min(index + 8, analysis.insts.size()); ++look) {
                    const auto& ni = analysis.insts[look];
                    if (ni.isJumpTarget || ni.hasJitEntry)
                        break;
                    const asDWORD* nip = bc + ni.wordOffset;
                    if ((ni.opcode == asBC_PSF || ni.opcode == asBC_VAR) && ReadBcSWordArg0(nip) == slot) {
                        continue;
                    }
                    if (ni.opcode == asBC_GETREF || ni.opcode == asBC_GETOBJREF || ni.opcode == asBC_PshVPtr ||
                        ni.opcode == asBC_PshC4 || ni.opcode == asBC_PshV4) {
                        continue;
                    }
                    if (ni.opcode == asBC_CALLSYS) {
                        const asDWORD nfid = ReadBcDWordArg(nip, 1);
                        asCScriptFunction* ncf =
                            (nfid < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[nfid] : nullptr;
                        const EvCallInfo nev = ClassifyEntVars(ncf);
                        const VecOpKind nvk = ClassifyVec3(ncf);
                        if (nev.kind == EvOpKind::VecGet || nvk == VecOpKind::Add || nvk == VecOpKind::Sub ||
                            nvk == VecOpKind::Mul || nvk == VecOpKind::MulR || nvk == VecOpKind::Div ||
                            nvk == VecOpKind::Neg || nvk == VecOpKind::Normalize) {
                            deadCtor = true;
                        }
                    }
                    break;
                }
                if (!deadCtor) {
                    cc.xorps(vit->second, vit->second);
                }
                return true;
            }
            asmjit::x86::Gp p = cc.new_gp_ptr("t2_vz_p");
            cc.lea(p, FpSlot(slot, static_cast<std::uint32_t>(kPtrBytes)));
            cc.mov(asmjit::x86::dword_ptr(p, 0), asmjit::imm(0));
            cc.mov(asmjit::x86::dword_ptr(p, 4), asmjit::imm(0));
            cc.mov(asmjit::x86::dword_ptr(p, 8), asmjit::imm(0));
            return true;
        }

        if (vk == VecOpKind::InitXYZ && vStack.size() >= 4) {
            const VStackItem& zIt = vStack[vStack.size() - 4];
            const VStackItem& yIt = vStack[vStack.size() - 3];
            const VStackItem& xIt = vStack[vStack.size() - 2];
            const VStackItem& selfIt = vStack[vStack.size() - 1];
            if (selfIt.kind == VStackKind::PSF && (xIt.kind == VStackKind::PshC4 || xIt.kind == VStackKind::PshV4) &&
                (yIt.kind == VStackKind::PshC4 || yIt.kind == VStackKind::PshV4) &&
                (zIt.kind == VStackKind::PshC4 || zIt.kind == VStackKind::PshV4)) {
                asmjit::x86::Vec vx = cc.new_xmm("t2_ix");
                asmjit::x86::Vec vy = cc.new_xmm("t2_iy");
                asmjit::x86::Vec vz = cc.new_xmm("t2_iz");
                LoadFloatItem(xIt, vx);
                LoadFloatItem(yIt, vy);
                LoadFloatItem(zIt, vz);
                cc.unpcklps(vx, vy);
                cc.movlhps(vx, vz);
                StoreVecItem(selfIt, vx);
                vStack.resize(vStack.size() - 4);
                return true;
            }
        }

        if ((vk == VecOpKind::Add || vk == VecOpKind::Sub) && vStack.size() >= 3) {
            const VStackItem bIt = vStack[vStack.size() - 3];
            const VStackItem retIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && retIt.kind == VStackKind::PSF && bIt.kind == VStackKind::PSF) {
                vStack.resize(vStack.size() - 3);
                cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::x86::Vec av = LoadVecItem(aIt, "t2_va");
                asmjit::x86::Vec bv = LoadVecItem(bIt, "t2_vb");
                asmjit::x86::Vec dst = cc.new_xmm("t2_vr");
                if (useAvx) {
                    if (vk == VecOpKind::Add) {
                        cc.vaddps(dst, av, bv);
                    } else {
                        cc.vsubps(dst, av, bv);
                    }
                } else {
                    cc.movaps(dst, av);
                    if (vk == VecOpKind::Add) {
                        cc.addps(dst, bv);
                    } else {
                        cc.subps(dst, bv);
                    }
                }
                StoreVecItem(retIt, dst);
                return true;
            }
        }

        if ((vk == VecOpKind::Mul || vk == VecOpKind::MulR || vk == VecOpKind::Div) && vStack.size() >= 3) {
            const VStackItem sIt = vStack[vStack.size() - 3];
            const VStackItem retIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && retIt.kind == VStackKind::PSF &&
                (sIt.kind == VStackKind::PshC4 || sIt.kind == VStackKind::PshV4)) {
                vStack.resize(vStack.size() - 3);
                cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::x86::Vec av = LoadVecItem(aIt, "t2_vma");
                asmjit::x86::Vec s = cc.new_xmm("t2_vms_s");
                LoadFloatItem(sIt, s);
                cc.shufps(s, s, asmjit::imm(0x00));
                asmjit::x86::Vec dst = cc.new_xmm("t2_vmr");
                if (useAvx) {
                    if (vk == VecOpKind::Div) {
                        cc.vdivps(dst, av, s);
                    } else {
                        cc.vmulps(dst, av, s);
                    }
                } else {
                    cc.movaps(dst, av);
                    if (vk == VecOpKind::Div) {
                        cc.divps(dst, s);
                    } else {
                        cc.mulps(dst, s);
                    }
                }
                StoreVecItem(retIt, dst);
                return true;
            }
        }

        if (vk == VecOpKind::Neg && vStack.size() >= 2) {
            const VStackItem retIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && retIt.kind == VStackKind::PSF) {
                vStack.resize(vStack.size() - 2);
                cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::x86::Vec av = LoadVecItem(aIt, "t2_nga");
                asmjit::x86::Vec mask = cc.new_xmm("t2_ngm");
                asmjit::x86::Gp signBits = cc.new_gp32("t2_ngb");
                cc.mov(signBits, asmjit::imm(0x80000000u));
                cc.movd(mask, signBits);
                cc.shufps(mask, mask, asmjit::imm(0x00));
                asmjit::x86::Vec dst = cc.new_xmm("t2_ngr");
                if (useAvx) {
                    cc.vxorps(dst, av, mask);
                } else {
                    cc.movaps(dst, av);
                    cc.xorps(dst, mask);
                }
                StoreVecItem(retIt, dst);
                return true;
            }
        }

        if (vk == VecOpKind::Eq && vStack.size() >= 2) {
            const VStackItem bIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && bIt.kind == VStackKind::PSF) {
                vStack.resize(vStack.size() - 2);
                asmjit::x86::Vec av = LoadVecItem(aIt, "t2_eqa");
                asmjit::x86::Vec bv = LoadVecItem(bIt, "t2_eqb");
                asmjit::x86::Vec cmp = cc.new_xmm("t2_eqc");
                asmjit::x86::Gp mask = cc.new_gp32("t2_eqm");
                asmjit::x86::Gp res = cc.new_gp32("t2_eqr");
                if (useAvx) {
                    cc.vcmpps(cmp, av, bv, asmjit::imm(0));
                } else {
                    cc.movaps(cmp, av);
                    cc.cmpps(cmp, bv, asmjit::imm(0));
                }
                cc.movmskps(mask, cmp);
                cc.and_(mask, asmjit::imm(7));
                cc.xor_(res, res);
                cc.cmp(mask, asmjit::imm(7));
                cc.sete(res.r8());
                cc.mov(RegPtr(kRegValueRegister, 4), res);
                cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                return true;
            }
        }

        if ((vk == VecOpKind::Length || vk == VecOpKind::Length2D) && vStack.size() >= 1 &&
            vStack.back().kind == VStackKind::PSF) {
            const VStackItem aIt = vStack.back();
            vStack.pop_back();
            asmjit::x86::Vec av = LoadVecItem(aIt, "t2_vla");
            asmjit::x86::Vec res = cc.new_xmm("t2_vlen");
            if (useSse41) {
                cc.movaps(res, av);
                cc.dpps(res, res, asmjit::imm(vk == VecOpKind::Length ? 0x71 : 0x31));
                cc.sqrtss(res, res);
            } else {
                asmjit::x86::Vec vy = cc.new_xmm("t2_vly");
                cc.movss(res, av);
                cc.mulss(res, res);
                cc.movaps(vy, av);
                cc.shufps(vy, vy, asmjit::imm(0x55));
                cc.mulss(vy, vy);
                cc.addss(res, vy);
                if (vk == VecOpKind::Length) {
                    asmjit::x86::Vec vz = cc.new_xmm("t2_vlz");
                    cc.movhlps(vz, av);
                    cc.mulss(vz, vz);
                    cc.addss(res, vz);
                }
                cc.sqrtss(res, res);
            }
            cc.movss(RegPtr(kRegValueRegister, 4), res);
            return true;
        }

        if (vk == VecOpKind::Dot && vStack.size() >= 2) {
            const VStackItem bIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && bIt.kind == VStackKind::PSF) {
                vStack.resize(vStack.size() - 2);
                asmjit::x86::Vec av = LoadVecItem(aIt, "t2_vda");
                asmjit::x86::Vec bv = LoadVecItem(bIt, "t2_vdb");
                asmjit::x86::Vec res = cc.new_xmm("t2_vdot");
                if (useSse41) {
                    cc.movaps(res, av);
                    cc.dpps(res, bv, asmjit::imm(0x71));
                } else {
                    asmjit::x86::Vec ay = cc.new_xmm("t2_vdy");
                    asmjit::x86::Vec by = cc.new_xmm("t2_vby");
                    asmjit::x86::Vec az = cc.new_xmm("t2_vdz");
                    asmjit::x86::Vec bz = cc.new_xmm("t2_vbz");
                    cc.movss(res, av);
                    cc.mulss(res, bv);
                    cc.movaps(ay, av);
                    cc.movaps(by, bv);
                    cc.shufps(ay, ay, asmjit::imm(0x55));
                    cc.shufps(by, by, asmjit::imm(0x55));
                    cc.mulss(ay, by);
                    cc.addss(res, ay);
                    cc.movhlps(az, av);
                    cc.movhlps(bz, bv);
                    cc.mulss(az, bz);
                    cc.addss(res, az);
                }
                cc.movss(RegPtr(kRegValueRegister, 4), res);
                return true;
            }
        }

        if (vk == VecOpKind::Normalize && vStack.size() >= 2) {
            const VStackItem retIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && retIt.kind == VStackKind::PSF) {
                vStack.resize(vStack.size() - 2);
                cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::x86::Vec av = LoadVecItem(aIt, "t2_na");
                asmjit::x86::Vec len = cc.new_xmm("t2_nlen");
                asmjit::x86::Vec zero = cc.new_xmm("t2_nz");
                asmjit::x86::Vec dst = cc.new_xmm("t2_nr");
                asmjit::Label zeroLbl = cc.new_label();
                asmjit::Label doneLbl = cc.new_label();
                if (useSse41) {
                    cc.movaps(len, av);
                    cc.dpps(len, len, asmjit::imm(0x71));
                    cc.sqrtss(len, len);
                } else {
                    asmjit::x86::Vec vy = cc.new_xmm("t2_ny");
                    asmjit::x86::Vec vz = cc.new_xmm("t2_nz2");
                    cc.movss(len, av);
                    cc.mulss(len, len);
                    cc.movaps(vy, av);
                    cc.shufps(vy, vy, asmjit::imm(0x55));
                    cc.mulss(vy, vy);
                    cc.addss(len, vy);
                    cc.movhlps(vz, av);
                    cc.mulss(vz, vz);
                    cc.addss(len, vz);
                    cc.sqrtss(len, len);
                }
                cc.xorps(zero, zero);
                cc.ucomiss(len, zero);
                cc.jp(zeroLbl);
                cc.jbe(zeroLbl);
                asmjit::x86::Gp oneBits = cc.new_gp32("t2_n1");
                asmjit::x86::Vec inv = cc.new_xmm("t2_ninv");
                cc.mov(oneBits, asmjit::imm(0x3F800000u));
                cc.movd(inv, oneBits);
                cc.divss(inv, len);
                cc.shufps(inv, inv, asmjit::imm(0x00));
                if (useAvx) {
                    cc.vmulps(dst, av, inv);
                } else {
                    cc.movaps(dst, av);
                    cc.mulps(dst, inv);
                }
                cc.jmp(doneLbl);
                cc.bind(zeroLbl);
                cc.xorps(dst, dst);
                cc.bind(doneLbl);
                StoreVecItem(retIt, dst);
                return true;
            }
        }

        (void)callee;
        (void)funcId;
        return false;
    }

    bool TryEmitEntVarsVStack(std::size_t index, asCScriptFunction* callee, const EvCallInfo& ev) {
        const asDWORD* ip = bc + analysis.insts[index].wordOffset;
        const asDWORD funcId = ReadBcDWordArg(ip, 1);

        auto flushPrefix = [&](std::size_t keepTop) {
            if (vStack.size() <= keepTop) {
                return;
            }
            const std::size_t prefixCount = vStack.size() - keepTop;
            int totalBytes = 0;
            for (std::size_t i = 0; i < prefixCount; ++i) {
                totalBytes += ItemSizeBytes(vStack[i]);
            }
            cc.sub(spPtr, asmjit::imm(totalBytes));
            int curOff = 0;
            for (std::size_t i = prefixCount; i > 0; --i) {
                EmitMaterializeItem(vStack[i - 1], curOff);
                curOff += ItemSizeBytes(vStack[i - 1]);
            }
            vStack.erase(vStack.begin(), vStack.begin() + static_cast<std::ptrdiff_t>(prefixCount));
        };

        if (ev.kind == EvOpKind::VecGet && vStack.size() >= 2) {
            const VStackItem retIt = vStack[vStack.size() - 2];
            const VStackItem wrapIt = vStack[vStack.size() - 1];
            if (wrapIt.kind == VStackKind::PshVPtr && retIt.kind == VStackKind::PSF) {
                flushPrefix(2);
                vStack.clear();
                asmjit::Label slow = cc.new_label();
                asmjit::Label done = cc.new_label();
                asmjit::x86::Gp raw;
                if (const HoistedEvGuard* hg = FindHoistedGuard(index, wrapIt.slot)) {
                    raw = hg->rawReg;
                    if (!config.entVars.unchecked) {
                        cc.test(hg->statusReg, hg->statusReg);
                        cc.jz(slow);
                    } else {
                        cc.test(raw, raw);
                        cc.jz(slow);
                    }
                } else {
                    asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_vg_w");
                    raw = cc.new_gp_ptr("t2_vg_r");
                    cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                    EmitEntVarsCheckRaw(wrap, raw, nullptr, slow);
                }
                cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                if (auto rVit = vecRegs.find(retIt.slot); rVit != vecRegs.end()) {
                    LoadVecFromMem(rVit->second, raw, static_cast<std::int32_t>(ev.rawOffset));
                } else {
                    asmjit::x86::Gp rp = cc.new_gp_ptr("t2_vg_rp");
                    asmjit::x86::Vec lo = cc.new_xmm("t2_vg_lo");
                    asmjit::x86::Gp z = cc.new_gp32("t2_vg_z");
                    cc.lea(rp, FpSlot(retIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.movq(lo, asmjit::x86::qword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)));
                    cc.mov(z, asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset) + 8));
                    cc.movq(asmjit::x86::qword_ptr(rp, 0), lo);
                    cc.mov(asmjit::x86::dword_ptr(rp, 8), z);
                }
                cc.jmp(done);
                cc.bind(slow);
                vStack.push_back(retIt);
                vStack.push_back(wrapIt);
                EmitSysSlow(ip, funcId, done);
                cc.bind(done);
                return true;
            }
        }

        if (ev.kind == EvOpKind::VecSet && vStack.size() >= 2) {
            const VStackItem srcIt = vStack[vStack.size() - 2];
            const VStackItem wrapIt = vStack[vStack.size() - 1];
            if (wrapIt.kind == VStackKind::PshVPtr && srcIt.kind == VStackKind::PSF) {
                flushPrefix(2);
                vStack.clear();
                asmjit::Label slow = cc.new_label();
                asmjit::Label done = cc.new_label();
                asmjit::x86::Gp raw;
                if (const HoistedEvGuard* hg = FindHoistedGuard(index, wrapIt.slot)) {
                    raw = hg->rawReg;
                    if (!config.entVars.unchecked) {
                        cc.cmp(hg->statusReg, asmjit::imm(2));
                        cc.jb(slow);
                    } else {
                        cc.test(raw, raw);
                        cc.jz(slow);
                    }
                } else {
                    asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_vs_w");
                    raw = cc.new_gp_ptr("t2_vs_r");
                    asmjit::x86::Gp st = cc.new_gp32("t2_vs_st");
                    cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                    EmitEntVarsCheckRaw(wrap, raw, &st, slow);
                    cc.cmp(st, asmjit::imm(2));
                    cc.jb(slow);
                }
                if (auto sVit = vecRegs.find(srcIt.slot); sVit != vecRegs.end()) {
                    StoreVecToMem(raw, sVit->second, static_cast<std::int32_t>(ev.rawOffset));
                } else {
                    asmjit::x86::Gp sp = cc.new_gp_ptr("t2_vs_sp");
                    asmjit::x86::Vec lo = cc.new_xmm("t2_vs_lo");
                    asmjit::x86::Gp z = cc.new_gp32("t2_vs_z");
                    cc.lea(sp, FpSlot(srcIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.movq(lo, asmjit::x86::qword_ptr(sp, 0));
                    cc.mov(z, asmjit::x86::dword_ptr(sp, 8));
                    cc.movq(asmjit::x86::qword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)), lo);
                    cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset) + 8), z);
                }
                cc.jmp(done);
                cc.bind(slow);
                vStack.push_back(srcIt);
                vStack.push_back(wrapIt);
                EmitSysSlow(ip, funcId, done);
                cc.bind(done);
                return true;
            }
        }

        if ((ev.kind == EvOpKind::FloatGet || ev.kind == EvOpKind::IntGet) && vStack.size() >= 1 &&
            vStack.back().kind == VStackKind::PshVPtr) {
            const VStackItem wrapIt = vStack.back();
            flushPrefix(1);
            vStack.clear();
            asmjit::Label slow = cc.new_label();
            asmjit::Label done = cc.new_label();
            asmjit::x86::Gp raw;
            if (const HoistedEvGuard* hg = FindHoistedGuard(index, wrapIt.slot)) {
                raw = hg->rawReg;
                if (!config.entVars.unchecked) {
                    cc.test(hg->statusReg, hg->statusReg);
                    cc.jz(slow);
                } else {
                    cc.test(raw, raw);
                    cc.jz(slow);
                }
            } else {
                asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_eg_w");
                raw = cc.new_gp_ptr("t2_eg_r");
                cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                EmitEntVarsCheckRaw(wrap, raw, nullptr, slow);
            }
            asmjit::x86::Gp val = cc.new_gp32("t2_ev_g");
            cc.mov(val, asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)));
            cc.mov(RegPtr(kRegValueRegister, 4), val);
            cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
            cc.jmp(done);
            cc.bind(slow);
            vStack.push_back(wrapIt);
            EmitSysSlow(ip, funcId, done);
            cc.bind(done);
            return true;
        }

        if ((ev.kind == EvOpKind::FloatSet || ev.kind == EvOpKind::IntSet) && vStack.size() >= 2) {
            const VStackItem valIt = vStack[vStack.size() - 2];
            const VStackItem wrapIt = vStack[vStack.size() - 1];
            if (wrapIt.kind == VStackKind::PshVPtr &&
                (valIt.kind == VStackKind::PshC4 || valIt.kind == VStackKind::PshV4)) {
                flushPrefix(2);
                vStack.clear();
                asmjit::Label slow = cc.new_label();
                asmjit::Label done = cc.new_label();
                asmjit::x86::Gp raw;
                if (const HoistedEvGuard* hg = FindHoistedGuard(index, wrapIt.slot)) {
                    raw = hg->rawReg;
                    if (!config.entVars.unchecked) {
                        cc.cmp(hg->statusReg, asmjit::imm(2));
                        cc.jb(slow);
                    } else {
                        cc.test(raw, raw);
                        cc.jz(slow);
                    }
                } else {
                    asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_es_w");
                    raw = cc.new_gp_ptr("t2_es_r");
                    asmjit::x86::Gp st = cc.new_gp32("t2_es_st");
                    cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                    EmitEntVarsCheckRaw(wrap, raw, &st, slow);
                    cc.cmp(st, asmjit::imm(2));
                    cc.jb(slow);
                }
                if (valIt.kind == VStackKind::PshC4) {
                    cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)),
                           asmjit::imm(valIt.imm32));
                } else if (auto fit = floatRegs.find(valIt.slot); fit != floatRegs.end()) {
                    cc.movss(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)), fit->second);
                } else if (auto iit = intRegs.find(valIt.slot); iit != intRegs.end()) {
                    cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)), iit->second);
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("t2_ev_sv");
                    cc.mov(v, FpSlot(valIt.slot, 4));
                    cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)), v);
                }
                cc.jmp(done);
                cc.bind(slow);
                vStack.push_back(valIt);
                vStack.push_back(wrapIt);
                EmitSysSlow(ip, funcId, done);
                cc.bind(done);
                return true;
            }
        }

        if ((ev.kind == EvOpKind::AddRef || ev.kind == EvOpKind::Release) && vStack.size() >= 1 &&
            vStack.back().kind == VStackKind::PshVPtr) {
            const VStackItem wrapIt = vStack.back();
            flushPrefix(1);
            vStack.clear();
            asmjit::Label slow = cc.new_label();
            asmjit::Label done = cc.new_label();
            asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_rc_w");
            cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(wrap, wrap);
            cc.jz(slow);
            if (ev.kind == EvOpKind::AddRef) {
                cc.inc(asmjit::x86::dword_ptr(wrap, static_cast<std::int32_t>(config.entVars.refCountOffset)));
            } else {
                cc.cmp(asmjit::x86::dword_ptr(wrap, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                       asmjit::imm(1));
                cc.jle(slow);
                cc.dec(asmjit::x86::dword_ptr(wrap, static_cast<std::int32_t>(config.entVars.refCountOffset)));
            }
            cc.jmp(done);
            cc.bind(slow);
            vStack.push_back(wrapIt);
            EmitSysSlow(ip, funcId, done);
            cc.bind(done);
            return true;
        }

        (void)callee;
        return false;
    }

    bool TryEmitFusedCmpJmp(std::size_t cmpIndex, const DecodedInst& cmpInst, const DecodedInst& jmpInst) {
        if (jmpInst.isJumpTarget || jmpInst.hasJitEntry) {
            return false;
        }
        const asDWORD* cmpIp = bc + cmpInst.wordOffset;
        const asDWORD* jmpIp = bc + jmpInst.wordOffset;
        const int rel = ReadBcIntArg(jmpIp, 1);
        const std::int64_t targetWord = static_cast<std::int64_t>(jmpInst.wordOffset) + jmpInst.sizeWords + rel;
        if (targetWord < 0) {
            return false;
        }
        asmjit::Label target = LabelForWordOffset(static_cast<std::size_t>(targetWord));
        const HoistedLoopInfo* outsideEntryHl = nullptr;
        const auto tgtIt = analysis.wordOffsetToInst.find(static_cast<std::size_t>(targetWord));
        if (tgtIt != analysis.wordOffsetToInst.end()) {
            const HoistedLoopInfo* hl = FindHoistedLoopContaining(tgtIt->second);
            if (hl != nullptr && IsOutsideLoop(*hl, cmpIndex + 1)) {
                outsideEntryHl = hl;
            }
        }

        if (cmpInst.opcode == asBC_CMPi || cmpInst.opcode == asBC_CMPIi || cmpInst.opcode == asBC_CMPu ||
            cmpInst.opcode == asBC_CMPIu) {
            const bool isSigned = (cmpInst.opcode == asBC_CMPi || cmpInst.opcode == asBC_CMPIi);
            const bool isImm = (cmpInst.opcode == asBC_CMPIi || cmpInst.opcode == asBC_CMPIu);
            asmjit::x86::Gp a = cc.new_gp32("t2_fc_a");
            LoadIntVal(a, ReadBcSWordArg0(cmpIp));
            if (isImm) {
                cc.cmp(a, asmjit::imm(ReadBcIntArg(cmpIp, 1)));
            } else {
                const short rhs = ReadBcSWordArg1(cmpIp);
                if (auto rit = intRegs.find(rhs); rit != intRegs.end()) {
                    cc.cmp(a, rit->second);
                } else {
                    cc.cmp(a, FpSlot(rhs, 4));
                }
            }
            auto emitBranch = [&](asmjit::Label dst) {
                switch (jmpInst.opcode) {
                case asBC_JZ:
                    cc.je(dst);
                    break;
                case asBC_JNZ:
                    cc.jne(dst);
                    break;
                case asBC_JS:
                    if (isSigned)
                        cc.jl(dst);
                    else
                        cc.jb(dst);
                    break;
                case asBC_JNS:
                    if (isSigned)
                        cc.jge(dst);
                    else
                        cc.jae(dst);
                    break;
                case asBC_JP:
                    if (isSigned)
                        cc.jg(dst);
                    else
                        cc.ja(dst);
                    break;
                case asBC_JNP:
                    if (isSigned)
                        cc.jle(dst);
                    else
                        cc.jbe(dst);
                    break;
                default:
                    break;
                }
            };
            auto emitInverted = [&](asmjit::Label dst) {
                switch (jmpInst.opcode) {
                case asBC_JZ:
                    cc.jne(dst);
                    return true;
                case asBC_JNZ:
                    cc.je(dst);
                    return true;
                case asBC_JS:
                    if (isSigned)
                        cc.jge(dst);
                    else
                        cc.jae(dst);
                    return true;
                case asBC_JNS:
                    if (isSigned)
                        cc.jl(dst);
                    else
                        cc.jb(dst);
                    return true;
                case asBC_JP:
                    if (isSigned)
                        cc.jle(dst);
                    else
                        cc.jbe(dst);
                    return true;
                case asBC_JNP:
                    if (isSigned)
                        cc.jg(dst);
                    else
                        cc.ja(dst);
                    return true;
                default:
                    return false;
                }
            };
            if (outsideEntryHl != nullptr) {
                asmjit::Label skip = cc.new_label();
                if (!emitInverted(skip)) {
                    return false;
                }
                if (jmpInst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll) {
                    EmitBackedgePoll(jmpIp);
                }
                EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*outsideEntryHl));
                cc.jmp(target);
                cc.bind(skip);
            } else if (jmpInst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll) {
                asmjit::Label fall = cc.new_label();
                if (!emitInverted(fall)) {
                    return false;
                }
                EmitBackedgePoll(jmpIp);
                cc.jmp(target);
                cc.bind(fall);
            } else {
                emitBranch(target);
            }
            return true;
        }
        return false;
    }

    bool Emit() {
        if (analysis.jitEntries.empty() || analysis.insts.empty()) {
            return false;
        }
        if (!AnalyzeEligibilityAndPlans()) {
            return false;
        }

        asmjit::FuncNode* fn = cc.add_func(asmjit::FuncSignature::build<void, asSVMRegisters*, asPWORD>());
        if (fn == nullptr) {
            return false;
        }

        for (const short off : planVecSlots) {
            vecRegs[off] = cc.new_xmm("sra_v");
        }
        for (const short off : planIntSlots) {
            intRegs[off] = cc.new_gp32("reg_i");
        }
        for (const short off : planFloatSlots) {
            floatRegs[off] = cc.new_xmm("reg_f");
        }
        for (const auto& plan : hoistedLoopPlans) {
            HoistedLoopInfo hl;
            hl.headerIndex = plan.headerIndex;
            hl.backedgeIndex = plan.backedgeIndex;
            for (const short ws : plan.wrapperSlots) {
                HoistedEvGuard g;
                g.wrapperSlot = ws;
                g.rawReg = cc.new_gp_ptr("h_raw");
                if (!config.entVars.unchecked) {
                    g.statusReg = cc.new_gp32("h_st");
                }
                hl.guards[ws] = g;
                ++stats.hoistedGuards;
            }
            hoistedLoops.push_back(std::move(hl));
        }

        regsPtr = cc.new_gp_ptr("t2_regs");
        jitArg = cc.new_gp_ptr("t2_jarg");
        fpPtr = cc.new_gp_ptr("t2_fp");
        spPtr = cc.new_gp_ptr("t2_sp");
        fn->set_arg(0, regsPtr);
        fn->set_arg(1, jitArg);

        exitLabel = cc.new_label();
        instLabels.resize(analysis.insts.size());
        for (std::size_t i = 0; i < analysis.insts.size(); ++i) {
            instLabels[i] = cc.new_label();
        }

        cc.mov(fpPtr, RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)));
        cc.mov(spPtr, RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)));
        ReloadAllRegsFromFrame();

        for (auto& hl : hoistedLoops) {
            for (auto& kv : hl.guards) {
                cc.xor_(kv.second.rawReg, kv.second.rawReg);
                if (!config.entVars.unchecked) {
                    cc.xor_(kv.second.statusReg, kv.second.statusReg);
                }
            }
        }

        if (!config.ignoreSuspend && config.backedgeSuspendPoll && analysis.hasBackedges) {
            pollCounter = cc.new_gp32("t2_pcnt");
            cc.mov(pollCounter, asmjit::imm(config.backedgePollStride));
            hasPollCounter = true;
        }

        if (analysis.jitEntries.size() == 1) {
            const std::size_t eIdx = analysis.jitEntries[0].instIndex;
            if (const HoistedLoopInfo* hl = FindHoistedLoopContaining(eIdx)) {
                EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*hl));
            }
            cc.jmp(instLabels[eIdx]);
        } else {
            for (const auto& entry : analysis.jitEntries) {
                const HoistedLoopInfo* hl = FindHoistedLoopContaining(entry.instIndex);
                if (hl != nullptr) {
                    asmjit::Label miss = cc.new_label();
                    cc.cmp(jitArg, asmjit::imm(entry.jitArg));
                    cc.jne(miss);
                    EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*hl));
                    cc.jmp(instLabels[entry.instIndex]);
                    cc.bind(miss);
                } else {
                    cc.cmp(jitArg, asmjit::imm(entry.jitArg));
                    cc.je(instLabels[entry.instIndex]);
                }
            }
            cc.jmp(exitLabel);
        }

        std::vector<bool> reachable(analysis.insts.size(), false);
        std::vector<std::size_t> work;
        work.reserve(analysis.insts.size());
        for (const auto& entry : analysis.jitEntries) {
            if (entry.instIndex < analysis.insts.size() && !reachable[entry.instIndex]) {
                reachable[entry.instIndex] = true;
                work.push_back(entry.instIndex);
            }
        }
        while (!work.empty()) {
            const std::size_t idx = work.back();
            work.pop_back();
            const auto& rinst = analysis.insts[idx];
            if (rinst.opcode != asBC_JMP && rinst.opcode != asBC_RET && idx + 1 < analysis.insts.size() &&
                !reachable[idx + 1]) {
                reachable[idx + 1] = true;
                work.push_back(idx + 1);
            }
            if (IsBranchOpcode(rinst.opcode)) {
                const int rel = ReadBcIntArg(bc + rinst.wordOffset, 1);
                const std::int64_t tw = static_cast<std::int64_t>(rinst.wordOffset) + rinst.sizeWords + rel;
                if (tw >= 0) {
                    const auto tit = analysis.wordOffsetToInst.find(static_cast<std::size_t>(tw));
                    if (tit != analysis.wordOffsetToInst.end() && !reachable[tit->second]) {
                        reachable[tit->second] = true;
                        work.push_back(tit->second);
                    }
                }
            }
        }

        bool unreachable = true;
        for (std::size_t i = 0; i < analysis.insts.size(); ++i) {
            if (!reachable[i]) {
                continue;
            }
            const auto& inst = analysis.insts[i];
            const bool isBlockEntry = inst.isJumpTarget || inst.hasJitEntry;
            if (isBlockEntry) {
                if (!unreachable) {
                    FlushVStack();
                    if (i > 0) {
                        if (const HoistedLoopInfo* hl = FindHoistedLoopContaining(i);
                            hl != nullptr && IsOutsideLoop(*hl, i - 1)) {
                            EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*hl));
                        }
                    }
                }
                vStack.clear();
                cc.bind(instLabels[i]);
                unreachable = false;
            }
            if (unreachable) {
                continue;
            }
            lastWasExit = false;

            const asDWORD* ip = bc + inst.wordOffset;
            const asDWORD* nextIp = ip + inst.sizeWords;

            // Virtual stack push ops (pure compile-time buffering inside basic block).
            switch (inst.opcode) {
            case asBC_LABEL:
            case asBC_Block:
                continue;
            case asBC_JitEntry:
                if (i == analysis.jitEntries[0].instIndex && analysis.hasCallsOrAllocs && !config.ignoreSuspend &&
                    config.backedgeSuspendPoll) {
                    FlushVmState();
                    asmjit::x86::Gp stop = cc.new_gp32("t2_estop");
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitPollSuspendSteps),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(config.entryPollSteps));
                    call->set_arg(2, asmjit::imm(nextIp));
                    call->set_ret(0, stop);
                    EmitReturnIfNonZero(stop);
                    ReloadVmState();
                }
                continue;
            case asBC_SUSPEND:
                if (config.ignoreSuspend || config.backedgeSuspendPoll) {
                    continue;
                }
                FlushVmState();
                {
                    asmjit::Label cont = cc.new_label();
                    cc.cmp(RegPtr(kRegDoProcessSuspend, 1), asmjit::imm(0));
                    cc.je(cont);
                    asmjit::x86::Gp ipR = cc.new_gp_ptr("t2_sip");
                    asmjit::x86::Gp nxR = cc.new_gp_ptr("t2_snx");
                    cc.mov(ipR, asmjit::imm(ip));
                    cc.mov(nxR, asmjit::imm(nextIp));
                    asmjit::x86::Gp stop = cc.new_gp32("t2_sstop");
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitHandleSuspend),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, ipR);
                    call->set_arg(2, nxR);
                    call->set_ret(0, stop);
                    EmitReturnIfNonZero(stop);
                    ReloadVmState();
                    cc.bind(cont);
                }
                continue;
            case asBC_PSF:
                vStack.push_back({VStackKind::PSF, ReadBcSWordArg0(ip), 0, 0});
                continue;
            case asBC_VAR:
                vStack.push_back({VStackKind::VAR, ReadBcSWordArg0(ip), 0, 0});
                continue;
            case asBC_GETREF: {
                const int byteOff = static_cast<int>(ReadBcWordArg0(ip)) * static_cast<int>(kWordBytes);
                const int idx = FindVStackIndexAtByteOffset(byteOff);
                if (idx >= 0 && vStack[static_cast<std::size_t>(idx)].kind == VStackKind::VAR) {
                    vStack[static_cast<std::size_t>(idx)].kind = VStackKind::PSF;
                    continue;
                }
                FlushVStack();
                asmjit::x86::Gp offReg = cc.new_gp_ptr("t2_gref_off");
                asmjit::x86::Gp pReg = cc.new_gp_ptr("t2_gref_p");
                if constexpr (kPtrBytes == 8) {
                    cc.movsxd(offReg, SpSlot(byteOff, 4));
                } else {
                    cc.mov(offReg, SpSlot(byteOff, 4));
                }
                cc.imul(offReg, offReg, asmjit::imm(-static_cast<std::int32_t>(kWordBytes)));
                cc.lea(pReg, asmjit::x86::ptr(fpPtr, offReg));
                cc.mov(SpSlot(byteOff, static_cast<std::uint32_t>(kPtrBytes)), pReg);
                continue;
            }
            case asBC_GETOBJREF: {
                const int byteOff = static_cast<int>(ReadBcWordArg0(ip)) * static_cast<int>(kWordBytes);
                const int idx = FindVStackIndexAtByteOffset(byteOff);
                if (idx >= 0 && vStack[static_cast<std::size_t>(idx)].kind == VStackKind::VAR) {
                    vStack[static_cast<std::size_t>(idx)].kind = VStackKind::PshVPtr;
                    continue;
                }
                FlushVStack();
                asmjit::x86::Gp offReg = cc.new_gp_ptr("t2_gobjr_off");
                asmjit::x86::Gp valReg = cc.new_gp_ptr("t2_gobjr_v");
                if constexpr (kPtrBytes == 8) {
                    cc.movsxd(offReg, SpSlot(byteOff, 4));
                } else {
                    cc.mov(offReg, SpSlot(byteOff, 4));
                }
                cc.imul(offReg, offReg, asmjit::imm(-static_cast<std::int32_t>(kWordBytes)));
                cc.mov(valReg, asmjit::x86::ptr(fpPtr, offReg, 0, 0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(SpSlot(byteOff, static_cast<std::uint32_t>(kPtrBytes)), valReg);
                continue;
            }
            case asBC_GETOBJ: {
                const int byteOff = static_cast<int>(ReadBcWordArg0(ip)) * static_cast<int>(kWordBytes);
                FlushVStack();
                asmjit::x86::Gp offReg = cc.new_gp_ptr("t2_gobj_off");
                asmjit::x86::Gp addrReg = cc.new_gp_ptr("t2_gobj_a");
                asmjit::x86::Gp valReg = cc.new_gp_ptr("t2_gobj_v");
                if constexpr (kPtrBytes == 8) {
                    cc.movsxd(offReg, SpSlot(byteOff, 4));
                } else {
                    cc.mov(offReg, SpSlot(byteOff, 4));
                }
                cc.imul(offReg, offReg, asmjit::imm(-static_cast<std::int32_t>(kWordBytes)));
                cc.lea(addrReg, asmjit::x86::ptr(fpPtr, offReg));
                cc.mov(valReg, asmjit::x86::ptr(addrReg, 0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(SpSlot(byteOff, static_cast<std::uint32_t>(kPtrBytes)), valReg);
                cc.mov(asmjit::x86::ptr(addrReg, 0, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                continue;
            }
            case asBC_ChkNullV: {
                const short slot = ReadBcSWordArg0(ip);
                asmjit::Label ok = cc.new_label();
                if (const HoistedEvGuard* hg = FindHoistedGuard(i, slot)) {
                    cc.test(hg->rawReg, hg->rawReg);
                    cc.jnz(ok);
                }
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_chknullv_p");
                cc.mov(p, FpSlot(slot, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                FlushVmStateForThrow();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkNullV),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                continue;
            }
            case asBC_ChkNullS:
            case asBC_ChkRefS: {
                const int byteOff = static_cast<int>(ReadBcWordArg0(ip)) * static_cast<int>(kWordBytes);
                const int idx = FindVStackIndexAtByteOffset(byteOff);
                const bool isNullS = (inst.opcode == asBC_ChkNullS);
                if (idx >= 0) {
                    const VStackItem& it = vStack[static_cast<std::size_t>(idx)];
                    if (it.kind == VStackKind::PSF) {
                        continue;
                    }
                    if (it.kind == VStackKind::PshVPtr) {
                        asmjit::x86::Gp p = cc.new_gp_ptr("t2_chkvs_p");
                        asmjit::Label ok = cc.new_label();
                        cc.mov(p, FpSlot(it.slot, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.test(p, p);
                        cc.jnz(ok);
                        FlushVmStateForThrow();
                        {
                            asmjit::InvokeNode* call = nullptr;
                            cc.invoke(asmjit::Out(call), asmjit::imm(isNullS ? &JitChkNullS : &JitChkRef),
                                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                            call->set_arg(0, regsPtr);
                            call->set_arg(1, asmjit::imm(ip));
                        }
                        cc.jmp(exitLabel);
                        cc.bind(ok);
                        continue;
                    }
                }
                FlushVStack();
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_chkreffs_p");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, SpSlot(byteOff, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(isNullS ? &JitChkNullS : &JitChkRef),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                continue;
            }
            case asBC_ADDSi: {
                FlushVStack();
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_addsi_p");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg0(ip))));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
                continue;
            }
            case asBC_RDSPtr: {
                FlushVStack();
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_rdsptr_p");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                cc.mov(p, asmjit::x86::ptr(p, 0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
                continue;
            }
            case asBC_PshVPtr:
                vStack.push_back({VStackKind::PshVPtr, ReadBcSWordArg0(ip), 0, 0});
                continue;
            case asBC_PshV4:
                vStack.push_back({VStackKind::PshV4, ReadBcSWordArg0(ip), 0, 0});
                continue;
            case asBC_PshC4:
                vStack.push_back({VStackKind::PshC4, 0, ReadBcDWordArg(ip, 1), 0});
                continue;
            case asBC_PshNull:
                vStack.push_back({VStackKind::PshNull, 0, 0, 0});
                continue;
            case asBC_PshRPtr:
                vStack.push_back({VStackKind::PshRPtr, 0, 0, 0});
                continue;
            case asBC_PshGPtr:
                vStack.push_back({VStackKind::PshGPtr, 0, 0, ReadBcPtrArg(ip, 1)});
                continue;
            case asBC_PGA:
                vStack.push_back({VStackKind::PGA, 0, 0, ReadBcPtrArg(ip, 1)});
                continue;
            case asBC_PopPtr:
                if (!vStack.empty() && ItemSizeBytes(vStack.back()) == static_cast<int>(kPtrBytes)) {
                    vStack.pop_back();
                } else {
                    FlushVStack();
                    cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                }
                continue;
            case asBC_PshG4: {
                FlushVStack();
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_pg4_p");
                asmjit::x86::Gp v = cc.new_gp32("t2_pg4_v");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
                cc.mov(v, asmjit::x86::dword_ptr(p));
                cc.sub(spPtr, asmjit::imm(4));
                cc.mov(SpSlot(0, 4), v);
                continue;
            }
            case asBC_PopRPtr: {
                if (!vStack.empty() && ItemSizeBytes(vStack.back()) == static_cast<int>(kPtrBytes)) {
                    const VStackItem it = vStack.back();
                    vStack.pop_back();
                    if (it.kind == VStackKind::PSF) {
                        if (auto vit = vecRegs.find(it.slot); vit != vecRegs.end()) {
                            const std::int32_t baseOff =
                                -static_cast<std::int32_t>(it.slot) * static_cast<std::int32_t>(kWordBytes);
                            StoreVecToMem(fpPtr, vit->second, baseOff);
                        }
                        asmjit::x86::Gp p = cc.new_gp_ptr("t2_prp_psf");
                        cc.lea(p, FpSlot(it.slot, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                        continue;
                    }
                    if (it.kind == VStackKind::PshVPtr) {
                        asmjit::x86::Gp p = cc.new_gp_ptr("t2_prp_vp");
                        cc.mov(p, FpSlot(it.slot, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                        continue;
                    }
                    if (it.kind == VStackKind::PshRPtr) {
                        continue;
                    }
                    if (it.kind == VStackKind::PshNull) {
                        cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                        continue;
                    }
                    vStack.push_back(it);
                }
                FlushVStack();
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_poprptr");
                cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                continue;
            }
            case asBC_COPY: {
                const asWORD dwords = ReadBcWordArg0(ip);
                if (dwords == 3 && IsContiguousVec3(config.vec3) && vStack.size() >= 2) {
                    const VStackItem srcIt = vStack[vStack.size() - 2];
                    const VStackItem dstIt = vStack[vStack.size() - 1];
                    if (srcIt.kind == VStackKind::PSF && dstIt.kind == VStackKind::PSF) {
                        vStack.pop_back();
                        asmjit::x86::Vec sv = LoadVecItem(srcIt, "t2_cp_sv");
                        StoreVecItem(dstIt, sv);
                        continue;
                    }
                }
                FlushVStack();
                asmjit::x86::Gp d = cc.new_gp_ptr("t2_cp_d");
                asmjit::x86::Gp s = cc.new_gp_ptr("t2_cp_s");
                asmjit::Label ok = cc.new_label();
                asmjit::Label nullErr = cc.new_label();
                cc.mov(d, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(s, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(d, d);
                cc.jz(nullErr);
                cc.test(s, s);
                cc.jnz(ok);
                cc.bind(nullErr);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                if (dwords == 3) {
                    asmjit::x86::Vec lo = cc.new_xmm("t2_cp_lo");
                    asmjit::x86::Gp z = cc.new_gp32("t2_cp_z");
                    cc.movq(lo, asmjit::x86::qword_ptr(s, 0));
                    cc.mov(z, asmjit::x86::dword_ptr(s, 8));
                    cc.movq(asmjit::x86::qword_ptr(d, 0), lo);
                    cc.mov(asmjit::x86::dword_ptr(d, 8), z);
                } else {
                    for (asWORD w = 0; w < dwords; ++w) {
                        asmjit::x86::Gp tmp = cc.new_gp32("t2_cp_w");
                        cc.mov(tmp, asmjit::x86::dword_ptr(s, static_cast<std::int32_t>(w * 4)));
                        cc.mov(asmjit::x86::dword_ptr(d, static_cast<std::int32_t>(w * 4)), tmp);
                    }
                }
                ReloadAllRegsFromFrame();
                continue;
            }
            case asBC_LoadVObjR: {
                const short off = ReadBcSWordArg0(ip);
                const short byteOff = ReadBcSWordArg1(ip);
                if (auto vit = vecRegs.find(off); vit != vecRegs.end() && i + 1 < analysis.insts.size() &&
                                                  !analysis.insts[i + 1].isJumpTarget &&
                                                  !analysis.insts[i + 1].hasJitEntry) {
                    const auto& next = analysis.insts[i + 1];
                    const asDWORD* nip = bc + next.wordOffset;
                    if (next.opcode == asBC_RDR4) {
                        const short dst = ReadBcSWordArg0(nip);
                        asmjit::x86::Vec lane = cc.new_xmm("t2_vlane");
                        if (byteOff == static_cast<short>(config.vec3.xOffset)) {
                            cc.movss(lane, vit->second);
                        } else if (byteOff == static_cast<short>(config.vec3.yOffset)) {
                            cc.movaps(lane, vit->second);
                            cc.shufps(lane, lane, asmjit::imm(0x55));
                        } else {
                            cc.movhlps(lane, vit->second);
                        }
                        StoreFloatVal(dst, lane);
                        ++i;
                        continue;
                    }
                }
                FlushVStack();
                if (auto vit = vecRegs.find(off); vit != vecRegs.end()) {
                    const std::int32_t baseOff =
                        -static_cast<std::int32_t>(off) * static_cast<std::int32_t>(kWordBytes);
                    StoreVecToMem(fpPtr, vit->second, baseOff);
                }
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_lvobj");
                cc.lea(p, FpSlot(off, static_cast<std::uint32_t>(kPtrBytes)));
                cc.add(p, asmjit::imm(static_cast<std::int32_t>(byteOff)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                continue;
            }
            case asBC_CALLSYS: {
                const asDWORD funcId = ReadBcDWordArg(ip, 1);
                asCScriptFunction* callee =
                    (funcId < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[funcId] : nullptr;
                if (callee != nullptr) {
                    const VecOpKind vk = ClassifyVec3(callee);
                    if (vk != VecOpKind::None && TryEmitVecOpVStack(i, callee, vk)) {
                        ++stats.intrinsicHits;
                        continue;
                    }
                    const EvCallInfo ev = ClassifyEntVars(callee);
                    if (ev.kind != EvOpKind::None && TryEmitEntVarsVStack(i, callee, ev)) {
                        ++stats.intrinsicHits;
                        continue;
                    }
                    MathIntrinsicKind mk{};
                    if (ClassifyMath(callee, mk) && !vStack.empty()) {
                        const VStackItem xIt = vStack.back();
                        if (mk == MathIntrinsicKind::FabsF32 &&
                            (xIt.kind == VStackKind::PshV4 || xIt.kind == VStackKind::PshC4)) {
                            vStack.pop_back();
                            asmjit::x86::Gp bits = cc.new_gp32("t2_fabs");
                            if (xIt.kind == VStackKind::PshC4) {
                                cc.mov(bits, asmjit::imm(xIt.imm32 & 0x7FFFFFFFu));
                            } else {
                                LoadAny32(bits, xIt.slot);
                                cc.and_(bits, asmjit::imm(0x7FFFFFFFu));
                            }
                            cc.mov(RegPtr(kRegValueRegister, 4), bits);
                            ++stats.intrinsicHits;
                            continue;
                        }
                        if (mk == MathIntrinsicKind::SqrtClampZeroF32 &&
                            (xIt.kind == VStackKind::PshV4 || xIt.kind == VStackKind::PshC4)) {
                            vStack.pop_back();
                            asmjit::x86::Vec x = cc.new_xmm("t2_sx");
                            asmjit::x86::Vec z = cc.new_xmm("t2_sz");
                            LoadFloatItem(xIt, x);
                            cc.xorps(z, z);
                            cc.maxss(z, x);
                            cc.sqrtss(z, z);
                            cc.movss(RegPtr(kRegValueRegister, 4), z);
                            ++stats.intrinsicHits;
                            continue;
                        }
                        if ((mk == MathIntrinsicKind::FloorF32 || mk == MathIntrinsicKind::CeilF32) && useSse41 &&
                            (xIt.kind == VStackKind::PshV4 || xIt.kind == VStackKind::PshC4)) {
                            vStack.pop_back();
                            asmjit::x86::Vec x = cc.new_xmm("t2_rnd");
                            LoadFloatItem(xIt, x);
                            const std::uint8_t mode = (mk == MathIntrinsicKind::FloorF32) ? 0x09u : 0x0Au;
                            cc.roundss(x, x, asmjit::imm(mode));
                            cc.movss(RegPtr(kRegValueRegister, 4), x);
                            ++stats.intrinsicHits;
                            continue;
                        }
                    }
                    const ArrayOpInfo arr = ClassifyArrayOp(callee);
                    if (arr.matched && vStack.size() >= 2) {
                        const VStackItem idxIt = vStack[vStack.size() - 2];
                        const VStackItem arrIt = vStack[vStack.size() - 1];
                        if (arrIt.kind == VStackKind::PshVPtr &&
                            (idxIt.kind == VStackKind::PshV4 || idxIt.kind == VStackKind::PshC4)) {
                            vStack.resize(vStack.size() - 2);
                            asmjit::x86::Gp aPtr = cc.new_gp_ptr("t2_ap");
                            asmjit::x86::Gp idx = cc.new_gp32("t2_ai");
                            asmjit::x86::Gp buf = cc.new_gp_ptr("t2_ab");
                            asmjit::x86::Gp cnt = cc.new_gp32("t2_ac");
                            asmjit::Label ok = cc.new_label();
                            asmjit::Label nullLbl = cc.new_label();
                            asmjit::Label oobLbl = cc.new_label();
                            cc.mov(aPtr, FpSlot(arrIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                            if (idxIt.kind == VStackKind::PshC4) {
                                cc.mov(idx, asmjit::imm(idxIt.imm32));
                            } else {
                                LoadIntVal(idx, idxIt.slot);
                            }
                            cc.test(aPtr, aPtr);
                            cc.jz(nullLbl);
                            cc.mov(buf,
                                   asmjit::x86::ptr(aPtr, static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                                    static_cast<std::uint32_t>(kPtrBytes)));
                            cc.test(buf, buf);
                            cc.jz(oobLbl);
                            cc.mov(cnt, asmjit::x86::dword_ptr(
                                            buf, static_cast<std::int32_t>(config.arrayAccess.countOffset)));
                            cc.cmp(idx, cnt);
                            cc.jb(ok);
                            cc.bind(oobLbl);
                            FlushVmState();
                            {
                                asmjit::InvokeNode* oCall = nullptr;
                                cc.invoke(asmjit::Out(oCall), asmjit::imm(&JitArrayOutOfBounds),
                                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                                oCall->set_arg(0, regsPtr);
                                oCall->set_arg(1, asmjit::imm(ip));
                            }
                            cc.jmp(exitLabel);
                            cc.bind(nullLbl);
                            FlushVmState();
                            {
                                asmjit::InvokeNode* nCall = nullptr;
                                cc.invoke(asmjit::Out(nCall), asmjit::imm(&JitChkRef),
                                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                                nCall->set_arg(0, regsPtr);
                                nCall->set_arg(1, asmjit::imm(ip));
                            }
                            cc.jmp(exitLabel);
                            cc.bind(ok);
                            asmjit::x86::Gp idxZ = cc.new_gp_ptr("t2_aiz");
                            if constexpr (kPtrBytes == 8) {
                                cc.mov(idxZ.r32(), idx);
                            } else {
                                cc.mov(idxZ, idx);
                            }
                            if (arr.stride > 1) {
                                cc.imul(idxZ, idxZ, asmjit::imm(arr.stride));
                            }
                            cc.add(buf, asmjit::imm(static_cast<std::int32_t>(config.arrayAccess.dataOffset)));
                            cc.add(buf, idxZ);
                            cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), buf);
                            ++stats.intrinsicHits;
                            continue;
                        }
                    }
                }
                asmjit::Label done = cc.new_label();
                EmitSysSlow(ip, funcId, done);
                cc.bind(done);
                continue;
            }
            case asBC_Thiscall1:
                FlushVmState();
                {
                    asmjit::x86::Gp stop = cc.new_gp32("t2_tc1_stop");
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallThiscall1),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                    call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
                    call->set_ret(0, stop);
                    EmitReturnIfNonZero(stop);
                    ReloadVmState();
                }
                continue;
            case asBC_RET: {
                FlushVStack();
                asmjit::Label slowRet = cc.new_label();
                asmjit::x86::Gp ctx = cc.new_gp_ptr("t2_ret_ctx");
                cc.mov(ctx, RegPtr(kRegCtx, static_cast<std::uint32_t>(kPtrBytes)));
                cc.cmp(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxCallStackLen)), asmjit::imm(0));
                cc.jne(slowRet);
                cc.mov(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStatus)),
                       asmjit::imm(asEXECUTION_FINISHED));
                cc.jmp(exitLabel);
                cc.bind(slowRet);
                SyncAllRegsToFrame();
                cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
                cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
                asmjit::InvokeNode* call = nullptr;
                cc.invoke(asmjit::Out(call), asmjit::imm(&JitRet),
                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
                call->set_arg(0, regsPtr);
                call->set_arg(1, asmjit::imm(ip));
                call->set_arg(2, asmjit::imm(static_cast<asDWORD>(ReadBcWordArg0(ip))));
                cc.jmp(exitLabel);
                lastWasExit = true;
                unreachable = true;
                continue;
            }
            default:
                break;
            }

            // Flush virtual stack before control flow or general instructions.
            FlushVStack();

            switch (inst.opcode) {
            case asBC_ADDi: {
                asmjit::x86::Gp v = cc.new_gp32("t2_addi");
                LoadIntVal(v, ReadBcSWordArg1(ip));
                const short rhs = ReadBcSWordArg2(ip);
                if (auto rit = intRegs.find(rhs); rit != intRegs.end()) {
                    cc.add(v, rit->second);
                } else {
                    cc.add(v, FpSlot(rhs, 4));
                }
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_SUBi: {
                asmjit::x86::Gp v = cc.new_gp32("t2_subi");
                LoadIntVal(v, ReadBcSWordArg1(ip));
                const short rhs = ReadBcSWordArg2(ip);
                if (auto rit = intRegs.find(rhs); rit != intRegs.end()) {
                    cc.sub(v, rit->second);
                } else {
                    cc.sub(v, FpSlot(rhs, 4));
                }
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_MULi: {
                asmjit::x86::Gp v = cc.new_gp32("t2_muli");
                LoadIntVal(v, ReadBcSWordArg1(ip));
                const short rhs = ReadBcSWordArg2(ip);
                if (auto rit = intRegs.find(rhs); rit != intRegs.end()) {
                    cc.imul(v, rit->second);
                } else {
                    cc.imul(v, FpSlot(rhs, 4));
                }
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_ADDIi: {
                asmjit::x86::Gp v = cc.new_gp32("t2_addii");
                LoadIntVal(v, ReadBcSWordArg1(ip));
                cc.add(v, asmjit::imm(ReadBcIntArg(ip, 2)));
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_SUBIi: {
                asmjit::x86::Gp v = cc.new_gp32("t2_subii");
                LoadIntVal(v, ReadBcSWordArg1(ip));
                cc.sub(v, asmjit::imm(ReadBcIntArg(ip, 2)));
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_MULIi: {
                asmjit::x86::Gp v = cc.new_gp32("t2_mulii");
                LoadIntVal(v, ReadBcSWordArg1(ip));
                cc.imul(v, v, asmjit::imm(ReadBcIntArg(ip, 2)));
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_IncVi: {
                const short s = ReadBcSWordArg0(ip);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.inc(it->second);
                } else {
                    cc.inc(FpSlot(s, 4));
                }
                break;
            }
            case asBC_DecVi: {
                const short s = ReadBcSWordArg0(ip);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.dec(it->second);
                } else {
                    cc.dec(FpSlot(s, 4));
                }
                break;
            }
            case asBC_SetV1: {
                const short s = ReadBcSWordArg0(ip);
                const asDWORD imm = ReadBcDWordArg(ip, 1) & 0xFFu;
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.mov(it->second, asmjit::imm(imm));
                } else {
                    cc.mov(FpSlot(s, 4), asmjit::imm(imm));
                }
                break;
            }
            case asBC_SetV2: {
                const short s = ReadBcSWordArg0(ip);
                const asDWORD imm = ReadBcDWordArg(ip, 1) & 0xFFFFu;
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.mov(it->second, asmjit::imm(imm));
                } else {
                    cc.mov(FpSlot(s, 4), asmjit::imm(imm));
                }
                break;
            }
            case asBC_SetV4: {
                const short s = ReadBcSWordArg0(ip);
                const asDWORD imm = ReadBcDWordArg(ip, 1);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.mov(it->second, asmjit::imm(imm));
                } else if (auto fit = floatRegs.find(s); fit != floatRegs.end()) {
                    asmjit::x86::Gp tmp = cc.new_gp32("t2_sf");
                    cc.mov(tmp, asmjit::imm(imm));
                    cc.movd(fit->second, tmp);
                } else {
                    cc.mov(FpSlot(s, 4), asmjit::imm(imm));
                }
                break;
            }
            case asBC_ADDf:
            case asBC_SUBf:
            case asBC_MULf:
            case asBC_DIVf: {
                asmjit::x86::Vec a = cc.new_xmm("t2_fa");
                asmjit::x86::Vec b = cc.new_xmm("t2_fb");
                LoadFloatVal(a, ReadBcSWordArg1(ip));
                LoadFloatVal(b, ReadBcSWordArg2(ip));
                if (useAvx) {
                    if (inst.opcode == asBC_ADDf)
                        cc.vaddss(a, a, b);
                    else if (inst.opcode == asBC_SUBf)
                        cc.vsubss(a, a, b);
                    else if (inst.opcode == asBC_MULf)
                        cc.vmulss(a, a, b);
                    else
                        cc.vdivss(a, a, b);
                } else {
                    if (inst.opcode == asBC_ADDf)
                        cc.addss(a, b);
                    else if (inst.opcode == asBC_SUBf)
                        cc.subss(a, b);
                    else if (inst.opcode == asBC_MULf)
                        cc.mulss(a, b);
                    else
                        cc.divss(a, b);
                }
                StoreFloatVal(ReadBcSWordArg0(ip), a);
                break;
            }
            case asBC_CpyRtoV4: {
                const short s = ReadBcSWordArg0(ip);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.mov(it->second, RegPtr(kRegValueRegister, 4));
                } else if (auto fit = floatRegs.find(s); fit != floatRegs.end()) {
                    cc.movss(fit->second, RegPtr(kRegValueRegister, 4));
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("t2_rv4");
                    cc.mov(v, RegPtr(kRegValueRegister, 4));
                    cc.mov(FpSlot(s, 4), v);
                }
                break;
            }
            case asBC_CpyVtoR4: {
                const short s = ReadBcSWordArg0(ip);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.mov(RegPtr(kRegValueRegister, 4), it->second);
                } else if (auto fit = floatRegs.find(s); fit != floatRegs.end()) {
                    cc.movss(RegPtr(kRegValueRegister, 4), fit->second);
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("t2_vr4");
                    cc.mov(v, FpSlot(s, 4));
                    cc.mov(RegPtr(kRegValueRegister, 4), v);
                }
                break;
            }
            case asBC_CpyVtoV4: {
                const short dst = ReadBcSWordArg0(ip);
                const short src = ReadBcSWordArg1(ip);
                asmjit::x86::Gp v = cc.new_gp32("t2_vv4");
                if (auto it = intRegs.find(src); it != intRegs.end()) {
                    cc.mov(v, it->second);
                } else if (auto fit = floatRegs.find(src); fit != floatRegs.end()) {
                    cc.movd(v, fit->second);
                } else {
                    cc.mov(v, FpSlot(src, 4));
                }
                if (auto it = intRegs.find(dst); it != intRegs.end()) {
                    cc.mov(it->second, v);
                } else if (auto fit = floatRegs.find(dst); fit != floatRegs.end()) {
                    cc.movd(fit->second, v);
                } else {
                    cc.mov(FpSlot(dst, 4), v);
                }
                break;
            }
            case asBC_RDR4: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_rdr_p");
                const short dst = ReadBcSWordArg0(ip);
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                if (auto fit = floatRegs.find(dst); fit != floatRegs.end()) {
                    cc.movss(fit->second, asmjit::x86::dword_ptr(p));
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("t2_rdr_v");
                    cc.mov(v, asmjit::x86::dword_ptr(p));
                    StoreIntVal(dst, v);
                }
                break;
            }
            case asBC_CMPi:
            case asBC_CMPIi:
            case asBC_CMPu:
            case asBC_CMPIu: {
                if (i + 1 < analysis.insts.size()) {
                    const auto& next = analysis.insts[i + 1];
                    if (next.opcode == asBC_JZ || next.opcode == asBC_JNZ || next.opcode == asBC_JS ||
                        next.opcode == asBC_JNS || next.opcode == asBC_JP || next.opcode == asBC_JNP) {
                        if (TryEmitFusedCmpJmp(i, inst, next)) {
                            ++i;
                            break;
                        }
                    }
                }
                const bool isSigned = (inst.opcode == asBC_CMPi || inst.opcode == asBC_CMPIi);
                const bool isImm = (inst.opcode == asBC_CMPIi || inst.opcode == asBC_CMPIu);
                asmjit::x86::Gp a = cc.new_gp32("t2_ca");
                asmjit::x86::Gp res = cc.new_gp32("t2_cres");
                asmjit::x86::Gp tmp = cc.new_gp32("t2_ctmp");
                cc.xor_(res, res);
                LoadIntVal(a, ReadBcSWordArg0(ip));
                if (isImm) {
                    cc.cmp(a, asmjit::imm(ReadBcIntArg(ip, 1)));
                } else {
                    const short rhs = ReadBcSWordArg1(ip);
                    if (auto rit = intRegs.find(rhs); rit != intRegs.end()) {
                        cc.cmp(a, rit->second);
                    } else {
                        cc.cmp(a, FpSlot(rhs, 4));
                    }
                }
                cc.mov(tmp, asmjit::imm(-1));
                if (isSigned) {
                    cc.cmovl(res, tmp);
                    cc.mov(tmp, asmjit::imm(1));
                    cc.cmovg(res, tmp);
                } else {
                    cc.cmovb(res, tmp);
                    cc.mov(tmp, asmjit::imm(1));
                    cc.cmova(res, tmp);
                }
                cc.mov(RegPtr(kRegValueRegister, 4), res);
                break;
            }
            case asBC_JMP: {
                const int rel = ReadBcIntArg(ip, 1);
                const std::int64_t targetWord = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
                asmjit::Label target =
                    targetWord >= 0 ? LabelForWordOffset(static_cast<std::size_t>(targetWord)) : exitLabel;
                if (inst.isBackedge) {
                    EmitBackedgePoll(ip);
                }
                if (targetWord >= 0) {
                    const auto tgtIt = analysis.wordOffsetToInst.find(static_cast<std::size_t>(targetWord));
                    if (tgtIt != analysis.wordOffsetToInst.end()) {
                        if (const HoistedLoopInfo* hl = FindHoistedLoopContaining(tgtIt->second);
                            hl != nullptr && IsOutsideLoop(*hl, i)) {
                            EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*hl));
                        }
                    }
                }
                cc.jmp(target);
                lastWasExit = true;
                break;
            }
            case asBC_JZ:
            case asBC_JNZ:
            case asBC_JS:
            case asBC_JNS:
            case asBC_JP:
            case asBC_JNP: {
                const int rel = ReadBcIntArg(ip, 1);
                const std::int64_t targetWord = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
                asmjit::Label target =
                    targetWord >= 0 ? LabelForWordOffset(static_cast<std::size_t>(targetWord)) : exitLabel;
                const HoistedLoopInfo* outsideEntryHl = nullptr;
                if (targetWord >= 0) {
                    const auto tgtIt = analysis.wordOffsetToInst.find(static_cast<std::size_t>(targetWord));
                    if (tgtIt != analysis.wordOffsetToInst.end()) {
                        if (const HoistedLoopInfo* hl = FindHoistedLoopContaining(tgtIt->second);
                            hl != nullptr && IsOutsideLoop(*hl, i)) {
                            outsideEntryHl = hl;
                        }
                    }
                }
                asmjit::x86::Gp v = cc.new_gp32("t2_vr");
                cc.mov(v, RegPtr(kRegValueRegister, 4));
                cc.test(v, v);
                if (outsideEntryHl != nullptr ||
                    (inst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll)) {
                    asmjit::Label fall = cc.new_label();
                    switch (inst.opcode) {
                    case asBC_JZ:
                        cc.jnz(fall);
                        break;
                    case asBC_JNZ:
                        cc.jz(fall);
                        break;
                    case asBC_JS:
                        cc.jns(fall);
                        break;
                    case asBC_JNS:
                        cc.js(fall);
                        break;
                    case asBC_JP:
                        cc.jle(fall);
                        break;
                    case asBC_JNP:
                        cc.jg(fall);
                        break;
                    default:
                        break;
                    }
                    if (inst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll) {
                        EmitBackedgePoll(ip);
                    }
                    if (outsideEntryHl != nullptr) {
                        EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*outsideEntryHl));
                    }
                    cc.jmp(target);
                    cc.bind(fall);
                } else {
                    switch (inst.opcode) {
                    case asBC_JZ:
                        cc.jz(target);
                        break;
                    case asBC_JNZ:
                        cc.jnz(target);
                        break;
                    case asBC_JS:
                        cc.js(target);
                        break;
                    case asBC_JNS:
                        cc.jns(target);
                        break;
                    case asBC_JP:
                        cc.jg(target);
                        break;
                    case asBC_JNP:
                        cc.jle(target);
                        break;
                    default:
                        break;
                    }
                }
                break;
            }
            case asBC_TZ:
            case asBC_TNZ:
            case asBC_TS:
            case asBC_TNS:
            case asBC_TP:
            case asBC_TNP: {
                asmjit::x86::Gp v = cc.new_gp32("t2_tv");
                asmjit::x86::Gp res = cc.new_gp32("t2_tr");
                cc.mov(v, RegPtr(kRegValueRegister, 4));
                cc.xor_(res, res);
                cc.test(v, v);
                switch (inst.opcode) {
                case asBC_TZ:
                    cc.sete(res.r8());
                    break;
                case asBC_TNZ:
                    cc.setne(res.r8());
                    break;
                case asBC_TS:
                    cc.sets(res.r8());
                    break;
                case asBC_TNS:
                    cc.setns(res.r8());
                    break;
                case asBC_TP:
                    cc.setg(res.r8());
                    break;
                case asBC_TNP:
                    cc.setle(res.r8());
                    break;
                default:
                    break;
                }
                cc.mov(RegPtr(kRegValueRegister, 4), res);
                cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                break;
            }
            case asBC_CpyGtoV4: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_gp");
                asmjit::x86::Gp v = cc.new_gp32("t2_gv");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
                cc.mov(v, asmjit::x86::dword_ptr(p));
                StoreAny32(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_CpyVtoG4: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_gp2");
                asmjit::x86::Gp v = cc.new_gp32("t2_gv2");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
                LoadAny32(v, ReadBcSWordArg0(ip));
                cc.mov(asmjit::x86::dword_ptr(p), v);
                break;
            }
            case asBC_DIVi:
            case asBC_MODi: {
                asmjit::x86::Gp divisor = cc.new_gp32("t2_div_rhs");
                asmjit::x86::Gp dividend = cc.new_gp32("t2_div_lhs");
                asmjit::x86::Gp rem = cc.new_gp32("t2_div_rem");
                asmjit::Label ok = cc.new_label();
                asmjit::Label normal = cc.new_label();
                asmjit::Label done = cc.new_label();
                LoadIntVal(divisor, ReadBcSWordArg2(ip));
                cc.test(divisor, divisor);
                cc.jnz(ok);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivZero),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                LoadIntVal(dividend, ReadBcSWordArg1(ip));
                cc.cmp(divisor, asmjit::imm(-1));
                cc.jne(normal);
                cc.cmp(dividend, asmjit::imm(INT_MIN));
                cc.jne(normal);
                if (inst.opcode == asBC_DIVi) {
                    asmjit::x86::Gp mn = cc.new_gp32("t2_div_mn");
                    cc.mov(mn, asmjit::imm(INT_MIN));
                    StoreIntVal(ReadBcSWordArg0(ip), mn);
                } else {
                    asmjit::x86::Gp zr = cc.new_gp32("t2_div_zr");
                    cc.xor_(zr, zr);
                    StoreIntVal(ReadBcSWordArg0(ip), zr);
                }
                cc.jmp(done);
                cc.bind(normal);
                cc.cdq(rem, dividend);
                cc.idiv(rem, dividend, divisor);
                StoreIntVal(ReadBcSWordArg0(ip), inst.opcode == asBC_DIVi ? dividend : rem);
                cc.bind(done);
                break;
            }
            case asBC_DIVu:
            case asBC_MODu: {
                asmjit::x86::Gp divisor = cc.new_gp32("t2_udiv_rhs");
                asmjit::x86::Gp dividend = cc.new_gp32("t2_udiv_lhs");
                asmjit::x86::Gp rem = cc.new_gp32("t2_udiv_rem");
                asmjit::Label ok = cc.new_label();
                LoadIntVal(divisor, ReadBcSWordArg2(ip));
                cc.test(divisor, divisor);
                cc.jnz(ok);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivZero),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                LoadIntVal(dividend, ReadBcSWordArg1(ip));
                cc.xor_(rem, rem);
                cc.div(rem, dividend, divisor);
                StoreIntVal(ReadBcSWordArg0(ip), inst.opcode == asBC_DIVu ? dividend : rem);
                break;
            }
            case asBC_BAND:
            case asBC_BOR:
            case asBC_BXOR: {
                asmjit::x86::Gp v = cc.new_gp32("t2_bw");
                LoadIntVal(v, ReadBcSWordArg1(ip));
                const short rhs = ReadBcSWordArg2(ip);
                if (auto rit = intRegs.find(rhs); rit != intRegs.end()) {
                    if (inst.opcode == asBC_BAND)
                        cc.and_(v, rit->second);
                    else if (inst.opcode == asBC_BOR)
                        cc.or_(v, rit->second);
                    else
                        cc.xor_(v, rit->second);
                } else {
                    if (inst.opcode == asBC_BAND)
                        cc.and_(v, FpSlot(rhs, 4));
                    else if (inst.opcode == asBC_BOR)
                        cc.or_(v, FpSlot(rhs, 4));
                    else
                        cc.xor_(v, FpSlot(rhs, 4));
                }
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_BSLL:
            case asBC_BSRL:
            case asBC_BSRA: {
                asmjit::x86::Gp v = cc.new_gp32("t2_shv");
                asmjit::x86::Gp c = cc.new_gp32("t2_shc");
                LoadIntVal(v, ReadBcSWordArg1(ip));
                LoadIntVal(c, ReadBcSWordArg2(ip));
                if (inst.opcode == asBC_BSLL)
                    cc.shl(v, c);
                else if (inst.opcode == asBC_BSRL)
                    cc.shr(v, c);
                else
                    cc.sar(v, c);
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_NEGi: {
                const short s = ReadBcSWordArg0(ip);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.neg(it->second);
                } else {
                    cc.neg(FpSlot(s, 4));
                }
                break;
            }
            case asBC_BNOT: {
                const short s = ReadBcSWordArg0(ip);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.not_(it->second);
                } else {
                    cc.not_(FpSlot(s, 4));
                }
                break;
            }
            case asBC_NEGf: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Gp v = cc.new_gp32("t2_negf");
                LoadAny32(v, s);
                cc.xor_(v, asmjit::imm(0x80000000u));
                StoreAny32(s, v);
                break;
            }
            case asBC_ADDIf:
            case asBC_SUBIf:
            case asBC_MULIf: {
                asmjit::x86::Vec a = cc.new_xmm("t2_fia");
                asmjit::x86::Vec b = cc.new_xmm("t2_fib");
                asmjit::x86::Gp bits = cc.new_gp32("t2_fibs");
                LoadFloatVal(a, ReadBcSWordArg1(ip));
                cc.mov(bits, asmjit::imm(ReadBcDWordArg(ip, 2)));
                cc.movd(b, bits);
                if (useAvx) {
                    if (inst.opcode == asBC_ADDIf)
                        cc.vaddss(a, a, b);
                    else if (inst.opcode == asBC_SUBIf)
                        cc.vsubss(a, a, b);
                    else
                        cc.vmulss(a, a, b);
                } else {
                    if (inst.opcode == asBC_ADDIf)
                        cc.addss(a, b);
                    else if (inst.opcode == asBC_SUBIf)
                        cc.subss(a, b);
                    else
                        cc.mulss(a, b);
                }
                StoreFloatVal(ReadBcSWordArg0(ip), a);
                break;
            }
            case asBC_CMPf:
            case asBC_CMPIf: {
                const short s0 = ReadBcSWordArg0(ip);
                asmjit::x86::Vec a = cc.new_xmm("t2_cf_a");
                asmjit::x86::Vec b = cc.new_xmm("t2_cf_b");
                asmjit::x86::Gp res = cc.new_gp32("t2_cf_r");
                asmjit::x86::Gp tmp = cc.new_gp32("t2_cf_t");
                asmjit::Label done = cc.new_label();
                LoadFloatVal(a, s0);
                if (inst.opcode == asBC_CMPIf) {
                    asmjit::x86::Gp immBits = cc.new_gp32("t2_cf_ib");
                    cc.mov(immBits, asmjit::imm(ReadBcDWordArg(ip, 1)));
                    cc.movd(b, immBits);
                } else {
                    LoadFloatVal(b, ReadBcSWordArg1(ip));
                }
                cc.mov(res, asmjit::imm(1));
                cc.ucomiss(a, b);
                cc.jp(done);
                cc.ja(done);
                cc.mov(tmp, asmjit::imm(0));
                cc.cmove(res, tmp);
                cc.mov(tmp, asmjit::imm(-1));
                cc.cmovb(res, tmp);
                cc.bind(done);
                cc.mov(RegPtr(kRegValueRegister, 4), res);
                break;
            }
            case asBC_iTOf: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Gp i = cc.new_gp32("t2_itof_i");
                asmjit::x86::Vec v = cc.new_xmm("t2_itof_v");
                LoadAny32(i, s);
                cc.cvtsi2ss(v, i);
                StoreFloatVal(s, v);
                break;
            }
            case asBC_fTOi: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Vec f = cc.new_xmm("t2_ftoi_f");
                asmjit::x86::Gp v = cc.new_gp32("t2_ftoi_v");
                LoadFloatVal(f, s);
                cc.cvttss2si(v, f);
                StoreIntVal(s, v);
                break;
            }
            case asBC_sbTOi: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Gp v = cc.new_gp32("t2_sbtoi");
                LoadAny32(v, s);
                cc.movsx(v, v.r8());
                StoreAny32(s, v);
                break;
            }
            case asBC_swTOi: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Gp v = cc.new_gp32("t2_swtoi");
                LoadAny32(v, s);
                cc.movsx(v, v.r16());
                StoreAny32(s, v);
                break;
            }
            case asBC_ubTOi:
            case asBC_iTOb: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Gp v = cc.new_gp32("t2_ubtoi");
                LoadAny32(v, s);
                cc.movzx(v, v.r8());
                StoreAny32(s, v);
                break;
            }
            case asBC_uwTOi:
            case asBC_iTOw: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Gp v = cc.new_gp32("t2_uwtoi");
                LoadAny32(v, s);
                cc.movzx(v, v.r16());
                StoreAny32(s, v);
                break;
            }
            case asBC_LDG: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_ldg");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_INCi: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_inc_p");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.inc(asmjit::x86::dword_ptr(p));
                break;
            }
            case asBC_DECi: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_dec_p");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.dec(asmjit::x86::dword_ptr(p));
                break;
            }
            case asBC_LoadThisR: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_lthisr");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, FpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg0(ip))));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_LoadRObjR: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_lrobjr");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg1(ip))));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_WRTV4: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_wrtv4_p");
                asmjit::x86::Gp v = cc.new_gp32("t2_wrtv4_v");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                LoadAny32(v, ReadBcSWordArg0(ip));
                cc.mov(asmjit::x86::dword_ptr(p), v);
                break;
            }
            case asBC_ClrVPtr:
                cc.mov(FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                break;
            case asBC_FREE: {
                const short varOff = ReadBcSWordArg0(ip);
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_free_p");
                asmjit::Label skipFree = cc.new_label();
                cc.mov(p, FpSlot(varOff, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jz(skipFree);
                FlushVmState();
                {
                    asmjit::x86::Gp ipReg = cc.new_gp_ptr("t2_free_ip");
                    cc.mov(ipReg, asmjit::imm(ip));
                    cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), ipReg);
                }
                cc.jmp(exitLabel);
                cc.bind(skipFree);
                break;
            }
            case asBC_CmpPtr: {
                asmjit::x86::Gp a = cc.new_gp_ptr("t2_cmpp_a");
                asmjit::x86::Gp res = cc.new_gp32("t2_cmpp_res");
                asmjit::x86::Gp tmp = cc.new_gp32("t2_cmpp_tmp");
                cc.xor_(res, res);
                cc.mov(a, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.cmp(a, FpSlot(ReadBcSWordArg1(ip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(tmp, asmjit::imm(-1));
                cc.cmovb(res, tmp);
                cc.mov(tmp, asmjit::imm(1));
                cc.cmova(res, tmp);
                cc.mov(RegPtr(kRegValueRegister, 4), res);
                break;
            }
            case asBC_CHKREF: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_chkref_p");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(ok);
                break;
            }
            case asBC_ClrHi:
                cc.mov(RegPtr(kRegValueRegister + 1, 1), asmjit::imm(0));
                cc.mov(RegPtr(kRegValueRegister + 2, 2), asmjit::imm(0));
                break;
            default:
                // Any other opcode cleanly falls back to Tier 1 Baseline (full coverage).
                return false;
            }
            if (lastWasExit) {
                unreachable = true;
            }
        }

        cc.bind(exitLabel);
        cc.end_func();
        return true;
    }
};

} // namespace tier2_detail

bool EmitTier2Function(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                       const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                       JitCompilerStats& stats) {
    if (func == nullptr || bc == nullptr) {
        return false;
    }
    tier2_detail::Tier2Context ctx{cc,   static_cast<asCScriptEngine*>(func->GetEngine()), bc, analysis, config, caps,
                                   stats};
    ctx.useAvx = config.allowAvx2 && caps.hasAvx2;
    ctx.useSse41 = caps.hasSse41;
    if (config.entVars.IsValid()) {
        for (std::size_t i = 0; i < config.entVars.fields.size(); ++i) {
            ctx.evFieldMap[config.entVars.fields[i].methodName] = i;
        }
    }
    for (std::size_t i = 0; i < config.mathIntrinsics.size(); ++i) {
        const auto& entry = config.mathIntrinsics[i];
        if (!entry.name.empty() && entry.funcPtr != 0) {
            ctx.mathMap[entry.name] = i;
        }
    }
    return ctx.Emit();
}

} // namespace hl::scripting::jit
