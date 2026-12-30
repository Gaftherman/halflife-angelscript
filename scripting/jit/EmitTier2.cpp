#include "scripting/jit/EmitTier2.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <math.h>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"
#include "scripting/jit/EmitCalls.h"
#include "scripting/jit/JitExecObserver.h"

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
    case asBC_ObjInfo:
    case asBC_VarDecl:
    case asBC_LINE:
    case asBC_SUSPEND:
    case asBC_RET:
    case asBC_JMP:
    case asBC_JZ:
    case asBC_JNZ:
    case asBC_JS:
    case asBC_JNS:
    case asBC_JP:
    case asBC_JNP:
    case asBC_JLowZ:
    case asBC_JLowNZ:
    case asBC_JMPP:
    case asBC_TZ:
    case asBC_TNZ:
    case asBC_TS:
    case asBC_TNS:
    case asBC_TP:
    case asBC_TNP:
    case asBC_NOT:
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
    case asBC_MODf:
    case asBC_NEGf:
    case asBC_ADDd:
    case asBC_SUBd:
    case asBC_MULd:
    case asBC_DIVd:
    case asBC_MODd:
    case asBC_NEGd:
    case asBC_CMPi:
    case asBC_CMPIi:
    case asBC_CMPu:
    case asBC_CMPIu:
    case asBC_CMPf:
    case asBC_CMPIf:
    case asBC_CMPd:
    case asBC_CMPi64:
    case asBC_CMPu64:
    case asBC_iTOf:
    case asBC_fTOi:
    case asBC_uTOf:
    case asBC_fTOu:
    case asBC_iTOd:
    case asBC_dTOi:
    case asBC_uTOd:
    case asBC_dTOu:
    case asBC_fTOd:
    case asBC_dTOf:
    case asBC_sbTOi:
    case asBC_swTOi:
    case asBC_ubTOi:
    case asBC_uwTOi:
    case asBC_iTOb:
    case asBC_iTOw:
    case asBC_i64TOi:
    case asBC_uTOi64:
    case asBC_iTOi64:
    case asBC_fTOi64:
    case asBC_dTOi64:
    case asBC_fTOu64:
    case asBC_dTOu64:
    case asBC_i64TOf:
    case asBC_u64TOf:
    case asBC_i64TOd:
    case asBC_u64TOd:
    case asBC_NEGi64:
    case asBC_INCi64:
    case asBC_DECi64:
    case asBC_BNOT64:
    case asBC_ADDi64:
    case asBC_SUBi64:
    case asBC_MULi64:
    case asBC_DIVi64:
    case asBC_MODi64:
    case asBC_DIVu64:
    case asBC_MODu64:
    case asBC_BAND64:
    case asBC_BOR64:
    case asBC_BXOR64:
    case asBC_BSLL64:
    case asBC_BSRL64:
    case asBC_BSRA64:
    case asBC_POWi:
    case asBC_POWu:
    case asBC_POWf:
    case asBC_POWd:
    case asBC_POWdi:
    case asBC_POWi64:
    case asBC_POWu64:
    case asBC_ClrHi:
    case asBC_PopPtr:
    case asBC_PopRPtr:
    case asBC_SwapPtr:
    case asBC_PshRPtr:
    case asBC_PshNull:
    case asBC_PshC4:
    case asBC_PshC8:
    case asBC_PshV4:
    case asBC_PshV8:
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
    case asBC_LDV:
    case asBC_LdGRdR4:
    case asBC_OBJTYPE:
    case asBC_TYPEID:
    case asBC_FuncPtr:
    case asBC_INCi:
    case asBC_DECi:
    case asBC_INCi16:
    case asBC_DECi16:
    case asBC_INCi8:
    case asBC_DECi8:
    case asBC_INCf:
    case asBC_DECf:
    case asBC_INCd:
    case asBC_DECd:
    case asBC_SetV1:
    case asBC_SetV2:
    case asBC_SetV4:
    case asBC_SetV8:
    case asBC_SetG4:
    case asBC_ClrVPtr:
    case asBC_CpyVtoV4:
    case asBC_CpyVtoV8:
    case asBC_CpyVtoR4:
    case asBC_CpyVtoR8:
    case asBC_CpyRtoV4:
    case asBC_CpyRtoV8:
    case asBC_CpyGtoV4:
    case asBC_CpyVtoG4:
    case asBC_COPY:
    case asBC_LoadVObjR:
    case asBC_LoadRObjR:
    case asBC_LoadThisR:
    case asBC_LOADOBJ:
    case asBC_STOREOBJ:
    case asBC_RDR1:
    case asBC_RDR2:
    case asBC_RDR4:
    case asBC_RDR8:
    case asBC_WRTV1:
    case asBC_WRTV2:
    case asBC_WRTV4:
    case asBC_WRTV8:
    case asBC_CHKREF:
    case asBC_ChkNullV:
    case asBC_ChkNullS:
    case asBC_CmpPtr:
    case asBC_ALLOC:
    case asBC_AllocMem:
    case asBC_SetListSize:
    case asBC_PshListElmnt:
    case asBC_SetListType:
    case asBC_FREE:
    case asBC_Cast:
    case asBC_REFCPY:
    case asBC_RefCpyV:
    case asBC_CALL:
    case asBC_CALLINTF:
    case asBC_CALLBND:
    case asBC_CallPtr:
    case asBC_CALLSYS:
    case asBC_Thiscall1:
        return true;
    default:
        return false;
    }
}

bool IsInlineSafeOpcode(asEBCInstr op) noexcept {
    switch (op) {
    case asBC_JitEntry:
    case asBC_LABEL:
    case asBC_Block:
    case asBC_ObjInfo:
    case asBC_VarDecl:
    case asBC_LINE:
    case asBC_SUSPEND:
    case asBC_RET:
    case asBC_JMP:
    case asBC_JZ:
    case asBC_JNZ:
    case asBC_JS:
    case asBC_JNS:
    case asBC_JP:
    case asBC_JNP:
    case asBC_JLowZ:
    case asBC_JLowNZ:
    case asBC_TZ:
    case asBC_TNZ:
    case asBC_TS:
    case asBC_TNS:
    case asBC_TP:
    case asBC_TNP:
    case asBC_NOT:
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
    case asBC_ChkRefS:
    case asBC_ADDSi:
    case asBC_RDSPtr:
    case asBC_LDG:
    case asBC_LDV:
    case asBC_LdGRdR4:
    case asBC_INCi:
    case asBC_DECi:
    case asBC_SetV1:
    case asBC_SetV2:
    case asBC_SetV4:
    case asBC_SetG4:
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
    case asBC_RDR1:
    case asBC_RDR2:
    case asBC_RDR4:
    case asBC_WRTV1:
    case asBC_WRTV2:
    case asBC_WRTV4:
    case asBC_CHKREF:
    case asBC_ChkNullV:
    case asBC_ChkNullS:
    case asBC_CmpPtr:
        return true;
    default:
        return false;
    }
}

bool IsValueRegDeadAfter(const FunctionAnalysis& ca, const asCScriptFunction* callee, std::size_t startIdx) noexcept {
    for (std::size_t j = startIdx; j < ca.insts.size(); ++j) {
        switch (ca.insts[j].opcode) {
        case asBC_LoadThisR:
        case asBC_LoadRObjR:
        case asBC_LoadVObjR:
        case asBC_LDV:
        case asBC_LDG:
        case asBC_LdGRdR4:
        case asBC_CpyVtoR4:
        case asBC_CpyVtoR8:
        case asBC_CMPi:
        case asBC_CMPu:
        case asBC_CMPf:
        case asBC_CMPd:
        case asBC_CMPIi:
        case asBC_CMPIu:
        case asBC_CMPIf:
        case asBC_CmpPtr:
        case asBC_CMPi64:
        case asBC_CMPu64:
            return true;
        case asBC_RET:
            return callee != nullptr && callee->returnType.GetTokenType() == ttVoid &&
                   !callee->returnType.IsReference();
        case asBC_JitEntry:
        case asBC_SUSPEND:
        case asBC_LABEL:
        case asBC_Block:
        case asBC_ObjInfo:
        case asBC_VarDecl:
        case asBC_LINE:
        case asBC_SetV1:
        case asBC_SetV2:
        case asBC_SetV4:
        case asBC_SetV8:
        case asBC_CpyVtoV4:
        case asBC_CpyVtoV8:
        case asBC_ClrVPtr:
        case asBC_ADDi:
        case asBC_SUBi:
        case asBC_MULi:
        case asBC_DIVi:
        case asBC_MODi:
        case asBC_DIVu:
        case asBC_MODu:
        case asBC_ADDf:
        case asBC_SUBf:
        case asBC_MULf:
        case asBC_DIVf:
        case asBC_MODf:
        case asBC_ADDd:
        case asBC_SUBd:
        case asBC_MULd:
        case asBC_DIVd:
        case asBC_MODd:
        case asBC_ADDIi:
        case asBC_SUBIi:
        case asBC_MULIi:
        case asBC_ADDIf:
        case asBC_SUBIf:
        case asBC_MULIf:
        case asBC_NEGi:
        case asBC_NEGf:
        case asBC_NEGd:
        case asBC_IncVi:
        case asBC_DecVi:
        case asBC_iTOf:
        case asBC_fTOi:
        case asBC_uTOf:
        case asBC_fTOu:
        case asBC_dTOi:
        case asBC_dTOu:
        case asBC_dTOf:
        case asBC_iTOd:
        case asBC_uTOd:
        case asBC_fTOd:
        case asBC_iTOb:
        case asBC_iTOw:
        case asBC_sbTOi:
        case asBC_swTOi:
        case asBC_ubTOi:
        case asBC_uwTOi:
        case asBC_BAND:
        case asBC_BOR:
        case asBC_BXOR:
        case asBC_BSLL:
        case asBC_BSRL:
        case asBC_BSRA:
        case asBC_NOT:
        case asBC_PshC4:
        case asBC_PshC8:
        case asBC_PshV4:
        case asBC_PshV8:
        case asBC_PshVPtr:
        case asBC_PshNull:
        case asBC_PshG4:
        case asBC_PshGPtr:
        case asBC_PSF:
        case asBC_PGA:
        case asBC_PopPtr:
        case asBC_ChkNullV:
        case asBC_ChkRefS:
        case asBC_CpyVtoG4:
        case asBC_CpyGtoV4:
        case asBC_SetG4:
            continue;
        default:
            return false;
        }
    }
    return false;
}

struct SignedDivMagic {
    std::int32_t multiplier = 0;
    int shift = 0;
};

SignedDivMagic ComputeSignedDivMagic(std::int32_t d) noexcept {
    constexpr std::uint32_t kTwo31 = 0x80000000u;
    const std::uint32_t ad = (d < 0) ? (0u - static_cast<std::uint32_t>(d)) : static_cast<std::uint32_t>(d);
    const std::uint32_t t = kTwo31 + (static_cast<std::uint32_t>(d) >> 31);
    const std::uint32_t anc = t - 1u - (t % ad);
    int p = 31;
    std::uint32_t q1 = kTwo31 / anc;
    std::uint32_t r1 = kTwo31 - q1 * anc;
    std::uint32_t q2 = kTwo31 / ad;
    std::uint32_t r2 = kTwo31 - q2 * ad;
    std::uint32_t delta = 0;
    do {
        ++p;
        q1 = 2u * q1;
        r1 = 2u * r1;
        if (r1 >= anc) {
            ++q1;
            r1 -= anc;
        }
        q2 = 2u * q2;
        r2 = 2u * r2;
        if (r2 >= ad) {
            ++q2;
            r2 -= ad;
        }
        delta = ad - r2;
    } while (p < 64 && (q1 < delta || (q1 == delta && r1 == 0u)));
    const std::uint32_t mag = q2 + 1u;
    const std::int32_t signedMag = (d < 0) ? static_cast<std::int32_t>(0u - mag) : static_cast<std::int32_t>(mag);
    return SignedDivMagic{signedMag, p - 32};
}

struct UnsignedDivMagic {
    std::uint32_t multiplier = 0;
    bool add = false;
    int shift = 0;
};

UnsignedDivMagic ComputeUnsignedDivMagic(std::uint32_t d) noexcept {
    constexpr std::uint32_t kTwo31 = 0x80000000u;
    int p = 31;
    bool add = false;
    const std::uint32_t nc = 0xFFFFFFFFu - ((0u - d) % d);
    std::uint32_t q1 = kTwo31 / nc;
    std::uint32_t r1 = kTwo31 - q1 * nc;
    std::uint32_t q2 = (kTwo31 - 1u) / d;
    std::uint32_t r2 = (kTwo31 - 1u) - q2 * d;
    std::uint32_t delta = 0;
    do {
        ++p;
        if (r1 >= nc - r1) {
            q1 = 2u * q1 + 1u;
            r1 = 2u * r1 - nc;
        } else {
            q1 = 2u * q1;
            r1 = 2u * r1;
        }
        if (r2 + 1u >= d - r2) {
            if (q2 >= 0x7FFFFFFFu) {
                add = true;
            }
            q2 = 2u * q2 + 1u;
            r2 = 2u * r2 + 1u - d;
        } else {
            if (q2 >= kTwo31) {
                add = true;
            }
            q2 = 2u * q2;
            r2 = 2u * r2 + 1u;
        }
        delta = d - 1u - r2;
    } while (p < 64 && (q1 < delta || (q1 == delta && r1 == 0u)));
    return UnsignedDivMagic{q2 + 1u, add, p - 32};
}

bool IsDirectJitScriptEligible(asCScriptFunction* fn) noexcept {
    if (fn == nullptr || fn->funcType != asFUNC_SCRIPT || fn->scriptData == nullptr) {
        return false;
    }
    if (fn->scriptData->objVariableInfo.GetLength() != 0 || fn->scriptData->tryCatchInfo.GetLength() != 0) {
        return false;
    }
    for (asUINT n = 0; n < fn->scriptData->variables.GetLength(); ++n) {
        asSScriptVariable* var = fn->scriptData->variables[n];
        if (var != nullptr && var->stackOffset > 0 && var->onHeap && (var->type.IsObject() || var->type.IsFuncdef())) {
            return false;
        }
    }
    return true;
}

struct ArrayOpInfo {
    bool matched = false;
    int stride = 0;
};

struct Tier2Context {
    asmjit::x86::Compiler& cc;
    asCScriptEngine* engine = nullptr;
    asIScriptFunction* func = nullptr;
    const asDWORD* bc = nullptr;
    const FunctionAnalysis& analysis;
    const JitConfig& config;
    const CpuCapabilities& caps;
    JitCompilerStats& stats;
    const Tier2CompileHooks* hooks = nullptr;

    bool useAvx = false;
    bool useSse41 = false;
    bool useFma = false;

    std::unordered_map<std::string, std::size_t> evFieldMap;
    std::unordered_map<std::string, std::size_t> mathMap;

    std::unordered_map<short, asmjit::x86::Gp> intRegs;
    std::unordered_map<short, asmjit::x86::Vec> floatRegs;
    std::unordered_map<short, asmjit::x86::Vec> vecRegs;
    std::unordered_set<short> vecWords;
    std::unordered_set<short> taintedSlots;
    std::unordered_map<short, std::uint32_t> bbConstInt32;

    struct CachedBbEv {
        asmjit::x86::Gp rawReg;
        bool validatedForWrite = false;
    };
    std::unordered_map<short, CachedBbEv> bbEvGuards;

    void InvalidateEvGuardForSlot(short slot, int words = 1) {
        if (bbEvGuards.empty()) {
            return;
        }
        const int writeLo = static_cast<int>(slot) - (words - 1);
        const int writeHi = static_cast<int>(slot);
        for (auto it = bbEvGuards.begin(); it != bbEvGuards.end();) {
            const int ptrLo = static_cast<int>(it->first) - (kPtrWords - 1);
            const int ptrHi = static_cast<int>(it->first);
            if (!(writeHi < ptrLo || writeLo > ptrHi)) {
                it = bbEvGuards.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::vector<short> planVecSlots;
    std::vector<short> planIntSlots;
    std::vector<short> planFloatSlots;

    enum class HoistedArrayKind : std::uint8_t { LocalSlot = 0, GlobalObj, GlobalHandle };

    struct HoistedArrayKey {
        HoistedArrayKind kind = HoistedArrayKind::LocalSlot;
        short slot = 0;
        asPWORD globalPtr = 0;

        bool operator==(const HoistedArrayKey& other) const noexcept {
            return kind == other.kind && slot == other.slot && globalPtr == other.globalPtr;
        }
    };

    struct HoistedLoopPlan {
        std::size_t headerIndex = 0;
        std::size_t backedgeIndex = 0;
        std::vector<short> wrapperSlots;
        std::vector<HoistedArrayKey> arrayKeys;
    };

    std::vector<HoistedLoopPlan> hoistedLoopPlans;

    struct HoistedEvGuard {
        short wrapperSlot = 0;
        asmjit::x86::Gp rawReg;
        asmjit::x86::Gp statusReg;
    };

    struct HoistedArrayState {
        HoistedArrayKey key;
        asmjit::x86::Gp arrayReg;
        asmjit::x86::Gp dataReg;
        asmjit::x86::Gp countReg;
    };

    struct HoistedLoopInfo {
        std::size_t headerIndex = 0;
        std::size_t backedgeIndex = 0;
        std::unordered_map<short, HoistedEvGuard> guards;
        std::vector<HoistedArrayState> arrayStates;
    };

    std::vector<HoistedLoopInfo> hoistedLoops;
    struct ColdStub {
        asmjit::Label label;
        std::function<void()> emit;
    };
    struct JumpTable {
        asmjit::Label base;
        std::vector<asmjit::Label> targets;
    };
    std::vector<ColdStub> coldStubs;
    std::vector<JumpTable> jumpTables;
    asmjit::x86::Mem sharedInlFrame[2]{};
    std::uint32_t sharedInlFrameBytes[2] = {0, 0};

    asmjit::Label AddColdStub(std::function<void()> fn) {
        asmjit::Label lbl = cc.new_label();
        coldStubs.push_back(ColdStub{lbl, std::move(fn)});
        return lbl;
    }

    void EmitColdStubs() {
        for (const auto& stub : coldStubs) {
            cc.bind(stub.label);
            stub.emit();
        }
        coldStubs.clear();
        for (const auto& jt : jumpTables) {
            cc.align(asmjit::AlignMode::kData, 4);
            cc.bind(jt.base);
            for (const asmjit::Label& lbl : jt.targets) {
                cc.embed_label_delta(lbl, jt.base, 4);
            }
        }
        jumpTables.clear();
    }

    asmjit::x86::Gp regsPtr;
    asmjit::x86::Gp jitArg;
    asmjit::x86::Gp fpPtr;
    asmjit::x86::Gp spPtr;
    asmjit::x86::Gp thisReg;
    bool hasThisReg = false;
    asmjit::x86::Gp pollCounter;
    bool hasPollCounter = false;

    enum class VRegKind : std::uint8_t { None = 0, Int32, Float32, Ptr };
    VRegKind vregKind = VRegKind::None;
    asmjit::x86::Gp vregGp;
    asmjit::x86::Vec vregVec;

    struct PendingFmaMul {
        bool active = false;
        short tempSlot = 0;
        short vecSlot = 0;
        asmjit::x86::Vec vecVal;
        asmjit::x86::Vec scalarVal;
    };
    PendingFmaMul pendingFma;

    std::vector<asmjit::Label> instLabels;
    asmjit::Label exitLabel;

    std::vector<VStackItem> vStack;
    bool lastWasExit = false;

    bool IsPureNoEntityDestroy(asCScriptFunction* callee) const {
        if (callee == nullptr || callee->funcType != asFUNC_SYSTEM || callee->sysFuncIntf == nullptr ||
            callee->sysFuncIntf->func == nullptr) {
            return false;
        }
        if (callee->objectType != nullptr && (callee->objectType->flags & asOBJ_POD) != 0 && callee->name == "$beh0" &&
            (callee->objectType->nameSpace == nullptr || callee->objectType->nameSpace->name.GetLength() == 0) &&
            callee->objectType->beh.constructors.Exists(callee->id)) {
            const char* tn = callee->objectType->GetName();
            if (tn != nullptr) {
                for (const PodCtorEntry& ctor : config.podCtors) {
                    if (ctor.typeName == tn) {
                        return true;
                    }
                }
            }
        }
        if (config.pureNoEntityDestroyFuncs.empty()) {
            return false;
        }
        asPWORD fp = 0;
        std::memcpy(&fp, &callee->sysFuncIntf->func, sizeof(fp));
        for (const asPWORD p : config.pureNoEntityDestroyFuncs) {
            if (p == fp) {
                return true;
            }
        }
        return false;
    }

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

    struct ArrayHandleIdiom {
        bool matched = false;
        std::size_t endIdx = 0;
        std::size_t thiscallIdx = 0;
        std::size_t callIntfIdx = 0;
        std::size_t cpyRtoV4Idx = 0;
        bool hasCpyRtoV4 = false;
        short tempArrSlot = 0;
        short tempElemSlot = 0;
        short cpyDstSlot = 0;
        asDWORD opIndexFuncId = 0;
        asDWORD callIntfFuncId = 0;
        asCScriptFunction* intfFunc = nullptr;
    };

    bool MatchArrayHandleIdiom(std::size_t startIdx, std::size_t maxEndIdx, ArrayHandleIdiom& out) const {
        out = ArrayHandleIdiom{};
        if (!config.enableRefcountElision || !config.enablePolyInline || !config.arrayAccessFastPath ||
            !config.arrayAccess.IsValid() || engine == nullptr) {
            return false;
        }
        if (startIdx >= analysis.insts.size() || startIdx > maxEndIdx) {
            return false;
        }
        const auto& i0 = analysis.insts[startIdx];
        if (i0.opcode != asBC_RefCpyV) {
            return false;
        }
        const short tempA = ReadBcSWordArg0(bc + i0.wordOffset);
        const asPWORD arrTypePtr = ReadBcPtrArg(bc + i0.wordOffset, 1);
        std::size_t p = startIdx + 1;
        auto skipNoOps = [&]() {
            while (p <= maxEndIdx && p < analysis.insts.size()) {
                const auto& ins = analysis.insts[p];
                if (ins.isJumpTarget) {
                    return false;
                }
                if (ins.opcode == asBC_JitEntry || ins.opcode == asBC_SUSPEND || ins.opcode == asBC_LABEL ||
                    ins.opcode == asBC_LINE) {
                    ++p;
                    continue;
                }
                break;
            }
            return p <= maxEndIdx && p < analysis.insts.size() && !analysis.insts[p].isJumpTarget;
        };
        if (!skipNoOps()) {
            return false;
        }
        const std::size_t thiscallIdx = p;
        const auto& iTc = analysis.insts[p];
        if (iTc.opcode != asBC_Thiscall1) {
            return false;
        }
        const asDWORD opIdxFid = ReadBcDWordArg(bc + iTc.wordOffset, 1);
        asCScriptFunction* opIdxFn =
            (opIdxFid < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[opIdxFid] : nullptr;
        const ArrayOpInfo arrInfo = ClassifyArrayOp(opIdxFn);
        if (!arrInfo.matched || arrInfo.stride != static_cast<int>(kPtrBytes)) {
            return false;
        }
        ++p;
        if (!skipNoOps() || analysis.insts[p].opcode != asBC_PshRPtr) {
            return false;
        }
        ++p;
        if (!skipNoOps() || analysis.insts[p].opcode != asBC_RDSPtr) {
            return false;
        }
        ++p;
        if (!skipNoOps() || analysis.insts[p].opcode != asBC_RefCpyV) {
            return false;
        }
        const short tempB = ReadBcSWordArg0(bc + analysis.insts[p].wordOffset);
        const asPWORD elemTypePtr = ReadBcPtrArg(bc + analysis.insts[p].wordOffset, 1);
        if (tempA == tempB) {
            return false;
        }
        ++p;
        if (!skipNoOps() || analysis.insts[p].opcode != asBC_CALLINTF) {
            return false;
        }
        const std::size_t callIntfIdx = p;
        const asDWORD callFid = ReadBcDWordArg(bc + analysis.insts[p].wordOffset, 1);
        asCScriptFunction* intfFn =
            (callFid < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[callFid] : nullptr;
        if (intfFn == nullptr || intfFn->objectType == nullptr || intfFn->vfTableIdx < 0) {
            return false;
        }
        if (intfFn->funcType != asFUNC_VIRTUAL && intfFn->funcType != asFUNC_SCRIPT &&
            intfFn->funcType != asFUNC_INTERFACE) {
            return false;
        }
        ++p;
        if (!skipNoOps()) {
            return false;
        }
        bool hasCpy = false;
        std::size_t cpyIdx = 0;
        short cpyDst = 0;
        if (analysis.insts[p].opcode == asBC_CpyRtoV4) {
            hasCpy = true;
            cpyIdx = p;
            cpyDst = ReadBcSWordArg0(bc + analysis.insts[p].wordOffset);
            if (cpyDst == tempA || cpyDst == tempB) {
                return false;
            }
            ++p;
            if (!skipNoOps()) {
                return false;
            }
        }
        if (analysis.insts[p].opcode != asBC_FREE) {
            return false;
        }
        const short freeSlot1 = ReadBcSWordArg0(bc + analysis.insts[p].wordOffset);
        const asPWORD freeType1 = ReadBcPtrArg(bc + analysis.insts[p].wordOffset, 1);
        ++p;
        if (!skipNoOps()) {
            return false;
        }
        if (analysis.insts[p].opcode != asBC_FREE) {
            return false;
        }
        const short freeSlot2 = ReadBcSWordArg0(bc + analysis.insts[p].wordOffset);
        const asPWORD freeType2 = ReadBcPtrArg(bc + analysis.insts[p].wordOffset, 1);
        const bool orderBA =
            (freeSlot1 == tempB && freeType1 == elemTypePtr && freeSlot2 == tempA && freeType2 == arrTypePtr);
        const bool orderAB =
            (freeSlot1 == tempA && freeType1 == arrTypePtr && freeSlot2 == tempB && freeType2 == elemTypePtr);
        if (!orderBA && !orderAB) {
            return false;
        }
        out.matched = true;
        out.endIdx = p;
        out.thiscallIdx = thiscallIdx;
        out.callIntfIdx = callIntfIdx;
        out.cpyRtoV4Idx = cpyIdx;
        out.hasCpyRtoV4 = hasCpy;
        out.tempArrSlot = tempA;
        out.tempElemSlot = tempB;
        out.cpyDstSlot = cpyDst;
        out.opIndexFuncId = opIdxFid;
        out.callIntfFuncId = callFid;
        out.intfFunc = intfFn;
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
            cc.pshufd(hi, src, asmjit::imm(0xAA));
            cc.movss(asmjit::x86::dword_ptr(base, baseOff + 8), hi);
        } else {
            asmjit::x86::Vec vy = cc.new_xmm("t2_sv_y");
            asmjit::x86::Vec vz = cc.new_xmm("t2_sv_z");
            cc.pshufd(vy, src, asmjit::imm(0x55));
            cc.pshufd(vz, src, asmjit::imm(0xAA));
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
        bbConstInt32.clear();
        bbEvGuards.clear();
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

    void ClearVReg() noexcept {
        vregKind = VRegKind::None;
    }

    void MaterializeVReg() {
        switch (vregKind) {
        case VRegKind::None:
            return;
        case VRegKind::Int32:
            cc.mov(RegPtr(kRegValueRegister, 4), vregGp);
            cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
            break;
        case VRegKind::Float32:
            cc.movss(RegPtr(kRegValueRegister, 4), vregVec);
            cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
            break;
        case VRegKind::Ptr:
            cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), vregGp);
            if constexpr (kPtrBytes == 4) {
                cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
            }
            break;
        }
        vregKind = VRegKind::None;
    }

    void SetVRegInt32(const asmjit::x86::Gp& r) {
        vregGp = r;
        vregKind = VRegKind::Int32;
    }

    void SetVRegFloat32(const asmjit::x86::Vec& r) {
        vregVec = r;
        vregKind = VRegKind::Float32;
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
            if (it.kind == VStackKind::PshRPtr) {
                MaterializeVReg();
            }
            EmitMaterializeItem(it, curOff);
            curOff += ItemSizeBytes(it);
        }
        vStack.clear();
    }

    void FlushVmState() {
        MaterializeVReg();
        FlushVStack();
        SyncAllRegsToFrame();
        cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
        cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
    }

    void FlushVmStateForThrow() {
        MaterializeVReg();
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
        ClearVReg();
        cc.mov(spPtr, RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)));
        cc.mov(fpPtr, RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)));
        if (hasThisReg) {
            cc.mov(thisReg, FpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        }
        ReloadAllRegsFromFrame();
    }

    void LoadIntVal(const asmjit::x86::Gp& dst, short slot) {
        if (auto it = intRegs.find(slot); it != intRegs.end()) {
            cc.mov(dst, it->second);
        } else {
            cc.mov(dst, FpSlot(slot, 4));
        }
    }

    void StoreAny32FromXmm(short slot, const asmjit::x86::Vec& src) {
        bbConstInt32.erase(slot);
        InvalidateEvGuardForSlot(slot, 1);
        if (auto it = floatRegs.find(slot); it != floatRegs.end()) {
            cc.movaps(it->second, src);
        } else if (auto iit = intRegs.find(slot); iit != intRegs.end()) {
            cc.movd(iit->second, src);
        } else {
            cc.movss(FpSlot(slot, 4), src);
        }
    }

    void StoreIntVal(short slot, const asmjit::x86::Gp& src) {
        bbConstInt32.erase(slot);
        InvalidateEvGuardForSlot(slot, 1);
        if (auto it = intRegs.find(slot); it != intRegs.end()) {
            cc.mov(it->second, src);
        } else {
            cc.mov(FpSlot(slot, 4), src);
        }
    }

    void LoadFloatVal(const asmjit::x86::Vec& dst, short slot) {
        if (auto it = floatRegs.find(slot); it != floatRegs.end()) {
            cc.movaps(dst, it->second);
        } else {
            cc.movss(dst, FpSlot(slot, 4));
        }
    }

    void StoreFloatVal(short slot, const asmjit::x86::Vec& src) {
        bbConstInt32.erase(slot);
        InvalidateEvGuardForSlot(slot, 1);
        if (auto it = floatRegs.find(slot); it != floatRegs.end()) {
            cc.movaps(it->second, src);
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
        bbConstInt32.erase(slot);
        InvalidateEvGuardForSlot(slot, 1);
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

    void EmitReloadHoistedArrays(HoistedLoopInfo& hl) {
        for (auto& as : hl.arrayStates) {
            asmjit::Label skipLoad = cc.new_label();
            if (as.key.kind == HoistedArrayKind::LocalSlot) {
                cc.mov(as.arrayReg, FpSlot(as.key.slot, static_cast<std::uint32_t>(kPtrBytes)));
            } else if (as.key.kind == HoistedArrayKind::GlobalObj) {
                cc.mov(as.arrayReg, asmjit::imm(as.key.globalPtr));
            } else {
                asmjit::x86::Gp gp = cc.new_gp_ptr("hla_gp");
                cc.mov(gp, asmjit::imm(as.key.globalPtr));
                cc.mov(as.arrayReg, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
            }
            cc.xor_(as.dataReg, as.dataReg);
            cc.xor_(as.countReg, as.countReg);
            cc.test(as.arrayReg, as.arrayReg);
            cc.jz(skipLoad);
            asmjit::x86::Gp buf = cc.new_gp_ptr("hla_buf");
            cc.mov(buf, asmjit::x86::ptr(as.arrayReg, static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                         static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(buf, buf);
            cc.jz(skipLoad);
            cc.mov(as.countReg, asmjit::x86::dword_ptr(buf, static_cast<std::int32_t>(config.arrayAccess.countOffset)));
            cc.lea(as.dataReg, asmjit::x86::ptr(buf, static_cast<std::int32_t>(config.arrayAccess.dataOffset)));
            cc.bind(skipLoad);
        }
    }

    const HoistedArrayState* FindHoistedArray(std::size_t instIndex, const HoistedArrayKey& key) const noexcept {
        const HoistedLoopInfo* hl = FindHoistedLoopContaining(instIndex);
        if (hl == nullptr) {
            return nullptr;
        }
        for (const auto& as : hl->arrayStates) {
            if (as.key == key) {
                return &as;
            }
        }
        return nullptr;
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
        EmitReloadHoistedArrays(hl);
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

        // Identify candidate SRA Vector locals at [off, off-1, off-2].
        std::unordered_set<short> candidateVecs;
        std::unordered_set<short> taintedWords;
        std::unordered_set<short> vecBlockedWords;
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
                    taintedWords.insert(static_cast<short>(off - 1));
                    taintedWords.insert(static_cast<short>(off - 2));
                    if (byteOff >= 12) {
                        taintedWords.insert(static_cast<short>(off - (byteOff / 4)));
                    }
                }
            } else if (inst.opcode == asBC_LDV) {
                taintedWords.insert(ReadBcSWordArg0(ip));
            } else if (inst.opcode == asBC_PshVPtr || inst.opcode == asBC_ClrVPtr || inst.opcode == asBC_CpyVtoV4 ||
                       inst.opcode == asBC_CpyVtoR4 || inst.opcode == asBC_CpyRtoV4 || inst.opcode == asBC_CpyGtoV4 ||
                       inst.opcode == asBC_CpyVtoG4 || inst.opcode == asBC_SetV1 || inst.opcode == asBC_SetV2 ||
                       inst.opcode == asBC_SetV4 || inst.opcode == asBC_IncVi || inst.opcode == asBC_DecVi ||
                       inst.opcode == asBC_NEGi || inst.opcode == asBC_NEGf || inst.opcode == asBC_BNOT ||
                       inst.opcode == asBC_RDR4 || inst.opcode == asBC_WRTV4 || inst.opcode == asBC_ChkNullV ||
                       inst.opcode == asBC_LoadRObjR || inst.opcode == asBC_FREE || inst.opcode == asBC_AllocMem ||
                       inst.opcode == asBC_SetListSize || inst.opcode == asBC_PshListElmnt ||
                       inst.opcode == asBC_SetListType) {
                const short off = ReadBcSWordArg0(ip);
                if (inst.opcode == asBC_PshVPtr || inst.opcode == asBC_ClrVPtr || inst.opcode == asBC_ChkNullV ||
                    inst.opcode == asBC_LoadRObjR || inst.opcode == asBC_FREE || inst.opcode == asBC_AllocMem ||
                    inst.opcode == asBC_SetListSize || inst.opcode == asBC_PshListElmnt ||
                    inst.opcode == asBC_SetListType) {
                    taintedWords.insert(off);
                    if constexpr (kPtrBytes == 8) {
                        taintedWords.insert(static_cast<short>(off - 1));
                    }
                } else {
                    vecBlockedWords.insert(off);
                    if (inst.opcode == asBC_CpyVtoV4) {
                        vecBlockedWords.insert(ReadBcSWordArg1(ip));
                    }
                }
            } else if (inst.opcode == asBC_RDR1 || inst.opcode == asBC_RDR2 || inst.opcode == asBC_WRTV1 ||
                       inst.opcode == asBC_WRTV2 || inst.opcode == asBC_MODf || inst.opcode == asBC_CMPi ||
                       inst.opcode == asBC_CMPu || inst.opcode == asBC_CMPf || inst.opcode == asBC_CmpPtr ||
                       inst.opcode == asBC_sbTOi || inst.opcode == asBC_swTOi || inst.opcode == asBC_ubTOi ||
                       inst.opcode == asBC_uwTOi || inst.opcode == asBC_iTOb || inst.opcode == asBC_iTOw ||
                       inst.opcode == asBC_PshV4) {
                const short w0 = ReadBcSWordArg0(ip);
                vecBlockedWords.insert(w0);
                if (inst.opcode == asBC_CMPi || inst.opcode == asBC_CMPu || inst.opcode == asBC_CMPf ||
                    inst.opcode == asBC_CmpPtr) {
                    vecBlockedWords.insert(ReadBcSWordArg1(ip));
                } else if (inst.opcode == asBC_MODf) {
                    vecBlockedWords.insert(ReadBcSWordArg1(ip));
                    vecBlockedWords.insert(ReadBcSWordArg2(ip));
                }
                if (inst.opcode == asBC_RDR1 || inst.opcode == asBC_RDR2 || inst.opcode == asBC_WRTV1 ||
                    inst.opcode == asBC_WRTV2 || inst.opcode == asBC_CmpPtr) {
                    taintedWords.insert(w0);
                    if (inst.opcode == asBC_CmpPtr) {
                        const short w1 = ReadBcSWordArg1(ip);
                        taintedWords.insert(w1);
                        if constexpr (kPtrBytes == 8) {
                            taintedWords.insert(static_cast<short>(w0 - 1));
                            taintedWords.insert(static_cast<short>(w1 - 1));
                        }
                    }
                }
            } else if (inst.opcode == asBC_SetV8 || inst.opcode == asBC_PshV8 || inst.opcode == asBC_CpyVtoV8 ||
                       inst.opcode == asBC_CpyVtoR8 || inst.opcode == asBC_CpyRtoV8 || inst.opcode == asBC_RDR8 ||
                       inst.opcode == asBC_WRTV8 || inst.opcode == asBC_ADDd || inst.opcode == asBC_SUBd ||
                       inst.opcode == asBC_MULd || inst.opcode == asBC_DIVd || inst.opcode == asBC_MODd ||
                       inst.opcode == asBC_NEGd || inst.opcode == asBC_CMPd || inst.opcode == asBC_CMPi64 ||
                       inst.opcode == asBC_CMPu64 || inst.opcode == asBC_NEGi64 || inst.opcode == asBC_INCi64 ||
                       inst.opcode == asBC_DECi64 || inst.opcode == asBC_BNOT64 || inst.opcode == asBC_ADDi64 ||
                       inst.opcode == asBC_SUBi64 || inst.opcode == asBC_MULi64 || inst.opcode == asBC_DIVi64 ||
                       inst.opcode == asBC_MODi64 || inst.opcode == asBC_DIVu64 || inst.opcode == asBC_MODu64 ||
                       inst.opcode == asBC_BAND64 || inst.opcode == asBC_BOR64 || inst.opcode == asBC_BXOR64 ||
                       inst.opcode == asBC_BSLL64 || inst.opcode == asBC_BSRL64 || inst.opcode == asBC_BSRA64 ||
                       inst.opcode == asBC_iTOd || inst.opcode == asBC_dTOi || inst.opcode == asBC_uTOd ||
                       inst.opcode == asBC_dTOu || inst.opcode == asBC_fTOd || inst.opcode == asBC_dTOf ||
                       inst.opcode == asBC_i64TOi || inst.opcode == asBC_uTOi64 || inst.opcode == asBC_iTOi64 ||
                       inst.opcode == asBC_fTOi64 || inst.opcode == asBC_dTOi64 || inst.opcode == asBC_fTOu64 ||
                       inst.opcode == asBC_dTOu64 || inst.opcode == asBC_i64TOf || inst.opcode == asBC_u64TOf ||
                       inst.opcode == asBC_i64TOd || inst.opcode == asBC_u64TOd || inst.opcode == asBC_LOADOBJ ||
                       inst.opcode == asBC_STOREOBJ || inst.opcode == asBC_LdGRdR4 || inst.opcode == asBC_RefCpyV ||
                       inst.opcode == asBC_POWd || inst.opcode == asBC_POWdi || inst.opcode == asBC_POWi64 ||
                       inst.opcode == asBC_POWu64) {
                const short w0 = ReadBcSWordArg0(ip);
                taintedWords.insert(w0);
                taintedWords.insert(static_cast<short>(w0 - 1));
                if (inst.opcode == asBC_CpyVtoV8 || inst.opcode == asBC_CMPd || inst.opcode == asBC_CMPi64 ||
                    inst.opcode == asBC_CMPu64 || inst.opcode == asBC_iTOd || inst.opcode == asBC_dTOi ||
                    inst.opcode == asBC_uTOd || inst.opcode == asBC_dTOu || inst.opcode == asBC_fTOd ||
                    inst.opcode == asBC_dTOf || inst.opcode == asBC_i64TOi || inst.opcode == asBC_uTOi64 ||
                    inst.opcode == asBC_iTOi64 || inst.opcode == asBC_fTOi64 || inst.opcode == asBC_dTOi64 ||
                    inst.opcode == asBC_fTOu64 || inst.opcode == asBC_dTOu64 || inst.opcode == asBC_i64TOf ||
                    inst.opcode == asBC_u64TOf || inst.opcode == asBC_i64TOd || inst.opcode == asBC_u64TOd) {
                    const short w1 = ReadBcSWordArg1(ip);
                    taintedWords.insert(w1);
                    taintedWords.insert(static_cast<short>(w1 - 1));
                }
                if (inst.opcode == asBC_ADDd || inst.opcode == asBC_SUBd || inst.opcode == asBC_MULd ||
                    inst.opcode == asBC_DIVd || inst.opcode == asBC_MODd || inst.opcode == asBC_ADDi64 ||
                    inst.opcode == asBC_SUBi64 || inst.opcode == asBC_MULi64 || inst.opcode == asBC_DIVi64 ||
                    inst.opcode == asBC_MODi64 || inst.opcode == asBC_DIVu64 || inst.opcode == asBC_MODu64 ||
                    inst.opcode == asBC_BAND64 || inst.opcode == asBC_BOR64 || inst.opcode == asBC_BXOR64 ||
                    inst.opcode == asBC_BSLL64 || inst.opcode == asBC_BSRL64 || inst.opcode == asBC_BSRA64 ||
                    inst.opcode == asBC_POWd || inst.opcode == asBC_POWdi || inst.opcode == asBC_POWi64 ||
                    inst.opcode == asBC_POWu64) {
                    const short w1 = ReadBcSWordArg1(ip);
                    const short w2 = ReadBcSWordArg2(ip);
                    taintedWords.insert(w1);
                    taintedWords.insert(static_cast<short>(w1 - 1));
                    taintedWords.insert(w2);
                    taintedWords.insert(static_cast<short>(w2 - 1));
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
                       inst.opcode == asBC_BNOT || inst.opcode == asBC_CMPIi || inst.opcode == asBC_CMPIu ||
                       inst.opcode == asBC_SetV1 || inst.opcode == asBC_SetV2 || inst.opcode == asBC_NOT ||
                       inst.opcode == asBC_sbTOi || inst.opcode == asBC_swTOi || inst.opcode == asBC_ubTOi ||
                       inst.opcode == asBC_uwTOi || inst.opcode == asBC_iTOb || inst.opcode == asBC_iTOw) {
                markWord(ReadBcSWordArg0(ip), scalarIntWords);
            } else if (inst.opcode == asBC_CMPi || inst.opcode == asBC_CMPu) {
                markWord(ReadBcSWordArg0(ip), scalarIntWords);
                markWord(ReadBcSWordArg1(ip), scalarIntWords);
            } else if (inst.opcode == asBC_ADDf || inst.opcode == asBC_SUBf || inst.opcode == asBC_MULf ||
                       inst.opcode == asBC_DIVf || inst.opcode == asBC_MODf) {
                markWord(ReadBcSWordArg0(ip), scalarFloatWords);
                markWord(ReadBcSWordArg1(ip), scalarFloatWords);
                markWord(ReadBcSWordArg2(ip), scalarFloatWords);
            } else if (inst.opcode == asBC_ADDIf || inst.opcode == asBC_SUBIf || inst.opcode == asBC_MULIf) {
                markWord(ReadBcSWordArg0(ip), scalarFloatWords);
                markWord(ReadBcSWordArg1(ip), scalarFloatWords);
            } else if (inst.opcode == asBC_NEGf || inst.opcode == asBC_CMPIf) {
                markWord(ReadBcSWordArg0(ip), scalarFloatWords);
            } else if (inst.opcode == asBC_CMPf) {
                markWord(ReadBcSWordArg0(ip), scalarFloatWords);
                markWord(ReadBcSWordArg1(ip), scalarFloatWords);
            } else if (inst.opcode == asBC_fTOi || inst.opcode == asBC_fTOu || inst.opcode == asBC_iTOf ||
                       inst.opcode == asBC_uTOf) {
                markWord(ReadBcSWordArg0(ip), taintedWords);
            } else if (inst.opcode == asBC_POWi || inst.opcode == asBC_POWu || inst.opcode == asBC_POWf) {
                markWord(ReadBcSWordArg0(ip), taintedWords);
                markWord(ReadBcSWordArg1(ip), taintedWords);
                markWord(ReadBcSWordArg2(ip), taintedWords);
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
                vecBlockedWords.count(w0) || vecBlockedWords.count(w1) || vecBlockedWords.count(w2) ||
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
        taintedSlots = taintedWords;

        // Hoist entvars_t guards for pure loops.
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
                        DirectNativePlan purePlan;
                        const bool isPureNative =
                            (ev.kind == EvOpKind::None && vk == VecOpKind::None && !isMath && !arr.matched &&
                             IsPureNoEntityDestroy(cf) && AnalyzeDirectNativeCall(cf, config, purePlan));
                        if (ev.kind == EvOpKind::None && vk == VecOpKind::None && !isMath && !arr.matched &&
                            !isPureNative) {
                            pure = false;
                            break;
                        }
                        if (ev.kind == EvOpKind::Release) {
                            pure = false;
                            break;
                        }
                        if (isPureNative) {
                            auto markPtrOrigin = [&](int byteOff, int argWords) -> bool {
                                const int sIdx = FindStackIndexAtByteOffset(simStack, byteOff);
                                if (sIdx < 0) {
                                    return false;
                                }
                                const auto& si = simStack[static_cast<std::size_t>(sIdx)];
                                if (si.kind == VStackKind::PSF || si.kind == VStackKind::VAR) {
                                    const int span = std::max(1, argWords);
                                    for (int w = 0; w < span; ++w) {
                                        writtenSlots.insert(static_cast<short>(si.slot - w));
                                    }
                                    return true;
                                }
                                if (si.kind == VStackKind::PshNull || si.kind == VStackKind::PGA ||
                                    si.kind == VStackKind::PshGPtr) {
                                    return true;
                                }
                                return false;
                            };
                            if (purePlan.hasObj) {
                                const int objBytes =
                                    (cf->objectType != nullptr) ? static_cast<int>(cf->objectType->GetSize()) : 0;
                                const int objWords = (objBytes > 0) ? ((objBytes + 3) / 4) : 0;
                                if (objWords <= 0 || !markPtrOrigin(0, objWords)) {
                                    pure = false;
                                    break;
                                }
                            }
                            for (std::size_t ai = 0; ai < purePlan.argKinds.size(); ++ai) {
                                if (purePlan.argKinds[ai] == DirectArgKind::Ptr) {
                                    const asCDataType& dt = cf->parameterTypes[static_cast<asUINT>(ai)];
                                    int argWords = 0;
                                    if (dt.IsObject() && !dt.IsObjectHandle()) {
                                        argWords = dt.GetSizeInMemoryDWords();
                                    } else if (dt.GetTypeInfo() != nullptr) {
                                        const asUINT bytes = dt.GetTypeInfo()->GetSize();
                                        argWords = bytes > 0 ? static_cast<int>((bytes + 3u) / 4u) : 0;
                                    }
                                    if (argWords <= 0 || !markPtrOrigin(purePlan.argByteOffsets[ai], argWords)) {
                                        pure = false;
                                        break;
                                    }
                                }
                            }
                            if (!pure) {
                                break;
                            }
                            simStack.clear();
                        } else if (ev.kind == EvOpKind::FloatGet || ev.kind == EvOpKind::FloatSet ||
                                   ev.kind == EvOpKind::IntGet || ev.kind == EvOpKind::IntSet ||
                                   ev.kind == EvOpKind::VecGet || ev.kind == EvOpKind::VecSet) {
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
                    } else if (ins.opcode == asBC_Thiscall1) {
                        const asDWORD fid = ReadBcDWordArg(ip, 1);
                        asCScriptFunction* cf =
                            (fid < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[fid] : nullptr;
                        const ArrayOpInfo arr = ClassifyArrayOp(cf);
                        if (arr.matched) {
                            popSim(2);
                        } else {
                            pure = false;
                            break;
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

        if (config.enableArrayLicm && config.arrayAccessFastPath && config.arrayAccess.IsValid() && engine != nullptr) {
            for (const auto& loop : analysis.loops) {
                HoistedLoopPlan* exactMatchPlan = nullptr;
                bool overlapsExisting = false;
                for (auto& prevHl : hoistedLoopPlans) {
                    if (prevHl.headerIndex == loop.headerIndex && prevHl.backedgeIndex == loop.backedgeIndex) {
                        exactMatchPlan = &prevHl;
                        break;
                    }
                    if (!(loop.backedgeIndex < prevHl.headerIndex || loop.headerIndex > prevHl.backedgeIndex)) {
                        overlapsExisting = true;
                        break;
                    }
                }
                if (overlapsExisting) {
                    continue;
                }
                bool safe = true;
                std::vector<VStackItem> simStack;
                std::unordered_set<short> writtenSlots;
                std::vector<HoistedArrayKey> foundArrays;
                auto addArrayKey = [&](const HoistedArrayKey& k) {
                    for (const auto& ex : foundArrays) {
                        if (ex == k) {
                            return;
                        }
                    }
                    if (foundArrays.size() < 4) {
                        foundArrays.push_back(k);
                    }
                };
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
                    if (ins.isJumpTarget) {
                        simStack.clear();
                    }
                    if (ins.opcode == asBC_PshVPtr) {
                        simStack.push_back({VStackKind::PshVPtr, ReadBcSWordArg0(ip), 0, 0});
                    } else if (ins.opcode == asBC_PshGPtr) {
                        simStack.push_back({VStackKind::PshGPtr, 0, 0, ReadBcPtrArg(ip, 1)});
                    } else if (ins.opcode == asBC_PGA) {
                        simStack.push_back({VStackKind::PGA, 0, 0, ReadBcPtrArg(ip, 1)});
                    } else if (ins.opcode == asBC_PshV4) {
                        simStack.push_back({VStackKind::PshV4, ReadBcSWordArg0(ip), 0, 0});
                    } else if (ins.opcode == asBC_PshC4) {
                        simStack.push_back({VStackKind::PshC4, 0, ReadBcDWordArg(ip, 1), 0});
                    } else if (ins.opcode == asBC_PshNull) {
                        simStack.push_back({VStackKind::PshNull, 0, 0, 0});
                    } else if (ins.opcode == asBC_PshRPtr) {
                        simStack.push_back({VStackKind::PshRPtr, 0, 0, 0});
                    } else if (ins.opcode == asBC_PopPtr || ins.opcode == asBC_PopRPtr) {
                        popSim(1);
                    } else if (ins.opcode == asBC_RDSPtr) {
                        simStack.clear();
                    } else if (ins.opcode == asBC_CALLSYS) {
                        const asDWORD fid = ReadBcDWordArg(ip, 1);
                        asCScriptFunction* cf =
                            (fid < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[fid] : nullptr;
                        const ArrayOpInfo arr = ClassifyArrayOp(cf);
                        const EvCallInfo ev = ClassifyEntVars(cf);
                        const VecOpKind vk = ClassifyVec3(cf);
                        MathIntrinsicKind mk = MathIntrinsicKind::SqrtClampZeroF32;
                        const bool isMath = ClassifyMath(cf, mk);
                        std::uint32_t eff = NativeEffectFlags::kNone;
                        if (cf != nullptr) {
                            const auto eit = config.nativeEffectFlags.find(cf->id);
                            if (eit != config.nativeEffectFlags.end()) {
                                eff = eit->second;
                            }
                        }
                        const bool isReadOnlyPure =
                            (eff & (NativeEffectFlags::kNoMemoryWrites | NativeEffectFlags::kNoLifetimeChanges)) ==
                            (NativeEffectFlags::kNoMemoryWrites | NativeEffectFlags::kNoLifetimeChanges);
                        if (arr.matched) {
                            if (simStack.size() >= 2) {
                                const auto& arrIt = simStack.back();
                                if (arrIt.kind == VStackKind::PshVPtr) {
                                    addArrayKey(HoistedArrayKey{HoistedArrayKind::LocalSlot, arrIt.slot, 0});
                                } else if (arrIt.kind == VStackKind::PGA) {
                                    addArrayKey(HoistedArrayKey{HoistedArrayKind::GlobalObj, 0, arrIt.ptr});
                                } else if (arrIt.kind == VStackKind::PshGPtr) {
                                    addArrayKey(HoistedArrayKey{HoistedArrayKind::GlobalHandle, 0, arrIt.ptr});
                                }
                            }
                            popSim(2);
                        } else if (ev.kind != EvOpKind::None && ev.kind != EvOpKind::Release) {
                            simStack.clear();
                        } else if (vk != VecOpKind::None || isMath || isReadOnlyPure) {
                            simStack.clear();
                        } else {
                            safe = false;
                            break;
                        }
                    } else if (ins.opcode == asBC_RefCpyV) {
                        ArrayHandleIdiom idiom;
                        if (MatchArrayHandleIdiom(k, loop.backedgeIndex, idiom) && simStack.size() >= 2) {
                            const auto& arrIt = simStack.back();
                            if (arrIt.kind == VStackKind::PshVPtr) {
                                addArrayKey(HoistedArrayKey{HoistedArrayKind::LocalSlot, arrIt.slot, 0});
                            } else if (arrIt.kind == VStackKind::PGA) {
                                addArrayKey(HoistedArrayKey{HoistedArrayKind::GlobalObj, 0, arrIt.ptr});
                            } else if (arrIt.kind == VStackKind::PshGPtr) {
                                addArrayKey(HoistedArrayKey{HoistedArrayKind::GlobalHandle, 0, arrIt.ptr});
                            }
                            if (idiom.hasCpyRtoV4) {
                                writtenSlots.insert(idiom.cpyDstSlot);
                            }
                            k = idiom.endIdx;
                            simStack.clear();
                        } else {
                            safe = false;
                            break;
                        }
                    } else if (ins.opcode == asBC_Thiscall1) {
                        const asDWORD fid = ReadBcDWordArg(ip, 1);
                        asCScriptFunction* cf =
                            (fid < engine->scriptFunctions.GetLength()) ? engine->scriptFunctions[fid] : nullptr;
                        const ArrayOpInfo arr = ClassifyArrayOp(cf);
                        if (arr.matched) {
                            if (simStack.size() >= 2) {
                                const auto& arrIt = simStack.back();
                                if (arrIt.kind == VStackKind::PshVPtr) {
                                    addArrayKey(HoistedArrayKey{HoistedArrayKind::LocalSlot, arrIt.slot, 0});
                                } else if (arrIt.kind == VStackKind::PGA) {
                                    addArrayKey(HoistedArrayKey{HoistedArrayKind::GlobalObj, 0, arrIt.ptr});
                                } else if (arrIt.kind == VStackKind::PshGPtr) {
                                    addArrayKey(HoistedArrayKey{HoistedArrayKind::GlobalHandle, 0, arrIt.ptr});
                                }
                            }
                            popSim(2);
                        } else {
                            safe = false;
                            break;
                        }
                    } else if (ins.opcode == asBC_CALLINTF) {
                        if (!config.enablePolyInline) {
                            safe = false;
                            break;
                        }
                        simStack.clear();
                    } else if (ins.opcode == asBC_SetV1 || ins.opcode == asBC_SetV2 || ins.opcode == asBC_SetV4 ||
                               ins.opcode == asBC_CpyVtoV4 || ins.opcode == asBC_CpyRtoV4 ||
                               ins.opcode == asBC_CpyGtoV4 || ins.opcode == asBC_IncVi || ins.opcode == asBC_DecVi ||
                               ins.opcode == asBC_NEGi || ins.opcode == asBC_NEGf || ins.opcode == asBC_BNOT ||
                               ins.opcode == asBC_ADDi || ins.opcode == asBC_SUBi || ins.opcode == asBC_MULi ||
                               ins.opcode == asBC_DIVi || ins.opcode == asBC_MODi || ins.opcode == asBC_DIVu ||
                               ins.opcode == asBC_MODu || ins.opcode == asBC_BAND || ins.opcode == asBC_BOR ||
                               ins.opcode == asBC_BXOR || ins.opcode == asBC_BSLL || ins.opcode == asBC_BSRL ||
                               ins.opcode == asBC_BSRA || ins.opcode == asBC_ADDIi || ins.opcode == asBC_SUBIi ||
                               ins.opcode == asBC_MULIi || ins.opcode == asBC_ADDf || ins.opcode == asBC_SUBf ||
                               ins.opcode == asBC_MULf || ins.opcode == asBC_DIVf || ins.opcode == asBC_ADDIf ||
                               ins.opcode == asBC_SUBIf || ins.opcode == asBC_MULIf || ins.opcode == asBC_iTOf ||
                               ins.opcode == asBC_fTOi || ins.opcode == asBC_sbTOi || ins.opcode == asBC_swTOi ||
                               ins.opcode == asBC_ubTOi || ins.opcode == asBC_uwTOi || ins.opcode == asBC_iTOb ||
                               ins.opcode == asBC_iTOw || ins.opcode == asBC_RDR4 || ins.opcode == asBC_LDV) {
                        writtenSlots.insert(ReadBcSWordArg0(ip));
                        simStack.clear();
                    } else if (ins.opcode == asBC_CHKREF || ins.opcode == asBC_ChkRefS || ins.opcode == asBC_ChkNullS ||
                               ins.opcode == asBC_ChkNullV || ins.opcode == asBC_JitEntry ||
                               ins.opcode == asBC_SUSPEND || ins.opcode == asBC_LABEL || ins.opcode == asBC_Block ||
                               ins.opcode == asBC_ObjInfo || ins.opcode == asBC_VarDecl || ins.opcode == asBC_LINE) {
                    } else if (ins.opcode == asBC_CMPi || ins.opcode == asBC_CMPIi || ins.opcode == asBC_CMPu ||
                               ins.opcode == asBC_CMPIu || ins.opcode == asBC_CMPf || ins.opcode == asBC_CMPIf ||
                               ins.opcode == asBC_CmpPtr || ins.opcode == asBC_JMP || ins.opcode == asBC_JZ ||
                               ins.opcode == asBC_JNZ || ins.opcode == asBC_JS || ins.opcode == asBC_JNS ||
                               ins.opcode == asBC_JP || ins.opcode == asBC_JNP || ins.opcode == asBC_TZ ||
                               ins.opcode == asBC_TNZ || ins.opcode == asBC_TS || ins.opcode == asBC_TNS ||
                               ins.opcode == asBC_TP || ins.opcode == asBC_TNP || ins.opcode == asBC_CpyVtoR4 ||
                               ins.opcode == asBC_ClrHi || ins.opcode == asBC_PshG4 || ins.opcode == asBC_LDG) {
                        simStack.clear();
                    } else {
                        safe = false;
                        break;
                    }
                }
                if (!safe || foundArrays.empty()) {
                    continue;
                }
                if (exactMatchPlan != nullptr) {
                    for (const auto& ak : foundArrays) {
                        if (ak.kind == HoistedArrayKind::LocalSlot && writtenSlots.count(ak.slot) != 0) {
                            continue;
                        }
                        if constexpr (kPtrWords == 2) {
                            if (ak.kind == HoistedArrayKind::LocalSlot &&
                                writtenSlots.count(static_cast<short>(ak.slot - 1)) != 0) {
                                continue;
                            }
                        }
                        bool dup = false;
                        for (const auto& ex : exactMatchPlan->arrayKeys) {
                            if (ex == ak) {
                                dup = true;
                                break;
                            }
                        }
                        if (!dup) {
                            exactMatchPlan->arrayKeys.push_back(ak);
                        }
                    }
                    continue;
                }
                HoistedLoopPlan plan;
                plan.headerIndex = loop.headerIndex;
                plan.backedgeIndex = loop.backedgeIndex;
                for (const auto& ak : foundArrays) {
                    if (ak.kind == HoistedArrayKind::LocalSlot && writtenSlots.count(ak.slot) != 0) {
                        continue;
                    }
                    if constexpr (kPtrWords == 2) {
                        if (ak.kind == HoistedArrayKind::LocalSlot &&
                            writtenSlots.count(static_cast<short>(ak.slot - 1)) != 0) {
                            continue;
                        }
                    }
                    plan.arrayKeys.push_back(ak);
                }
                if (!plan.arrayKeys.empty()) {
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

    void EmitObsEvent(JitExecEventKind kind, std::uint32_t siteId, std::uint16_t opcode = 0u,
                      JitFallbackReason reason = JitFallbackReason::None, JitExecRoute route = JitExecRoute::None,
                      JitIsaKind isa = JitIsaKind::None) {
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        asmjit::InvokeNode* obsCall = nullptr;
        cc.invoke(asmjit::Out(obsCall), asmjit::imm(&RecordExecEventThunk),
                  asmjit::FuncSignature::build<void, std::uint32_t, asIScriptFunction*, std::uint32_t, std::uint32_t,
                                               std::uint32_t>());
        obsCall->set_arg(0, asmjit::imm(static_cast<std::uint32_t>(kind)));
        obsCall->set_arg(1, asmjit::imm(func));
        obsCall->set_arg(2, asmjit::imm(hooks != nullptr ? hooks->codeGeneration : 0u));
        obsCall->set_arg(3, asmjit::imm(siteId));
        obsCall->set_arg(4, asmjit::imm(PackObserverDetail(opcode, reason, route, isa)));
#else
        (void)kind;
        (void)siteId;
        (void)opcode;
        (void)reason;
        (void)route;
        (void)isa;
#endif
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

    bool LoadDirectArgFromVStack(const VStackItem& it, DirectArgKind kind, DirectNativeLoadedArg& out) {
        out.kind = kind;
        switch (kind) {
        case DirectArgKind::I32:
        case DirectArgKind::U32:
            out.gp = cc.new_gp32("t2_dc_a32");
            if (it.kind == VStackKind::PshC4) {
                cc.mov(out.gp, asmjit::imm(it.imm32));
                return true;
            }
            if (it.kind == VStackKind::PshV4) {
                LoadAny32(out.gp, it.slot);
                return true;
            }
            return false;
        case DirectArgKind::F32:
            out.vec = cc.new_xmm("t2_dc_f32");
            if (it.kind == VStackKind::PshC4 || it.kind == VStackKind::PshV4) {
                LoadFloatItem(it, out.vec);
                return true;
            }
            return false;
        case DirectArgKind::Ptr:
            out.gp = cc.new_gp_ptr("t2_dc_ptr");
            if (it.kind == VStackKind::PshNull) {
                cc.xor_(out.gp, out.gp);
                return true;
            }
            if (it.kind == VStackKind::PshVPtr) {
                cc.mov(out.gp, FpSlot(it.slot, static_cast<std::uint32_t>(kPtrBytes)));
                return true;
            }
            if (it.kind == VStackKind::PSF) {
                if (auto vit = vecRegs.find(it.slot); vit != vecRegs.end()) {
                    const std::int32_t baseOff =
                        -static_cast<std::int32_t>(it.slot) * static_cast<std::int32_t>(kWordBytes);
                    StoreVecToMem(fpPtr, vit->second, baseOff);
                }
                cc.lea(out.gp, FpSlot(it.slot, static_cast<std::uint32_t>(kPtrBytes)));
                return true;
            }
            if (it.kind == VStackKind::PshRPtr) {
                MaterializeVReg();
                cc.mov(out.gp, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                return true;
            }
            if (it.kind == VStackKind::PshGPtr) {
                asmjit::x86::Gp gp = cc.new_gp_ptr("t2_dc_gp");
                cc.mov(gp, asmjit::imm(it.ptr));
                cc.mov(out.gp, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
                return true;
            }
            if (it.kind == VStackKind::PGA) {
                cc.mov(out.gp, asmjit::imm(it.ptr));
                return true;
            }
            return false;
        case DirectArgKind::I64:
        case DirectArgKind::U64:
        case DirectArgKind::F64:
            return false;
        }
        return false;
    }

    bool TryEmitDirectNativeVStack(std::size_t index, asCScriptFunction* callee) {
        DirectNativePlan plan;
        if (!AnalyzeDirectNativeCall(callee, config, plan)) {
            return false;
        }
        const asDWORD* ip = bc + analysis.insts[index].wordOffset;
        const asDWORD* nextIp = ip + analysis.insts[index].sizeWords;
        const asDWORD funcId = ReadBcDWordArg(ip, 1);

        bool canUseVStack = false;
        std::size_t neededItems = 0;
        if (!vStack.empty() && plan.totalArgBytes >= 0) {
            int accBytes = 0;
            for (std::size_t k = vStack.size(); k > 0; --k) {
                accBytes += ItemSizeBytes(vStack[k - 1]);
                ++neededItems;
                if (accBytes == plan.totalArgBytes) {
                    canUseVStack = true;
                    break;
                }
                if (accBytes > plan.totalArgBytes) {
                    break;
                }
            }
        }
        if (canUseVStack) {
            const std::size_t baseIdx = vStack.size() - neededItems;
            int offCheck = 0;
            for (std::size_t j = vStack.size(); j > baseIdx; --j) {
                const VStackItem& it = vStack[j - 1];
                if (it.kind == VStackKind::VAR) {
                    canUseVStack = false;
                    break;
                }
                offCheck += ItemSizeBytes(it);
            }
            (void)offCheck;
            if (canUseVStack && plan.hasObj) {
                const int objIdx = FindStackIndexAtByteOffset(vStack, 0);
                if (objIdx < static_cast<int>(baseIdx)) {
                    canUseVStack = false;
                }
            }
            if (canUseVStack) {
                for (std::size_t i = 0; i < plan.argKinds.size(); ++i) {
                    const int argIdx = FindStackIndexAtByteOffset(vStack, plan.argByteOffsets[i]);
                    if (argIdx < static_cast<int>(baseIdx)) {
                        canUseVStack = false;
                        break;
                    }
                    const int sz = ItemSizeBytes(vStack[static_cast<std::size_t>(argIdx)]);
                    const DirectArgKind k = plan.argKinds[i];
                    const bool okSz =
                        (k == DirectArgKind::I64 || k == DirectArgKind::U64 || k == DirectArgKind::F64)
                            ? (sz == 8)
                            : ((k == DirectArgKind::Ptr) ? (sz == static_cast<int>(kPtrBytes)) : (sz == 4));
                    if (!okSz) {
                        canUseVStack = false;
                        break;
                    }
                }
            }
        }

        if (canUseVStack) {
            const std::size_t baseIdx = vStack.size() - neededItems;
            std::vector<VStackItem> savedItems(vStack.begin() + static_cast<std::ptrdiff_t>(baseIdx), vStack.end());
            auto flushPrefix = [&]() {
                if (baseIdx == 0) {
                    vStack.clear();
                    return;
                }
                int totalBytes = 0;
                for (std::size_t i = 0; i < baseIdx; ++i) {
                    totalBytes += ItemSizeBytes(vStack[i]);
                }
                cc.sub(spPtr, asmjit::imm(totalBytes));
                int curOff = 0;
                for (std::size_t i = baseIdx; i > 0; --i) {
                    if (vStack[i - 1].kind == VStackKind::PshRPtr) {
                        MaterializeVReg();
                    }
                    EmitMaterializeItem(vStack[i - 1], curOff);
                    curOff += ItemSizeBytes(vStack[i - 1]);
                }
                vStack.clear();
            };

            bool okLoad = true;
            asmjit::x86::Gp objReg;
            asmjit::Label slowPath = cc.new_label();
            asmjit::Label done = cc.new_label();
            if (plan.hasObj) {
                const int objIdx = FindStackIndexAtByteOffset(savedItems, 0);
                DirectNativeLoadedArg objLoaded;
                if (objIdx < 0 || !LoadDirectArgFromVStack(savedItems[static_cast<std::size_t>(objIdx)],
                                                           DirectArgKind::Ptr, objLoaded)) {
                    okLoad = false;
                } else {
                    objReg = objLoaded.gp;
                }
            }
            std::vector<DirectNativeLoadedArg> loaded(plan.argKinds.size());
            if (okLoad) {
                for (std::size_t i = 0; i < plan.argKinds.size(); ++i) {
                    const int argIdx = FindStackIndexAtByteOffset(savedItems, plan.argByteOffsets[i]);
                    if (argIdx < 0 || !LoadDirectArgFromVStack(savedItems[static_cast<std::size_t>(argIdx)],
                                                               plan.argKinds[i], loaded[i])) {
                        okLoad = false;
                        break;
                    }
                }
            }
            if (okLoad) {
                bool selectiveOk = true;
                struct EscapedRange {
                    short lo = 0;
                    short hi = 0;
                };
                std::vector<EscapedRange> escapedReadRanges;
                std::vector<EscapedRange> escapedWriteRanges;
                auto notePtrOrigin = [&](const VStackItem& it, int argWords, bool mayWrite) {
                    if (it.kind == VStackKind::PSF) {
                        const int span = std::max(1, argWords);
                        const EscapedRange r{static_cast<short>(it.slot - (span - 1)), it.slot};
                        escapedReadRanges.push_back(r);
                        if (mayWrite) {
                            escapedWriteRanges.push_back(r);
                        }
                    } else if (it.kind == VStackKind::PshNull || it.kind == VStackKind::PGA ||
                               it.kind == VStackKind::PshGPtr) {
                        return;
                    } else {
                        selectiveOk = false;
                    }
                };
                if (plan.hasObj) {
                    const int objIdx = FindStackIndexAtByteOffset(savedItems, 0);
                    const int objBytes =
                        (callee->objectType != nullptr) ? static_cast<int>(callee->objectType->GetSize()) : 0;
                    const int objWords = (objBytes > 0) ? ((objBytes + 3) / 4) : 0;
                    if (objIdx >= 0 && objWords > 0) {
                        notePtrOrigin(savedItems[static_cast<std::size_t>(objIdx)], objWords, !callee->IsReadOnly());
                    } else {
                        selectiveOk = false;
                    }
                }
                for (std::size_t i = 0; i < plan.argKinds.size() && selectiveOk; ++i) {
                    if (plan.argKinds[i] == DirectArgKind::Ptr) {
                        const int argIdx = FindStackIndexAtByteOffset(savedItems, plan.argByteOffsets[i]);
                        if (argIdx >= 0) {
                            const asCDataType& dt = callee->parameterTypes[static_cast<asUINT>(i)];
                            int w = 0;
                            if (dt.IsObject() && !dt.IsObjectHandle()) {
                                w = dt.GetSizeInMemoryDWords();
                            } else if (dt.GetTypeInfo() != nullptr) {
                                const asUINT bytes = dt.GetTypeInfo()->GetSize();
                                w = bytes > 0 ? static_cast<int>((bytes + 3u) / 4u) : 0;
                            } else if (dt.IsReference() && dt.GetSizeOnStackDWords() > 0) {
                                w = std::max(1, dt.GetSizeInMemoryDWords());
                            }
                            if (w <= 0) {
                                selectiveOk = false;
                            } else {
                                notePtrOrigin(savedItems[static_cast<std::size_t>(argIdx)], w, !dt.IsReadOnly());
                            }
                        } else {
                            selectiveOk = false;
                        }
                    }
                }
                auto overlapsRange = [&](const std::vector<EscapedRange>& ranges, short slot, int widthWords) {
                    const short sLo = static_cast<short>(slot - (widthWords - 1));
                    const short sHi = slot;
                    for (const auto& er : ranges) {
                        if (sLo <= er.hi && er.lo <= sHi) {
                            return true;
                        }
                    }
                    return false;
                };
                auto syncSelected = [&]() {
                    if (!selectiveOk) {
                        SyncAllRegsToFrame();
                        return;
                    }
                    for (const auto& kv : intRegs) {
                        if (overlapsRange(escapedReadRanges, kv.first, 1)) {
                            cc.mov(FpSlot(kv.first, 4), kv.second);
                        }
                    }
                    for (const auto& kv : floatRegs) {
                        if (overlapsRange(escapedReadRanges, kv.first, 1)) {
                            cc.movss(FpSlot(kv.first, 4), kv.second);
                        }
                    }
                    for (const auto& kv : vecRegs) {
                        if (overlapsRange(escapedReadRanges, kv.first, 3)) {
                            const std::int32_t baseOff =
                                -static_cast<std::int32_t>(kv.first) * static_cast<std::int32_t>(kWordBytes);
                            StoreVecToMem(fpPtr, kv.second, baseOff);
                        }
                    }
                };
                auto reloadSelected = [&]() {
                    if (!selectiveOk) {
                        ReloadAllRegsFromFrame();
                        return;
                    }
                    for (const auto& kv : intRegs) {
                        if (overlapsRange(escapedWriteRanges, kv.first, 1)) {
                            bbConstInt32.erase(kv.first);
                            InvalidateEvGuardForSlot(kv.first, 1);
                            cc.mov(kv.second, FpSlot(kv.first, 4));
                        }
                    }
                    for (const auto& kv : floatRegs) {
                        if (overlapsRange(escapedWriteRanges, kv.first, 1)) {
                            bbConstInt32.erase(kv.first);
                            InvalidateEvGuardForSlot(kv.first, 1);
                            cc.movss(kv.second, FpSlot(kv.first, 4));
                        }
                    }
                    for (const auto& kv : vecRegs) {
                        if (overlapsRange(escapedWriteRanges, kv.first, 3)) {
                            const std::int32_t baseOff =
                                -static_cast<std::int32_t>(kv.first) * static_cast<std::int32_t>(kWordBytes);
                            LoadVecFromMem(kv.second, fpPtr, baseOff);
                        }
                    }
                };

                flushPrefix();
                MaterializeVReg();
                if (plan.hasObj) {
                    cc.test(objReg, objReg);
                    cc.jz(slowPath);
                }
                asmjit::Label nativeExit = cc.new_label();
                bool usedExitLabel = false;
                const bool omitVmSync = CanOmitDirectNativeVmSync(plan, config);
                syncSelected();
                if (!omitVmSync) {
                    cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
                    cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
                }
                if (!EmitDirectNativeInvokeAndRet(cc, plan, regsPtr, objReg, loaded, ip, nextIp, config,
                                                  selectiveOk ? nativeExit : exitLabel, &usedExitLabel,
                                                  omitVmSync ? &spPtr : nullptr, omitVmSync ? &fpPtr : nullptr)) {
                    return false;
                }
                reloadSelected();
                if (plan.hasObj || (selectiveOk && usedExitLabel)) {
                    cc.jmp(done);
                }
                if (selectiveOk && usedExitLabel) {
                    cc.bind(nativeExit);
                    for (const auto& kv : intRegs) {
                        if (!overlapsRange(escapedReadRanges, kv.first, 1)) {
                            cc.mov(FpSlot(kv.first, 4), kv.second);
                        }
                    }
                    for (const auto& kv : floatRegs) {
                        if (!overlapsRange(escapedReadRanges, kv.first, 1)) {
                            cc.movss(FpSlot(kv.first, 4), kv.second);
                        }
                    }
                    for (const auto& kv : vecRegs) {
                        if (!overlapsRange(escapedReadRanges, kv.first, 3)) {
                            const std::int32_t baseOff =
                                -static_cast<std::int32_t>(kv.first) * static_cast<std::int32_t>(kWordBytes);
                            StoreVecToMem(fpPtr, kv.second, baseOff);
                        }
                    }
                    cc.jmp(exitLabel);
                }
                if (plan.hasObj) {
                    cc.bind(slowPath);
                    vStack = std::move(savedItems);
                    EmitSysSlow(ip, funcId, done);
                }
                cc.bind(done);
                ClearVReg();
                return true;
            }
        }

        // Materialize vStack so arguments can load from SpSlot.
        FlushVStack();
        MaterializeVReg();

        asmjit::Label slowPath = cc.new_label();
        asmjit::Label done = cc.new_label();

        asmjit::x86::Gp objReg;
        if (plan.hasObj) {
            objReg = cc.new_gp_ptr("t2_dcs_obj");
            cc.mov(objReg, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(objReg, objReg);
            cc.jz(slowPath);
        }

        std::vector<DirectNativeLoadedArg> loaded(plan.argKinds.size());
        for (std::size_t i = 0; i < plan.argKinds.size(); ++i) {
            const int off = plan.argByteOffsets[i];
            DirectNativeLoadedArg& la = loaded[i];
            la.kind = plan.argKinds[i];
            switch (la.kind) {
            case DirectArgKind::I32:
            case DirectArgKind::U32:
                la.gp = cc.new_gp32("t2_dcs_a32");
                cc.mov(la.gp, SpSlot(off, 4));
                break;
            case DirectArgKind::I64:
            case DirectArgKind::U64:
                if constexpr (kPtrBytes == 8) {
                    la.gp = cc.new_gp64("t2_dcs_a64");
                    cc.mov(la.gp, SpSlot(off, 8));
                } else {
                    return false;
                }
                break;
            case DirectArgKind::F32:
                la.vec = cc.new_xmm("t2_dcs_f32");
                cc.movss(la.vec, SpSlot(off, 4));
                break;
            case DirectArgKind::F64:
                la.vec = cc.new_xmm("t2_dcs_f64");
                cc.movsd(la.vec, SpSlot(off, 8));
                break;
            case DirectArgKind::Ptr:
                la.gp = cc.new_gp_ptr("t2_dcs_ptr");
                cc.mov(la.gp, SpSlot(off, static_cast<std::uint32_t>(kPtrBytes)));
                break;
            }
        }

        if (plan.totalArgBytes > 0) {
            cc.add(spPtr, asmjit::imm(plan.totalArgBytes));
        }
        const bool omitVmSync = CanOmitDirectNativeVmSync(plan, config);
        SyncAllRegsToFrame();
        if (!omitVmSync) {
            cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
            cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
        }

        if (!EmitDirectNativeInvokeAndRet(cc, plan, regsPtr, objReg, loaded, ip, nextIp, config, exitLabel, nullptr,
                                          omitVmSync ? &spPtr : nullptr, omitVmSync ? &fpPtr : nullptr)) {
            return false;
        }
        ReloadAllRegsFromFrame();

        if (plan.hasObj) {
            cc.jmp(done);
            cc.bind(slowPath);
            EmitSysSlow(ip, funcId, done);
        }
        cc.bind(done);
        ClearVReg();
        return true;
    }

    void EmitDirectJitCallFastBody(const asmjit::x86::Gp& calleeFuncReg, const asmjit::x86::Gp& calleeJitReg,
                                   const asmjit::x86::Gp& varSpaceWordsReg, const asmjit::x86::Gp& stackNeedWordsReg,
                                   const asmjit::x86::Gp& calleeBcReg, const asDWORD* nextIp,
                                   const asmjit::Label& slowLabel, const asmjit::Label& doneLabel) {
        asmjit::x86::Gp ctx = cc.new_gp_ptr("t2_dj_ctx");
        cc.mov(ctx, RegPtr(kRegCtx, static_cast<std::uint32_t>(kPtrBytes)));

        // Check callstack capacity safely for non-multiple-of-9 capacities.
        asmjit::x86::Gp csLen = cc.new_gp32("t2_dj_cslen");
        asmjit::x86::Gp csNext = cc.new_gp32("t2_dj_csnext");
        asmjit::x86::Gp csMax = cc.new_gp32("t2_dj_csmax");
        if (!config.ignoreSuspend && !config.backedgeSuspendPoll) {
            cc.cmp(RegPtr(kRegDoProcessSuspend, 1), asmjit::imm(0));
            cc.jne(slowLabel);
        }
        cc.mov(csLen, asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxCallStackLen)));
        cc.mov(csNext, csLen);
        cc.add(csNext, asmjit::imm(kCallStackFrameWords));
        cc.mov(csMax, asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxCallStackMaxLen)));
        cc.cmp(csNext, csMax);
        cc.ja(slowLabel);

        asmjit::x86::Gp sbLen = cc.new_gp32("t2_dj_sblen");
        cc.mov(sbLen, asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStackBlocksLen)));
        cc.test(sbLen, sbLen);
        cc.jz(slowLabel);
        asmjit::x86::Gp stackIdx = cc.new_gp32("t2_dj_sidx");
        cc.mov(stackIdx, asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStackIndex)));
        asmjit::x86::Gp sbArr = cc.new_gp_ptr("t2_dj_sbarr");
        cc.mov(sbArr, asmjit::x86::ptr(ctx, static_cast<std::int32_t>(kCtxStackBlocksArray),
                                       static_cast<std::uint32_t>(kPtrBytes)));
        asmjit::x86::Gp idxP = cc.new_gp_ptr("t2_dj_idxp");
        if constexpr (kPtrBytes == 8) {
            cc.mov(idxP.r32(), stackIdx);
        } else {
            cc.mov(idxP, stackIdx);
        }
        asmjit::x86::Gp sbBase = cc.new_gp_ptr("t2_dj_sbbase");
        cc.mov(sbBase,
               asmjit::x86::ptr(sbArr, idxP, (kPtrBytes == 8 ? 3 : 2), 0, static_cast<std::uint32_t>(kPtrBytes)));
        cc.cmp(spPtr, sbBase);
        cc.jb(slowLabel);
        asmjit::x86::Gp availBytes = cc.new_gp_ptr("t2_dj_avail");
        cc.mov(availBytes, spPtr);
        cc.sub(availBytes, sbBase);
        asmjit::x86::Gp needBytes = cc.new_gp_ptr("t2_dj_need");
        if constexpr (kPtrBytes == 8) {
            cc.mov(needBytes.r32(), stackNeedWordsReg);
        } else {
            cc.mov(needBytes, stackNeedWordsReg);
        }
        cc.add(needBytes, asmjit::imm(kReserveStackWords));
        cc.shl(needBytes, asmjit::imm(2));
        cc.cmp(availBytes, needBytes);
        cc.jb(slowLabel);

        // Push CALLSTACK_FRAME_SIZE frame matching asCContext::PushCallState exactly.
        asmjit::x86::Gp csArr = cc.new_gp_ptr("t2_dj_csarr");
        cc.mov(csArr, asmjit::x86::ptr(ctx, static_cast<std::int32_t>(kCtxCallStackArray),
                                       static_cast<std::uint32_t>(kPtrBytes)));
        asmjit::x86::Gp csLenP = cc.new_gp_ptr("t2_dj_cslenp");
        if constexpr (kPtrBytes == 8) {
            cc.mov(csLenP.r32(), csLen);
        } else {
            cc.mov(csLenP, csLen);
        }
        asmjit::x86::Gp frameSlot = cc.new_gp_ptr("t2_dj_fslot");
        cc.lea(frameSlot, asmjit::x86::ptr(csArr, csLenP, (kPtrBytes == 8 ? 3 : 2)));

        asmjit::x86::Gp callerFnReg = cc.new_gp_ptr("t2_dj_caller");
        cc.mov(callerFnReg, asmjit::imm(func));
        asmjit::x86::Gp nextIpReg = cc.new_gp_ptr("t2_dj_nip");
        cc.mov(nextIpReg, asmjit::imm(nextIp));

        cc.mov(asmjit::x86::ptr(frameSlot, 0 * static_cast<std::int32_t>(kPtrBytes),
                                static_cast<std::uint32_t>(kPtrBytes)),
               fpPtr);
        cc.mov(asmjit::x86::ptr(frameSlot, 1 * static_cast<std::int32_t>(kPtrBytes),
                                static_cast<std::uint32_t>(kPtrBytes)),
               callerFnReg);
        cc.mov(asmjit::x86::ptr(frameSlot, 2 * static_cast<std::int32_t>(kPtrBytes),
                                static_cast<std::uint32_t>(kPtrBytes)),
               nextIpReg);
        cc.mov(asmjit::x86::ptr(frameSlot, 3 * static_cast<std::int32_t>(kPtrBytes),
                                static_cast<std::uint32_t>(kPtrBytes)),
               spPtr);
        cc.mov(asmjit::x86::ptr(frameSlot, 4 * static_cast<std::int32_t>(kPtrBytes),
                                static_cast<std::uint32_t>(kPtrBytes)),
               idxP);

        cc.add(csLen, asmjit::imm(kCallStackFrameWords));
        cc.mov(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxCallStackLen)), csLen);
        cc.mov(asmjit::x86::ptr(ctx, static_cast<std::int32_t>(kCtxCurrentFunction),
                                static_cast<std::uint32_t>(kPtrBytes)),
               calleeFuncReg);

        cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
        asmjit::x86::Gp varBytes = cc.new_gp_ptr("t2_dj_vbytes");
        if constexpr (kPtrBytes == 8) {
            cc.mov(varBytes.r32(), varSpaceWordsReg);
        } else {
            cc.mov(varBytes, varSpaceWordsReg);
        }
        cc.shl(varBytes, asmjit::imm(2));
        asmjit::x86::Gp newSp = cc.new_gp_ptr("t2_dj_nsp");
        cc.mov(newSp, spPtr);
        cc.sub(newSp, varBytes);
        cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), newSp);
        cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), calleeBcReg);

        asmjit::InvokeNode* call = nullptr;
        cc.invoke(asmjit::Out(call), calleeJitReg, asmjit::FuncSignature::build<void, asSVMRegisters*, asPWORD>());
        call->set_arg(0, regsPtr);
        call->set_arg(1, asmjit::imm(1));

        // Continue inline only if callee returned cleanly to nextIp with active status.
        cc.cmp(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStatus)), asmjit::imm(asEXECUTION_ACTIVE));
        cc.jne(exitLabel);
        asmjit::x86::Gp retIp = cc.new_gp_ptr("t2_dj_rip");
        cc.mov(retIp, RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)));
        cc.cmp(retIp, nextIpReg);
        cc.jne(exitLabel);

        ReloadVmState();
        cc.jmp(doneLabel);
    }

    struct InlineEvParam {
        short slot = 0;
        bool writes = false;
        asmjit::x86::Gp rawReg;
    };

    struct InlineCalleePlan {
        FunctionAnalysis ca;
        asDWORD* cbc = nullptr;
        std::vector<InlineEvParam> evParams;
        std::unordered_map<std::size_t, short> evSlotByInst;
        std::unordered_map<std::size_t, asCScriptFunction*> nestedTargetByInst;
        std::unordered_set<short> freedEvParamSlots;
        std::unordered_map<std::size_t, asPWORD> freeObjTypeByInst;
        bool expectedThisNonNull = false;
        bool noCallerStackEscape = false;
    };

    bool AnalyzeInlineCallee(asCScriptFunction* callee, int depth, asCObjectType* expectedThisType,
                             InlineCalleePlan& outPlan) const {
        outPlan = InlineCalleePlan{};
        if (!config.inlineSmallCallees || hooks == nullptr || hooks->registerInlineDep == nullptr) {
            return false;
        }
        if (callee == nullptr || callee == func || callee->funcType != asFUNC_SCRIPT || callee->scriptData == nullptr) {
            return false;
        }
        if (callee->scriptData->tryCatchInfo.GetLength() != 0 || callee->DoesReturnOnStack()) {
            return false;
        }
        const bool canInlineEvHandle = config.entVars.IsValid() && config.entVars.inlineRefcount && depth == 0;
        for (asUINT n = 0; n < callee->scriptData->variables.GetLength(); ++n) {
            const asSScriptVariable* var = callee->scriptData->variables[n];
            if (var == nullptr) {
                continue;
            }
            if (var->onHeap && (var->type.IsObject() || var->type.IsFuncdef())) {
                return false;
            }
            if (var->type.IsFuncdef()) {
                return false;
            }
            if (var->type.IsObjectHandle()) {
                const asITypeInfo* ti = var->type.GetTypeInfo();
                if (canInlineEvHandle && var->stackOffset < 0 && ti != nullptr &&
                    std::string(ti->GetName()) == config.entVars.typeName) {
                    outPlan.freedEvParamSlots.insert(static_cast<short>(var->stackOffset));
                    continue;
                }
                return false;
            }
            if (var->type.IsObject()) {
                const asITypeInfo* ti = var->type.GetTypeInfo();
                if (ti == nullptr || (ti->GetFlags() & asOBJ_POD) == 0) {
                    return false;
                }
            }
        }
        outPlan.expectedThisNonNull = (expectedThisType != nullptr);
        outPlan.noCallerStackEscape = true;
        for (asUINT p = 0; p < callee->parameterTypes.GetLength(); ++p) {
            if (callee->parameterTypes[p].IsReference()) {
                if (depth > 0) {
                    return false;
                }
                outPlan.noCallerStackEscape = false;
            }
        }
        asUINT cbcLen = 0;
        asDWORD* cbc = callee->GetByteCode(&cbcLen);
        if (cbc == nullptr || cbcLen == 0) {
            return false;
        }
        const std::size_t maxInsts = (depth == 0) ? 80u : 48u;
        if (!AnalyzeBytecode(callee, config, outPlan.ca) || outPlan.ca.insts.empty() ||
            outPlan.ca.insts.size() > maxInsts || outPlan.ca.hasTryCatch || outPlan.ca.hasBackedges) {
            return false;
        }
        outPlan.cbc = cbc;

        std::unordered_set<short> writtenSlots;
        for (const auto& ci : outPlan.ca.insts) {
            const asDWORD* cip = cbc + ci.wordOffset;
            switch (ci.opcode) {
            case asBC_SetV1:
            case asBC_SetV2:
            case asBC_SetV4:
            case asBC_ClrVPtr:
            case asBC_CpyVtoV4:
            case asBC_CpyRtoV4:
            case asBC_CpyGtoV4:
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
            case asBC_IncVi:
            case asBC_DecVi:
            case asBC_NEGi:
            case asBC_BNOT:
            case asBC_BAND:
            case asBC_BOR:
            case asBC_BXOR:
            case asBC_BSLL:
            case asBC_BSRL:
            case asBC_BSRA:
            case asBC_ADDf:
            case asBC_SUBf:
            case asBC_MULf:
            case asBC_DIVf:
            case asBC_ADDIf:
            case asBC_SUBIf:
            case asBC_MULIf:
            case asBC_NEGf:
            case asBC_iTOf:
            case asBC_fTOi:
            case asBC_sbTOi:
            case asBC_swTOi:
            case asBC_ubTOi:
            case asBC_iTOb:
            case asBC_uwTOi:
            case asBC_iTOw:
            case asBC_RDR1:
            case asBC_RDR2:
            case asBC_RDR4:
            case asBC_INCi:
            case asBC_DECi:
                writtenSlots.insert(ReadBcSWordArg0(cip));
                if constexpr (kPtrWords == 2) {
                    writtenSlots.insert(static_cast<short>(ReadBcSWordArg0(cip) - 1));
                }
                break;
            default:
                break;
            }
        }

        auto findPrevPushedPtrSlot = [&](std::size_t idx, short& outSlot) -> bool {
            std::size_t back = idx;
            while (back > 0) {
                --back;
                const auto& pi = outPlan.ca.insts[back];
                if (pi.isJumpTarget || pi.hasJitEntry) {
                    return false;
                }
                if (pi.opcode == asBC_ChkNullV || pi.opcode == asBC_ChkNullS || pi.opcode == asBC_ChkRefS ||
                    pi.opcode == asBC_CHKREF || pi.opcode == asBC_LABEL || pi.opcode == asBC_Block ||
                    pi.opcode == asBC_LINE || pi.opcode == asBC_SUSPEND || pi.opcode == asBC_ObjInfo ||
                    pi.opcode == asBC_VarDecl) {
                    continue;
                }
                if (pi.opcode == asBC_PshVPtr) {
                    outSlot = ReadBcSWordArg0(cbc + pi.wordOffset);
                    return true;
                }
                return false;
            }
            return false;
        };

        std::vector<VStackItem> simStack;
        auto popSim = [&](std::size_t n) {
            if (simStack.size() >= n) {
                simStack.resize(simStack.size() - n);
            } else {
                simStack.clear();
            }
        };
        auto isPotentiallyThrowing = [](asEBCInstr op) noexcept {
            switch (op) {
            case asBC_DIVi:
            case asBC_MODi:
            case asBC_DIVu:
            case asBC_MODu:
            case asBC_ADDSi:
            case asBC_RDSPtr:
            case asBC_CHKREF:
            case asBC_ChkNullS:
            case asBC_ChkRefS:
                return true;
            default:
                return false;
            }
        };
        bool sawPotentialThrow = false;
        std::vector<std::pair<std::size_t, short>> deferredNullChecks;

        for (std::size_t k = 0; k < outPlan.ca.insts.size(); ++k) {
            const auto& ci = outPlan.ca.insts[k];
            const asDWORD* cip = cbc + ci.wordOffset;
            if (ci.isJumpTarget || ci.hasJitEntry) {
                simStack.clear();
            }
            if (ci.opcode == asBC_PSF) {
                simStack.push_back({VStackKind::PSF, ReadBcSWordArg0(cip), 0, 0});
                continue;
            }
            if (ci.opcode == asBC_VAR) {
                simStack.push_back({VStackKind::VAR, ReadBcSWordArg0(cip), 0, 0});
                continue;
            }
            if (ci.opcode == asBC_PshVPtr) {
                simStack.push_back({VStackKind::PshVPtr, ReadBcSWordArg0(cip), 0, 0});
                continue;
            }
            if (ci.opcode == asBC_PshV4) {
                simStack.push_back({VStackKind::PshV4, ReadBcSWordArg0(cip), 0, 0});
                continue;
            }
            if (ci.opcode == asBC_PshC4) {
                simStack.push_back({VStackKind::PshC4, 0, ReadBcDWordArg(cip, 1), 0});
                continue;
            }
            if (ci.opcode == asBC_PshNull) {
                simStack.push_back({VStackKind::PshNull, 0, 0, 0});
                continue;
            }
            if (ci.opcode == asBC_PshRPtr) {
                simStack.push_back({VStackKind::PshRPtr, 0, 0, 0});
                continue;
            }
            if (ci.opcode == asBC_PshGPtr) {
                simStack.push_back({VStackKind::PshGPtr, 0, 0, ReadBcPtrArg(cip, 1)});
                continue;
            }
            if (ci.opcode == asBC_PGA) {
                simStack.push_back({VStackKind::PGA, 0, 0, ReadBcPtrArg(cip, 1)});
                continue;
            }
            if (ci.opcode == asBC_PopPtr || ci.opcode == asBC_PopRPtr) {
                popSim(1);
                continue;
            }
            if (ci.opcode == asBC_GETREF) {
                const int byteOff = static_cast<int>(ReadBcWordArg0(cip)) * static_cast<int>(kWordBytes);
                const int idx = FindStackIndexAtByteOffset(simStack, byteOff);
                if (idx >= 0 && simStack[static_cast<std::size_t>(idx)].kind == VStackKind::VAR) {
                    simStack[static_cast<std::size_t>(idx)].kind = VStackKind::PSF;
                } else {
                    simStack.clear();
                }
                continue;
            }
            if (ci.opcode == asBC_GETOBJREF) {
                const int byteOff = static_cast<int>(ReadBcWordArg0(cip)) * static_cast<int>(kWordBytes);
                const int idx = FindStackIndexAtByteOffset(simStack, byteOff);
                if (idx >= 0 && simStack[static_cast<std::size_t>(idx)].kind == VStackKind::VAR) {
                    simStack[static_cast<std::size_t>(idx)].kind = VStackKind::PshVPtr;
                } else {
                    simStack.clear();
                }
                continue;
            }
            if (ci.opcode == asBC_ChkNullV) {
                const short slot = ReadBcSWordArg0(cip);
                if (slot != 0 || !outPlan.expectedThisNonNull) {
                    deferredNullChecks.emplace_back(k, slot);
                }
                continue;
            }
            if (ci.opcode == asBC_ChkNullS || ci.opcode == asBC_ChkRefS || ci.opcode == asBC_CHKREF) {
                sawPotentialThrow = true;
                continue;
            }
            if (ci.opcode == asBC_COPY) {
                const bool stackToStack = simStack.size() >= 2 &&
                                          simStack[simStack.size() - 1].kind == VStackKind::PSF &&
                                          simStack[simStack.size() - 2].kind == VStackKind::PSF;
                if (!stackToStack) {
                    sawPotentialThrow = true;
                }
                simStack.clear();
                continue;
            }
            if (ci.opcode == asBC_FREE) {
                if (depth != 0 || sawPotentialThrow) {
                    return false;
                }
                const short varOff = ReadBcSWordArg0(cip);
                const asPWORD objTypePtr = ReadBcPtrArg(cip, 1);
                const auto* oti = reinterpret_cast<const asITypeInfo*>(objTypePtr);
                if (outPlan.freedEvParamSlots.count(varOff) == 0 || oti == nullptr ||
                    std::string(oti->GetName()) != config.entVars.typeName) {
                    return false;
                }
                outPlan.freeObjTypeByInst[k] = objTypePtr;
                simStack.clear();
                continue;
            }
            if (IsInlineSafeOpcode(ci.opcode)) {
                if (isPotentiallyThrowing(ci.opcode)) {
                    sawPotentialThrow = true;
                }
                simStack.clear();
                continue;
            }
            if (depth > 0) {
                return false;
            }
            if (ci.opcode == asBC_CALLSYS) {
                const asDWORD fid = ReadBcDWordArg(cip, 1);
                asCScriptFunction* cf = (engine != nullptr && fid < engine->scriptFunctions.GetLength())
                                            ? engine->scriptFunctions[fid]
                                            : nullptr;
                if (cf == nullptr) {
                    return false;
                }
                const VecOpKind vk = ClassifyVec3(cf);
                if (vk != VecOpKind::None) {
                    switch (vk) {
                    case VecOpKind::ZeroInit:
                    case VecOpKind::InitXYZ:
                    case VecOpKind::Add:
                    case VecOpKind::Sub:
                    case VecOpKind::Mul:
                    case VecOpKind::MulR:
                    case VecOpKind::Div:
                    case VecOpKind::Neg:
                    case VecOpKind::Eq:
                    case VecOpKind::Length:
                    case VecOpKind::Length2D:
                    case VecOpKind::Dot:
                    case VecOpKind::Normalize:
                        simStack.clear();
                        continue;
                    default:
                        return false;
                    }
                }
                MathIntrinsicKind mk{};
                if (ClassifyMath(cf, mk)) {
                    if (mk == MathIntrinsicKind::FabsF32 || mk == MathIntrinsicKind::SqrtClampZeroF32 ||
                        (useSse41 && (mk == MathIntrinsicKind::FloorF32 || mk == MathIntrinsicKind::CeilF32))) {
                        simStack.clear();
                        continue;
                    }
                    return false;
                }
                const EvCallInfo ev = ClassifyEntVars(cf);
                if (ev.kind == EvOpKind::FloatGet || ev.kind == EvOpKind::FloatSet || ev.kind == EvOpKind::IntGet ||
                    ev.kind == EvOpKind::IntSet || ev.kind == EvOpKind::VecGet || ev.kind == EvOpKind::VecSet) {
                    const int recvIdx = FindStackIndexAtByteOffset(simStack, 0);
                    short evSlot = 0;
                    if (recvIdx >= 0 && simStack[static_cast<std::size_t>(recvIdx)].kind == VStackKind::PshVPtr) {
                        evSlot = simStack[static_cast<std::size_t>(recvIdx)].slot;
                    } else if (!findPrevPushedPtrSlot(k, evSlot)) {
                        return false;
                    }
                    if (evSlot >= 0 || writtenSlots.count(evSlot) != 0) {
                        return false;
                    }
                    if constexpr (kPtrWords == 2) {
                        if (writtenSlots.count(static_cast<short>(evSlot - 1)) != 0) {
                            return false;
                        }
                    }
                    const bool writes =
                        (ev.kind == EvOpKind::FloatSet || ev.kind == EvOpKind::IntSet || ev.kind == EvOpKind::VecSet);
                    bool found = false;
                    for (auto& ep : outPlan.evParams) {
                        if (ep.slot == evSlot) {
                            ep.writes = ep.writes || writes;
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        outPlan.evParams.push_back(InlineEvParam{evSlot, writes, {}});
                    }
                    outPlan.evSlotByInst[k] = evSlot;
                    simStack.clear();
                    continue;
                }
                return false;
            }
            if (ci.opcode == asBC_CALL) {
                const asDWORD fid = ReadBcDWordArg(cip, 1);
                asCScriptFunction* nested = (engine != nullptr && fid < engine->scriptFunctions.GetLength())
                                                ? engine->scriptFunctions[fid]
                                                : nullptr;
                InlineCalleePlan np;
                if (!AnalyzeInlineCallee(nested, depth + 1, nullptr, np) || !np.evParams.empty() ||
                    !np.nestedTargetByInst.empty()) {
                    return false;
                }
                outPlan.nestedTargetByInst[k] = nested;
                simStack.clear();
                continue;
            }
            if (ci.opcode == asBC_CALLINTF && expectedThisType != nullptr) {
                const int recvIdx = FindStackIndexAtByteOffset(simStack, 0);
                short recvSlot = 0;
                const bool gotRecv =
                    (recvIdx >= 0 && simStack[static_cast<std::size_t>(recvIdx)].kind == VStackKind::PshVPtr)
                        ? ((recvSlot = simStack[static_cast<std::size_t>(recvIdx)].slot), true)
                        : findPrevPushedPtrSlot(k, recvSlot);
                if (!gotRecv || recvSlot != 0 || writtenSlots.count(0) != 0) {
                    return false;
                }
                const asDWORD fid = ReadBcDWordArg(cip, 1);
                asCScriptFunction* intf = (engine != nullptr && fid < engine->scriptFunctions.GetLength())
                                              ? engine->scriptFunctions[fid]
                                              : nullptr;
                if (intf == nullptr || (intf->funcType != asFUNC_VIRTUAL && intf->funcType != asFUNC_SCRIPT) ||
                    intf->objectType == nullptr || intf->vfTableIdx < 0) {
                    return false;
                }
                const asUINT vidx = static_cast<asUINT>(intf->vfTableIdx);
                if (vidx >= expectedThisType->virtualFunctionTable.GetLength()) {
                    return false;
                }
                asCScriptFunction* nested = expectedThisType->virtualFunctionTable[vidx];
                InlineCalleePlan np;
                if (!AnalyzeInlineCallee(nested, depth + 1, expectedThisType, np) || !np.evParams.empty() ||
                    !np.nestedTargetByInst.empty()) {
                    return false;
                }
                outPlan.nestedTargetByInst[k] = nested;
                simStack.clear();
                continue;
            }
            return false;
        }
        if (!outPlan.freeObjTypeByInst.empty()) {
            std::size_t firstFreeInst = outPlan.ca.insts.size();
            for (const auto& fk : outPlan.freeObjTypeByInst) {
                firstFreeInst = std::min(firstFreeInst, fk.first);
            }
            for (const auto& nc : deferredNullChecks) {
                if (nc.first >= firstFreeInst) {
                    continue;
                }
                const bool provenNonNull = std::any_of(outPlan.evParams.begin(), outPlan.evParams.end(),
                                                       [&nc](const InlineEvParam& ep) { return ep.slot == nc.second; });
                if (!provenNonNull) {
                    return false;
                }
            }
        }
        return true;
    }

    void EmitInlinedBody(const InlineCalleePlan& plan, asCScriptFunction* callee, const asDWORD* callerIp, int depth,
                         asmjit::x86::Gp outerSavedFp = {}, asmjit::x86::Gp outerSavedSp = {},
                         asmjit::x86::Gp knownThisReg = {}, bool skipThisOnStack = false,
                         const std::vector<VStackItem>* directArgItems = nullptr,
                         const std::unordered_map<short, std::int32_t>* seedConstInt32 = nullptr) {
        const auto& ca = plan.ca;
        const asDWORD* cbc = plan.cbc;
        const bool hasObj = (callee->objectType != nullptr);
        const int argWords = callee->GetSpaceNeededForArguments() + (hasObj ? kPtrWords : 0) +
                             (callee->DoesReturnOnStack() ? kPtrWords : 0);
        const int varWords = static_cast<int>(callee->scriptData->variableSpace);
        const int totalWords = std::max(1, argWords + varWords);
        const std::uint32_t frameBytes = static_cast<std::uint32_t>((totalWords * 4 + 15) & ~15);
        const std::int32_t fpOffBytes = varWords * 4;

        std::unordered_set<short> inlTainted;
        std::unordered_map<short, int> inlIntUses;
        std::unordered_map<short, int> inlFloatUses;
        std::unordered_map<short, asmjit::x86::Gp> inlIntRegs;
        std::unordered_map<short, asmjit::x86::Vec> inlFloatRegs;
        auto taintPtrSlot = [&](short s) {
            inlTainted.insert(s);
            if constexpr (kPtrBytes == 8) {
                inlTainted.insert(static_cast<short>(s - 1));
            }
        };
        if (hasObj) {
            taintPtrSlot(0);
        }
        for (const auto& ep : plan.evParams) {
            taintPtrSlot(ep.slot);
        }
        bool canPinInl = (depth == 0 && plan.nestedTargetByInst.empty());
        if (canPinInl) {
            for (const auto& ci : ca.insts) {
                if (ci.opcode == asBC_GETREF || ci.opcode == asBC_GETOBJREF || ci.opcode == asBC_LDV ||
                    ci.opcode == asBC_PSF || ci.opcode == asBC_VAR) {
                    canPinInl = false;
                    break;
                }
            }
        }
        if (canPinInl) {
            for (const auto& ci : ca.insts) {
                const asDWORD* cip = cbc + ci.wordOffset;
                switch (ci.opcode) {
                case asBC_LoadVObjR: {
                    const short off = ReadBcSWordArg0(cip);
                    const short byteOff = ReadBcSWordArg1(cip);
                    inlTainted.insert(off);
                    inlTainted.insert(static_cast<short>(off - 1));
                    inlTainted.insert(static_cast<short>(off - 2));
                    if (byteOff >= 12) {
                        inlTainted.insert(static_cast<short>(off - (byteOff / 4)));
                    }
                    break;
                }
                case asBC_PshVPtr:
                case asBC_LoadRObjR:
                case asBC_ChkNullV:
                case asBC_FREE:
                case asBC_RefCpyV:
                case asBC_ClrVPtr:
                    taintPtrSlot(ReadBcSWordArg0(cip));
                    break;
                case asBC_CmpPtr:
                    taintPtrSlot(ReadBcSWordArg0(cip));
                    taintPtrSlot(ReadBcSWordArg1(cip));
                    break;
                case asBC_RDR1:
                case asBC_RDR2:
                case asBC_WRTV1:
                case asBC_WRTV2:
                case asBC_sbTOi:
                case asBC_swTOi:
                case asBC_ubTOi:
                case asBC_uwTOi:
                case asBC_iTOb:
                case asBC_iTOw:
                case asBC_iTOf:
                case asBC_fTOi:
                case asBC_NOT:
                case asBC_SetV1:
                case asBC_SetV2:
                case asBC_CpyGtoV4:
                case asBC_CpyVtoG4:
                case asBC_LdGRdR4:
                    inlTainted.insert(ReadBcSWordArg0(cip));
                    break;
                case asBC_ADDf:
                case asBC_SUBf:
                case asBC_MULf:
                case asBC_DIVf:
                    inlFloatUses[ReadBcSWordArg0(cip)] += 2;
                    inlFloatUses[ReadBcSWordArg1(cip)] += 1;
                    inlFloatUses[ReadBcSWordArg2(cip)] += 1;
                    break;
                case asBC_ADDIf:
                case asBC_SUBIf:
                case asBC_MULIf:
                    inlFloatUses[ReadBcSWordArg0(cip)] += 2;
                    inlFloatUses[ReadBcSWordArg1(cip)] += 1;
                    break;
                case asBC_CMPf:
                    inlFloatUses[ReadBcSWordArg0(cip)] += 1;
                    inlFloatUses[ReadBcSWordArg1(cip)] += 1;
                    break;
                case asBC_CMPIf:
                case asBC_NEGf:
                    inlFloatUses[ReadBcSWordArg0(cip)] += 1;
                    break;
                case asBC_ADDi:
                case asBC_SUBi:
                case asBC_MULi:
                case asBC_DIVi:
                case asBC_MODi:
                case asBC_DIVu:
                case asBC_MODu:
                case asBC_BAND:
                case asBC_BOR:
                case asBC_BXOR:
                case asBC_BSLL:
                case asBC_BSRL:
                case asBC_BSRA:
                    inlIntUses[ReadBcSWordArg0(cip)] += 2;
                    inlIntUses[ReadBcSWordArg1(cip)] += 1;
                    inlIntUses[ReadBcSWordArg2(cip)] += 1;
                    break;
                case asBC_ADDIi:
                case asBC_SUBIi:
                case asBC_MULIi:
                    inlIntUses[ReadBcSWordArg0(cip)] += 2;
                    inlIntUses[ReadBcSWordArg1(cip)] += 1;
                    break;
                case asBC_CMPi:
                case asBC_CMPu:
                    inlIntUses[ReadBcSWordArg0(cip)] += 1;
                    inlIntUses[ReadBcSWordArg1(cip)] += 1;
                    break;
                case asBC_CMPIi:
                case asBC_CMPIu:
                case asBC_IncVi:
                case asBC_DecVi:
                case asBC_NEGi:
                case asBC_BNOT:
                    inlIntUses[ReadBcSWordArg0(cip)] += 1;
                    break;
                case asBC_CpyVtoV4:
                case asBC_CpyVtoR4:
                case asBC_CpyRtoV4:
                case asBC_SetV4:
                case asBC_RDR4:
                case asBC_WRTV4:
                case asBC_PshV4:
                    break;
                default:
                    break;
                }
            }
            std::vector<std::pair<short, int>> fCands;
            for (const auto& kv : inlFloatUses) {
                if (inlTainted.count(kv.first) == 0 && inlIntUses.count(kv.first) == 0) {
                    fCands.push_back(kv);
                }
            }
            std::sort(fCands.begin(), fCands.end(), [](const auto& a, const auto& b) {
                return a.second != b.second ? a.second > b.second : a.first < b.first;
            });
            for (std::size_t idx = 0; idx < std::min<std::size_t>(8, fCands.size()); ++idx) {
                inlFloatRegs[fCands[idx].first] = cc.new_xmm("inl_fr");
            }
            std::vector<std::pair<short, int>> iCands;
            for (const auto& kv : inlIntUses) {
                if (inlTainted.count(kv.first) == 0 && inlFloatUses.count(kv.first) == 0) {
                    iCands.push_back(kv);
                }
            }
            std::sort(iCands.begin(), iCands.end(), [](const auto& a, const auto& b) {
                return a.second != b.second ? a.second > b.second : a.first < b.first;
            });
            for (std::size_t idx = 0; idx < std::min<std::size_t>(6, iCands.size()); ++idx) {
                inlIntRegs[iCands[idx].first] = cc.new_gp32("inl_ir");
            }
        }

        const bool useKnownThis = hasObj && knownThisReg.is_valid();
        const bool useDirectArgs = (useKnownThis && directArgItems != nullptr);
        auto isFusedPshVPtrAddSiPop = [&](std::size_t idx) -> std::size_t {
            std::size_t scan = idx + 1;
            std::int64_t totalOff = 0;
            std::size_t addSiCount = 0;
            while (scan < ca.insts.size() && !ca.insts[scan].isJumpTarget && ca.insts[scan].opcode == asBC_ADDSi) {
                const std::int32_t off = static_cast<std::int32_t>(ReadBcSWordArg0(cbc + ca.insts[scan].wordOffset));
                if (off < 0 || totalOff + off > INT32_MAX) {
                    return 0;
                }
                totalOff += off;
                ++addSiCount;
                ++scan;
            }
            if (addSiCount >= 1 && scan < ca.insts.size() && !ca.insts[scan].isJumpTarget &&
                ca.insts[scan].opcode == asBC_PopRPtr) {
                return scan;
            }
            return 0;
        };
        bool needSlot0Mem = !useKnownThis || ca.hasCallsOrAllocs;
        if (!needSlot0Mem) {
            for (std::size_t ciIdx = 0; ciIdx < ca.insts.size(); ++ciIdx) {
                const auto& ci = ca.insts[ciIdx];
                if (ci.opcode == asBC_LoadThisR || ci.opcode == asBC_ChkNullV || ci.opcode == asBC_JitEntry ||
                    ci.opcode == asBC_SUSPEND || ci.opcode == asBC_RET || ci.opcode == asBC_LABEL ||
                    ci.opcode == asBC_Block || ci.opcode == asBC_ObjInfo || ci.opcode == asBC_VarDecl ||
                    ci.opcode == asBC_LINE) {
                    continue;
                }
                const asDWORD* cip = cbc + ci.wordOffset;
                if (ci.opcode == asBC_PshVPtr && ReadBcSWordArg0(cip) == 0) {
                    const std::size_t endIdx = isFusedPshVPtrAddSiPop(ciIdx);
                    if (endIdx != 0) {
                        ciIdx = endIdx;
                        continue;
                    }
                }
                if (ci.opcode == asBC_PshVPtr || ci.opcode == asBC_LoadRObjR || ci.opcode == asBC_LoadVObjR ||
                    ci.opcode == asBC_LDV || ci.opcode == asBC_PSF || ci.opcode == asBC_VAR || ci.opcode == asBC_FREE ||
                    ci.opcode == asBC_RefCpyV || ci.opcode == asBC_CmpPtr) {
                    if (ReadBcSWordArg0(cip) == 0 || (ci.opcode == asBC_CmpPtr && ReadBcSWordArg1(cip) == 0)) {
                        needSlot0Mem = true;
                        break;
                    }
                    if constexpr (kPtrBytes == 8) {
                        if (ReadBcSWordArg0(cip) == -1 || (ci.opcode == asBC_CmpPtr && ReadBcSWordArg1(cip) == -1)) {
                            needSlot0Mem = true;
                            break;
                        }
                    }
                } else if (ci.opcode == asBC_GETOBJREF || ci.opcode == asBC_GETREF || ci.opcode == asBC_ClrVPtr ||
                           ci.opcode == asBC_LOADOBJ || ci.opcode == asBC_STOREOBJ) {
                    needSlot0Mem = true;
                    break;
                }
            }
        }

        auto isInlPinned = [&](short slot) -> bool {
            return inlIntRegs.count(slot) != 0 || inlFloatRegs.count(slot) != 0;
        };
        bool skipInlFrame = (!needSlot0Mem && useDirectArgs && depth == 0 && !ca.hasCallsOrAllocs);
        if (skipInlFrame) {
            for (std::size_t ciIdx = 0; ciIdx < ca.insts.size() && skipInlFrame; ++ciIdx) {
                const auto& ci = ca.insts[ciIdx];
                const asDWORD* cip = cbc + ci.wordOffset;
                switch (ci.opcode) {
                case asBC_JitEntry:
                case asBC_SUSPEND:
                case asBC_RET:
                case asBC_LABEL:
                case asBC_Block:
                case asBC_ObjInfo:
                case asBC_VarDecl:
                case asBC_LINE:
                case asBC_ClrHi:
                case asBC_JMP:
                case asBC_JZ:
                case asBC_JNZ:
                case asBC_JS:
                case asBC_JNS:
                case asBC_JP:
                case asBC_JNP:
                case asBC_JLowZ:
                case asBC_JLowNZ:
                case asBC_TZ:
                case asBC_TNZ:
                case asBC_TS:
                case asBC_TNS:
                case asBC_TP:
                case asBC_TNP:
                case asBC_LoadThisR:
                    break;
                case asBC_ChkNullV:
                    if (ReadBcSWordArg0(cip) != 0) {
                        skipInlFrame = false;
                    }
                    break;
                case asBC_PshVPtr: {
                    const std::size_t endIdx = (ReadBcSWordArg0(cip) == 0) ? isFusedPshVPtrAddSiPop(ciIdx) : 0;
                    if (endIdx != 0) {
                        ciIdx = endIdx;
                    } else {
                        skipInlFrame = false;
                    }
                    break;
                }
                case asBC_RDR4:
                case asBC_WRTV4:
                case asBC_SetV4:
                case asBC_CpyVtoR4:
                case asBC_CpyRtoV4:
                case asBC_NEGf:
                case asBC_CMPIf:
                case asBC_IncVi:
                case asBC_DecVi:
                case asBC_NEGi:
                case asBC_BNOT:
                case asBC_CMPIi:
                case asBC_CMPIu:
                    if (!isInlPinned(ReadBcSWordArg0(cip))) {
                        skipInlFrame = false;
                    }
                    break;
                case asBC_CpyVtoV4:
                case asBC_ADDIf:
                case asBC_SUBIf:
                case asBC_MULIf:
                case asBC_CMPf:
                case asBC_ADDIi:
                case asBC_SUBIi:
                case asBC_MULIi:
                case asBC_CMPi:
                case asBC_CMPu:
                    if (!isInlPinned(ReadBcSWordArg0(cip)) || !isInlPinned(ReadBcSWordArg1(cip))) {
                        skipInlFrame = false;
                    }
                    break;
                case asBC_ADDf:
                case asBC_SUBf:
                case asBC_MULf:
                case asBC_DIVf:
                case asBC_ADDi:
                case asBC_SUBi:
                case asBC_MULi:
                case asBC_DIVi:
                case asBC_MODi:
                case asBC_DIVu:
                case asBC_MODu:
                case asBC_BAND:
                case asBC_BOR:
                case asBC_BXOR:
                case asBC_BSLL:
                case asBC_BSRL:
                case asBC_BSRA:
                    if (!isInlPinned(ReadBcSWordArg0(cip)) || !isInlPinned(ReadBcSWordArg1(cip)) ||
                        !isInlPinned(ReadBcSWordArg2(cip))) {
                        skipInlFrame = false;
                    }
                    break;
                default:
                    skipInlFrame = false;
                    break;
                }
            }
        }

        const int frameIdx = (depth == 0) ? 0 : 1;
        asmjit::x86::Gp savedFp;
        asmjit::x86::Gp savedSp;
        asmjit::x86::Gp inlBase;
        asmjit::x86::Gp inlFp;
        if (!skipInlFrame) {
            if (frameBytes > sharedInlFrameBytes[frameIdx]) {
                sharedInlFrame[frameIdx] = cc.new_stack(frameBytes, 16, depth == 0 ? "inl_frame" : "inl_frame2");
                sharedInlFrameBytes[frameIdx] = frameBytes;
            }
            asmjit::x86::Mem buf = sharedInlFrame[frameIdx];
            savedFp = cc.new_gp_ptr(depth == 0 ? "inl_sfp" : "inl2_sfp");
            savedSp = cc.new_gp_ptr(depth == 0 ? "inl_ssp" : "inl2_ssp");
            inlBase = cc.new_gp_ptr(depth == 0 ? "inl_base" : "inl2_base");
            inlFp = cc.new_gp_ptr(depth == 0 ? "inl_fp" : "inl2_fp");
            cc.mov(savedFp, fpPtr);
            cc.mov(savedSp, spPtr);
            cc.lea(inlBase, buf);
            cc.lea(inlFp, asmjit::x86::ptr(inlBase, fpOffBytes));
        }
        const asmjit::x86::Gp throwFp = (depth == 0) ? (skipInlFrame ? fpPtr : savedFp) : outerSavedFp;
        const asmjit::x86::Gp throwSp = (depth == 0) ? (skipInlFrame ? spPtr : savedSp) : outerSavedSp;

        asmjit::x86::Gp inlThisReg;
        bool hasInlThisReg = false;
        const bool inlThisNonNull = useKnownThis || plan.expectedThisNonNull;
        int startWord = 0;
        if (useKnownThis) {
            inlThisReg = knownThisReg;
            hasInlThisReg = true;
            if (needSlot0Mem) {
                cc.mov(asmjit::x86::ptr(inlFp, 0, static_cast<std::uint32_t>(kPtrBytes)), inlThisReg);
            }
            startWord = kPtrWords;
        }
        std::unordered_map<short, std::int32_t> inlConstInt32;
        if (seedConstInt32 != nullptr) {
            inlConstInt32 = *seedConstInt32;
        }
        if (useDirectArgs) {
            const std::size_t nArgs = directArgItems->size();
            for (std::size_t a = 0; a < nArgs; ++a) {
                const VStackItem& it = (*directArgItems)[nArgs - 1 - a];
                const short dstSlot = static_cast<short>(-(kPtrWords + static_cast<int>(a)));
                if (it.kind == VStackKind::PshC4) {
                    inlConstInt32[dstSlot] = static_cast<std::int32_t>(it.imm32);
                } else if (it.kind == VStackKind::PshV4) {
                    if (auto cit = bbConstInt32.find(it.slot); cit != bbConstInt32.end()) {
                        inlConstInt32[dstSlot] = static_cast<std::int32_t>(cit->second);
                    }
                }
                if (auto fit = inlFloatRegs.find(dstSlot); fit != inlFloatRegs.end()) {
                    LoadFloatItem(it, fit->second);
                } else if (auto iit = inlIntRegs.find(dstSlot); iit != inlIntRegs.end()) {
                    if (it.kind == VStackKind::PshC4) {
                        cc.mov(iit->second, asmjit::imm(it.imm32));
                    } else {
                        LoadAny32(iit->second, it.slot);
                    }
                } else if (it.kind == VStackKind::PshC4) {
                    cc.mov(asmjit::x86::dword_ptr(inlFp, (kPtrWords + static_cast<int>(a)) * 4), asmjit::imm(it.imm32));
                } else {
                    asmjit::x86::Gp tmp = cc.new_gp32("inl_darg");
                    LoadAny32(tmp, it.slot);
                    cc.mov(asmjit::x86::dword_ptr(inlFp, (kPtrWords + static_cast<int>(a)) * 4), tmp);
                }
            }
        } else {
            const int spReadBiasWords = (useKnownThis && skipThisOnStack) ? kPtrWords : 0;
            auto copyWord = [&](int wIdx) {
                asmjit::x86::Gp tmp = cc.new_gp32("inl_arg");
                cc.mov(tmp, SpSlot((wIdx - spReadBiasWords) * 4, 4));
                cc.mov(asmjit::x86::dword_ptr(inlFp, wIdx * 4), tmp);
                if constexpr (kPtrBytes == 4) {
                    if (wIdx == 0 && hasObj) {
                        inlThisReg = tmp;
                        hasInlThisReg = true;
                    }
                }
            };
            auto copyQword = [&](int wIdx) {
                if constexpr (kPtrBytes == 8) {
                    asmjit::x86::Gp tmp = cc.new_gp_ptr("inl_argq");
                    cc.mov(tmp, SpSlot((wIdx - spReadBiasWords) * 4, 8));
                    cc.mov(asmjit::x86::qword_ptr(inlFp, wIdx * 4), tmp);
                    if (wIdx == 0 && hasObj) {
                        inlThisReg = tmp;
                        hasInlThisReg = true;
                    }
                } else {
                    copyWord(wIdx);
                    copyWord(wIdx + 1);
                }
            };
            int w = startWord;
            if (w == 0 && hasObj && w + kPtrWords <= argWords) {
                if constexpr (kPtrBytes == 8) {
                    copyQword(w);
                } else {
                    copyWord(w);
                }
                w += kPtrWords;
            }
            if (callee->DoesReturnOnStack() && w + kPtrWords <= argWords) {
                if constexpr (kPtrBytes == 8) {
                    copyQword(w);
                } else {
                    copyWord(w);
                }
                w += kPtrWords;
            }
            for (asUINT pi = 0; pi < callee->parameterTypes.GetLength() && w < argWords; ++pi) {
                const asCDataType& pt = callee->parameterTypes[pi];
                const int pWords = pt.GetSizeOnStackDWords();
                const bool exactQword = (kPtrBytes == 8) && (pWords == 2) &&
                                        (pt.IsReference() || pt.IsObjectHandle() || pt.GetTokenType() == ttDouble ||
                                         pt.GetTokenType() == ttInt64 || pt.GetTokenType() == ttUInt64);
                if (exactQword && w + 2 <= argWords) {
                    copyQword(w);
                    w += 2;
                } else {
                    const int step = std::min(std::max(1, pWords), argWords - w);
                    for (int dw = 0; dw < step; ++dw) {
                        copyWord(w + dw);
                    }
                    w += step;
                }
            }
            while (w < argWords) {
                copyWord(w++);
            }
            const int popWords = argWords - spReadBiasWords;
            if (popWords > 0) {
                cc.add(spPtr, asmjit::imm(popWords * 4));
            }
            const short maxParamSlot =
                hasObj ? static_cast<short>(-static_cast<int>(kPtrWords)) : static_cast<short>(0);
            for (const auto& kv : inlIntRegs) {
                if (kv.first <= maxParamSlot) {
                    cc.mov(kv.second, asmjit::x86::dword_ptr(inlFp, -static_cast<std::int32_t>(kv.first) * 4));
                }
            }
            for (const auto& kv : inlFloatRegs) {
                if (kv.first <= maxParamSlot) {
                    cc.movss(kv.second, asmjit::x86::dword_ptr(inlFp, -static_cast<std::int32_t>(kv.first) * 4));
                }
            }
        }
        std::unordered_set<short> inlSkipZeroInit;
        {
            bool hasBranches = false;
            for (const auto& ci : ca.insts) {
                if (ci.opcode == asBC_JMP || IsBranchOpcode(ci.opcode)) {
                    hasBranches = true;
                    break;
                }
            }
            if (!hasBranches) {
                std::unordered_set<short> touched;
                auto markRead = [&](short s) {
                    if (s > 0) {
                        touched.insert(s);
                    }
                };
                auto markPureWrite = [&](short s) {
                    if (s > 0 && touched.count(s) == 0) {
                        touched.insert(s);
                        inlSkipZeroInit.insert(s);
                    }
                };
                for (const auto& ci : ca.insts) {
                    const asDWORD* cip = cbc + ci.wordOffset;
                    switch (ci.opcode) {
                    case asBC_SetV4:
                    case asBC_RDR4:
                    case asBC_CpyRtoV4:
                        markPureWrite(ReadBcSWordArg0(cip));
                        break;
                    case asBC_CpyVtoV4: {
                        const short d = ReadBcSWordArg0(cip);
                        const short s = ReadBcSWordArg1(cip);
                        markRead(s);
                        if (d != s) {
                            markPureWrite(d);
                        }
                        break;
                    }
                    case asBC_ADDIf:
                    case asBC_SUBIf:
                    case asBC_MULIf:
                    case asBC_ADDIi:
                    case asBC_SUBIi:
                    case asBC_MULIi: {
                        const short d = ReadBcSWordArg0(cip);
                        const short s1 = ReadBcSWordArg1(cip);
                        markRead(s1);
                        if (d != s1) {
                            markPureWrite(d);
                        }
                        break;
                    }
                    case asBC_ADDf:
                    case asBC_SUBf:
                    case asBC_MULf:
                    case asBC_DIVf:
                    case asBC_ADDi:
                    case asBC_SUBi:
                    case asBC_MULi:
                    case asBC_DIVi:
                    case asBC_MODi:
                    case asBC_DIVu:
                    case asBC_MODu:
                    case asBC_BAND:
                    case asBC_BOR:
                    case asBC_BXOR:
                    case asBC_BSLL:
                    case asBC_BSRL:
                    case asBC_BSRA: {
                        const short d = ReadBcSWordArg0(cip);
                        const short s1 = ReadBcSWordArg1(cip);
                        const short s2 = ReadBcSWordArg2(cip);
                        markRead(s1);
                        markRead(s2);
                        if (d != s1 && d != s2) {
                            markPureWrite(d);
                        }
                        break;
                    }
                    case asBC_WRTV4:
                    case asBC_CpyVtoR4:
                    case asBC_NEGf:
                    case asBC_CMPIf:
                    case asBC_IncVi:
                    case asBC_DecVi:
                    case asBC_NEGi:
                    case asBC_BNOT:
                    case asBC_CMPIi:
                    case asBC_CMPIu:
                        markRead(ReadBcSWordArg0(cip));
                        break;
                    case asBC_CMPf:
                    case asBC_CMPi:
                    case asBC_CMPu:
                        markRead(ReadBcSWordArg0(cip));
                        markRead(ReadBcSWordArg1(cip));
                        break;
                    default:
                        break;
                    }
                }
            }
        }
        for (const auto& kv : inlIntRegs) {
            if (kv.first > 0 && inlSkipZeroInit.count(kv.first) == 0) {
                cc.xor_(kv.second, kv.second);
            }
        }
        for (const auto& kv : inlFloatRegs) {
            if (kv.first > 0 && inlSkipZeroInit.count(kv.first) == 0) {
                cc.xorps(kv.second, kv.second);
            }
        }
        if (!skipInlFrame) {
            cc.mov(fpPtr, inlFp);
        }

        auto inlFpSlot = [&](short off, std::uint32_t sz) noexcept {
            return asmjit::x86::ptr(fpPtr, -static_cast<std::int32_t>(off) * static_cast<std::int32_t>(kWordBytes), sz);
        };
        auto loadInlInt = [&](const asmjit::x86::Gp& dst, short slot) {
            if (auto it = inlIntRegs.find(slot); it != inlIntRegs.end()) {
                cc.mov(dst, it->second);
            } else {
                cc.mov(dst, inlFpSlot(slot, 4));
            }
        };
        auto storeInlInt = [&](short slot, const asmjit::x86::Gp& src) {
            inlConstInt32.erase(slot);
            if (auto it = inlIntRegs.find(slot); it != inlIntRegs.end()) {
                cc.mov(it->second, src);
            } else {
                cc.mov(inlFpSlot(slot, 4), src);
            }
        };
        auto loadInlFloat = [&](const asmjit::x86::Vec& dst, short slot) {
            if (auto it = inlFloatRegs.find(slot); it != inlFloatRegs.end()) {
                cc.movaps(dst, it->second);
            } else {
                cc.movss(dst, inlFpSlot(slot, 4));
            }
        };
        auto storeInlFloat = [&](short slot, const asmjit::x86::Vec& src) {
            inlConstInt32.erase(slot);
            if (auto it = inlFloatRegs.find(slot); it != inlFloatRegs.end()) {
                cc.movaps(it->second, src);
            } else {
                cc.movss(inlFpSlot(slot, 4), src);
            }
        };
        auto loadInlAny32 = [&](const asmjit::x86::Gp& dst, short slot) {
            if (auto it = inlIntRegs.find(slot); it != inlIntRegs.end()) {
                cc.mov(dst, it->second);
            } else if (auto fit = inlFloatRegs.find(slot); fit != inlFloatRegs.end()) {
                cc.movd(dst, fit->second);
            } else {
                cc.mov(dst, inlFpSlot(slot, 4));
            }
        };
        auto storeInlAny32 = [&](short slot, const asmjit::x86::Gp& src) {
            inlConstInt32.erase(slot);
            if (auto it = inlIntRegs.find(slot); it != inlIntRegs.end()) {
                cc.mov(it->second, src);
            } else if (auto fit = inlFloatRegs.find(slot); fit != inlFloatRegs.end()) {
                cc.movd(fit->second, src);
            } else {
                cc.mov(inlFpSlot(slot, 4), src);
            }
        };

        std::vector<asmjit::Label> cLabels(ca.insts.size());
        for (std::size_t k = 0; k < ca.insts.size(); ++k) {
            cLabels[k] = cc.new_label();
        }
        asmjit::Label inlineDone = cc.new_label();
        auto cLabelForWord = [&](std::size_t wo) -> asmjit::Label {
            const auto it = ca.wordOffsetToInst.find(wo);
            return (it != ca.wordOffsetToInst.end()) ? cLabels[it->second] : inlineDone;
        };

        using FailHelperFn = asDWORD (*)(asSVMRegisters*, asDWORD*);
        std::unordered_map<std::uintptr_t, asmjit::Label> failStubLabels;
        auto emitFailThrow = [&](FailHelperFn helperFn) {
            const auto key = reinterpret_cast<std::uintptr_t>(helperFn);
            auto it = failStubLabels.find(key);
            if (it == failStubLabels.end()) {
                asmjit::Label stubLbl = AddColdStub([this, helperFn, throwFp, throwSp, callerIp]() {
                    cc.mov(fpPtr, throwFp);
                    cc.mov(spPtr, throwSp);
                    cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), throwFp);
                    cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), throwSp);
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(helperFn),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(callerIp));
                    cc.jmp(exitLabel);
                });
                it = failStubLabels.emplace(key, stubLbl).first;
            }
            cc.jmp(it->second);
        };

        auto findPreValidatedEvRaw = [&](std::size_t instIdx, asmjit::x86::Gp& outRaw) -> bool {
            const auto it = plan.evSlotByInst.find(instIdx);
            if (it == plan.evSlotByInst.end()) {
                return false;
            }
            for (const auto& ep : plan.evParams) {
                if (ep.slot == it->second) {
                    outRaw = ep.rawReg;
                    return true;
                }
            }
            return false;
        };

        // BFS reachability keeps dead callee blocks unbound for BaseRAPass.
        std::vector<bool> cReachable(ca.insts.size(), false);
        std::vector<std::size_t> cWork;
        if (!ca.insts.empty()) {
            cReachable[0] = true;
            cWork.push_back(0);
        }
        while (!cWork.empty()) {
            const std::size_t idx = cWork.back();
            cWork.pop_back();
            const auto& rci = ca.insts[idx];
            if (rci.opcode != asBC_JMP && rci.opcode != asBC_RET && idx + 1 < ca.insts.size() && !cReachable[idx + 1]) {
                cReachable[idx + 1] = true;
                cWork.push_back(idx + 1);
            }
            if (IsBranchOpcode(rci.opcode)) {
                const int rel = ReadBcIntArg(cbc + rci.wordOffset, 1);
                const std::int64_t tw = static_cast<std::int64_t>(rci.wordOffset) + rci.sizeWords + rel;
                if (tw >= 0) {
                    const auto tit = ca.wordOffsetToInst.find(static_cast<std::size_t>(tw));
                    if (tit != ca.wordOffsetToInst.end() && !cReachable[tit->second]) {
                        cReachable[tit->second] = true;
                        cWork.push_back(tit->second);
                    }
                }
            }
        }

        bool inlVRegValid = false;
        asmjit::x86::Gp inlVRegBase;
        std::int32_t inlVRegOff = 0;
        auto materializeInlVReg = [&]() {
            if (!inlVRegValid) {
                return;
            }
            if (inlVRegOff != 0) {
                asmjit::x86::Gp tmp = cc.new_gp_ptr("inl_vr_m");
                cc.lea(tmp, asmjit::x86::ptr(inlVRegBase, inlVRegOff));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), tmp);
            } else {
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), inlVRegBase);
            }
            inlVRegValid = false;
        };

        bool inlReachable = true;
        for (std::size_t k = 0; k < ca.insts.size(); ++k) {
            if (!cReachable[k]) {
                continue;
            }
            const auto& ci = ca.insts[k];
            if (ci.isJumpTarget) {
                if (inlReachable) {
                    materializeInlVReg();
                }
                cc.bind(cLabels[k]);
                inlConstInt32.clear();
                inlVRegValid = false;
                inlReachable = true;
            }
            if (!inlReachable) {
                continue;
            }
            const asDWORD* cip = cbc + ci.wordOffset;
            if (ci.opcode == asBC_CALLSYS && depth == 0) {
                const asDWORD fid = ReadBcDWordArg(cip, 1);
                asCScriptFunction* cf = engine->scriptFunctions[fid];
                const VecOpKind vk = ClassifyVec3(cf);
                if (vk != VecOpKind::None) {
                    switch (vk) {
                    case VecOpKind::ZeroInit: {
                        asmjit::x86::Gp p = cc.new_gp_ptr("inl_vz_p");
                        cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                        cc.mov(asmjit::x86::dword_ptr(p, 0), asmjit::imm(0));
                        cc.mov(asmjit::x86::dword_ptr(p, 4), asmjit::imm(0));
                        cc.mov(asmjit::x86::dword_ptr(p, 8), asmjit::imm(0));
                        break;
                    }
                    case VecOpKind::InitXYZ: {
                        asmjit::x86::Gp p = cc.new_gp_ptr("inl_vi_p");
                        asmjit::x86::Gp x = cc.new_gp32("inl_vi_x");
                        asmjit::x86::Gp y = cc.new_gp32("inl_vi_y");
                        asmjit::x86::Gp z = cc.new_gp32("inl_vi_z");
                        cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(x, SpSlot(static_cast<int>(kPtrBytes), 4));
                        cc.mov(y, SpSlot(static_cast<int>(kPtrBytes) + 4, 4));
                        cc.mov(z, SpSlot(static_cast<int>(kPtrBytes) + 8, 4));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) + 12));
                        cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.xOffset)), x);
                        cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.yOffset)), y);
                        cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.zOffset)), z);
                        break;
                    }
                    case VecOpKind::Add:
                    case VecOpKind::Sub: {
                        asmjit::x86::Gp ap = cc.new_gp_ptr("inl_va_p");
                        asmjit::x86::Gp rp = cc.new_gp_ptr("inl_vr_p");
                        asmjit::x86::Gp bp = cc.new_gp_ptr("inl_vb_p");
                        asmjit::x86::Vec av = cc.new_xmm("inl_va");
                        asmjit::x86::Vec bv = cc.new_xmm("inl_vb");
                        cc.mov(ap, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(rp, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(bp, SpSlot(static_cast<int>(kPtrBytes) * 2, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) * 3));
                        cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                        LoadVecFromMem(av, ap, 0);
                        LoadVecFromMem(bv, bp, 0);
                        if (vk == VecOpKind::Add) {
                            cc.addps(av, bv);
                        } else {
                            cc.subps(av, bv);
                        }
                        StoreVecToMem(rp, av, 0);
                        break;
                    }
                    case VecOpKind::Mul:
                    case VecOpKind::MulR:
                    case VecOpKind::Div: {
                        asmjit::x86::Gp ap = cc.new_gp_ptr("inl_vma_p");
                        asmjit::x86::Gp rp = cc.new_gp_ptr("inl_vmr_p");
                        asmjit::x86::Vec av = cc.new_xmm("inl_vma");
                        asmjit::x86::Vec s = cc.new_xmm("inl_vms");
                        cc.mov(ap, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(rp, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                        cc.movss(s, SpSlot(static_cast<int>(kPtrBytes) * 2, 4));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) * 2 + 4));
                        cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                        LoadVecFromMem(av, ap, 0);
                        cc.shufps(s, s, asmjit::imm(0x00));
                        if (vk == VecOpKind::Div) {
                            cc.divps(av, s);
                        } else {
                            cc.mulps(av, s);
                        }
                        StoreVecToMem(rp, av, 0);
                        break;
                    }
                    case VecOpKind::Neg: {
                        asmjit::x86::Gp ap = cc.new_gp_ptr("inl_nga_p");
                        asmjit::x86::Gp rp = cc.new_gp_ptr("inl_ngr_p");
                        asmjit::x86::Vec av = cc.new_xmm("inl_nga");
                        asmjit::x86::Vec mask = cc.new_xmm("inl_ngm");
                        asmjit::x86::Gp sb = cc.new_gp32("inl_ngb");
                        cc.mov(ap, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(rp, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) * 2));
                        cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                        LoadVecFromMem(av, ap, 0);
                        cc.mov(sb, asmjit::imm(0x80000000u));
                        cc.movd(mask, sb);
                        cc.shufps(mask, mask, asmjit::imm(0x00));
                        cc.xorps(av, mask);
                        StoreVecToMem(rp, av, 0);
                        break;
                    }
                    case VecOpKind::Eq: {
                        asmjit::x86::Gp ap = cc.new_gp_ptr("inl_eqa_p");
                        asmjit::x86::Gp bp = cc.new_gp_ptr("inl_eqb_p");
                        asmjit::x86::Vec av = cc.new_xmm("inl_eqa");
                        asmjit::x86::Vec bv = cc.new_xmm("inl_eqb");
                        asmjit::x86::Gp m = cc.new_gp32("inl_eqm");
                        asmjit::x86::Gp r = cc.new_gp32("inl_eqr");
                        cc.mov(ap, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(bp, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) * 2));
                        LoadVecFromMem(av, ap, 0);
                        LoadVecFromMem(bv, bp, 0);
                        cc.cmpps(av, bv, asmjit::imm(0));
                        cc.movmskps(m, av);
                        cc.and_(m, asmjit::imm(7));
                        cc.xor_(r, r);
                        cc.cmp(m, asmjit::imm(7));
                        cc.sete(r.r8());
                        cc.mov(RegPtr(kRegValueRegister, 4), r);
                        cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                        inlVRegValid = false;
                        break;
                    }
                    case VecOpKind::Length:
                    case VecOpKind::Length2D: {
                        asmjit::x86::Gp ap = cc.new_gp_ptr("inl_vla_p");
                        asmjit::x86::Vec av = cc.new_xmm("inl_vla");
                        asmjit::x86::Vec res = cc.new_xmm("inl_vlr");
                        cc.mov(ap, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                        LoadVecFromMem(av, ap, 0);
                        if (useSse41) {
                            cc.movaps(res, av);
                            cc.dpps(res, res, asmjit::imm(vk == VecOpKind::Length ? 0x71 : 0x31));
                        } else {
                            asmjit::x86::Vec vy = cc.new_xmm("inl_vly");
                            cc.movss(res, av);
                            cc.mulss(res, res);
                            cc.movaps(vy, av);
                            cc.shufps(vy, vy, asmjit::imm(0x55));
                            cc.mulss(vy, vy);
                            cc.addss(res, vy);
                            if (vk == VecOpKind::Length) {
                                asmjit::x86::Vec vz = cc.new_xmm("inl_vlz");
                                cc.pshufd(vz, av, asmjit::imm(0xAA));
                                cc.mulss(vz, vz);
                                cc.addss(res, vz);
                            }
                        }
                        cc.sqrtss(res, res);
                        cc.movss(RegPtr(kRegValueRegister, 4), res);
                        cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                        inlVRegValid = false;
                        break;
                    }
                    case VecOpKind::Dot: {
                        asmjit::x86::Gp ap = cc.new_gp_ptr("inl_vda_p");
                        asmjit::x86::Gp bp = cc.new_gp_ptr("inl_vdb_p");
                        asmjit::x86::Vec av = cc.new_xmm("inl_vda");
                        asmjit::x86::Vec bv = cc.new_xmm("inl_vdb");
                        asmjit::x86::Vec res = cc.new_xmm("inl_vdr");
                        cc.mov(ap, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(bp, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) * 2));
                        LoadVecFromMem(av, ap, 0);
                        LoadVecFromMem(bv, bp, 0);
                        if (useSse41) {
                            cc.movaps(res, av);
                            cc.dpps(res, bv, asmjit::imm(0x71));
                        } else {
                            asmjit::x86::Vec ay = cc.new_xmm("inl_day");
                            asmjit::x86::Vec by = cc.new_xmm("inl_dby");
                            asmjit::x86::Vec az = cc.new_xmm("inl_daz");
                            asmjit::x86::Vec bz = cc.new_xmm("inl_dbz");
                            cc.movss(res, av);
                            cc.mulss(res, bv);
                            cc.movaps(ay, av);
                            cc.movaps(by, bv);
                            cc.shufps(ay, ay, asmjit::imm(0x55));
                            cc.shufps(by, by, asmjit::imm(0x55));
                            cc.mulss(ay, by);
                            cc.addss(res, ay);
                            cc.pshufd(az, av, asmjit::imm(0xAA));
                            cc.pshufd(bz, bv, asmjit::imm(0xAA));
                            cc.mulss(az, bz);
                            cc.addss(res, az);
                        }
                        cc.movss(RegPtr(kRegValueRegister, 4), res);
                        cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                        inlVRegValid = false;
                        break;
                    }
                    case VecOpKind::Normalize: {
                        asmjit::x86::Gp ap = cc.new_gp_ptr("inl_na_p");
                        asmjit::x86::Gp rp = cc.new_gp_ptr("inl_nr_p");
                        asmjit::x86::Vec av = cc.new_xmm("inl_na");
                        asmjit::x86::Vec len = cc.new_xmm("inl_nlen");
                        asmjit::x86::Vec zero = cc.new_xmm("inl_nz");
                        asmjit::Label zLbl = cc.new_label();
                        asmjit::Label dLbl = cc.new_label();
                        cc.mov(ap, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(rp, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) * 2));
                        cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                        LoadVecFromMem(av, ap, 0);
                        if (useSse41) {
                            cc.movaps(len, av);
                            cc.dpps(len, len, asmjit::imm(0x71));
                        } else {
                            asmjit::x86::Vec vy = cc.new_xmm("inl_ny");
                            asmjit::x86::Vec vz = cc.new_xmm("inl_nz2");
                            cc.movss(len, av);
                            cc.mulss(len, len);
                            cc.movaps(vy, av);
                            cc.shufps(vy, vy, asmjit::imm(0x55));
                            cc.mulss(vy, vy);
                            cc.addss(len, vy);
                            cc.pshufd(vz, av, asmjit::imm(0xAA));
                            cc.mulss(vz, vz);
                            cc.addss(len, vz);
                        }
                        cc.sqrtss(len, len);
                        cc.xorps(zero, zero);
                        cc.ucomiss(len, zero);
                        cc.jp(zLbl);
                        cc.jbe(zLbl);
                        asmjit::x86::Gp oneB = cc.new_gp32("inl_n1");
                        asmjit::x86::Vec inv = cc.new_xmm("inl_ninv");
                        cc.mov(oneB, asmjit::imm(0x3F800000u));
                        cc.movd(inv, oneB);
                        cc.divss(inv, len);
                        cc.shufps(inv, inv, asmjit::imm(0x00));
                        cc.mulps(av, inv);
                        cc.jmp(dLbl);
                        cc.bind(zLbl);
                        cc.xorps(av, av);
                        cc.bind(dLbl);
                        StoreVecToMem(rp, av, 0);
                        break;
                    }
                    default:
                        break;
                    }
                    ++stats.intrinsicHits;
                    continue;
                }
                MathIntrinsicKind mk{};
                if (ClassifyMath(cf, mk)) {
                    if (mk == MathIntrinsicKind::FabsF32) {
                        asmjit::x86::Gp b = cc.new_gp32("inl_fabs");
                        cc.mov(b, SpSlot(0, 4));
                        cc.add(spPtr, asmjit::imm(4));
                        cc.and_(b, asmjit::imm(0x7FFFFFFFu));
                        cc.mov(RegPtr(kRegValueRegister, 4), b);
                        cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                    } else if (mk == MathIntrinsicKind::SqrtClampZeroF32) {
                        asmjit::x86::Vec x = cc.new_xmm("inl_sx");
                        asmjit::x86::Vec z = cc.new_xmm("inl_sz");
                        cc.movss(x, SpSlot(0, 4));
                        cc.add(spPtr, asmjit::imm(4));
                        cc.xorps(z, z);
                        asmjit::x86::Vec pz = cc.new_xmm("inl_sqrt_pz");
                        cc.xorps(pz, pz);
                        cc.maxss(z, x);
                        cc.addss(z, pz);
                        cc.sqrtss(z, z);
                        cc.movss(RegPtr(kRegValueRegister, 4), z);
                        cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                    } else {
                        asmjit::x86::Vec x = cc.new_xmm("inl_rnd");
                        cc.movss(x, SpSlot(0, 4));
                        cc.add(spPtr, asmjit::imm(4));
                        cc.roundss(x, x, asmjit::imm(mk == MathIntrinsicKind::FloorF32 ? 0x09u : 0x0Au));
                        cc.movss(RegPtr(kRegValueRegister, 4), x);
                        cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                    }
                    inlVRegValid = false;
                    ++stats.intrinsicHits;
                    continue;
                }
                const EvCallInfo ev = ClassifyEntVars(cf);
                asmjit::x86::Gp evRaw;
                if (ev.kind != EvOpKind::None && findPreValidatedEvRaw(k, evRaw)) {
                    if (ev.kind == EvOpKind::VecGet) {
                        asmjit::x86::Gp rp = cc.new_gp_ptr("inl_evg_rp");
                        asmjit::x86::Vec v = cc.new_xmm("inl_evg_v");
                        cc.mov(rp, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) * 2));
                        cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                        LoadVecFromMem(v, evRaw, static_cast<std::int32_t>(ev.rawOffset));
                        StoreVecToMem(rp, v, 0);
                    } else if (ev.kind == EvOpKind::VecSet) {
                        asmjit::x86::Gp srcp = cc.new_gp_ptr("inl_evs_sp");
                        asmjit::x86::Vec v = cc.new_xmm("inl_evs_v");
                        cc.mov(srcp, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) * 2));
                        LoadVecFromMem(v, srcp, 0);
                        StoreVecToMem(evRaw, v, static_cast<std::int32_t>(ev.rawOffset));
                    } else if (ev.kind == EvOpKind::FloatGet || ev.kind == EvOpKind::IntGet) {
                        asmjit::x86::Gp val = cc.new_gp32("inl_ev_g");
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                        cc.mov(val, asmjit::x86::dword_ptr(evRaw, static_cast<std::int32_t>(ev.rawOffset)));
                        cc.mov(RegPtr(kRegValueRegister, 4), val);
                        cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                        inlVRegValid = false;
                    } else {
                        asmjit::x86::Gp val = cc.new_gp32("inl_ev_s");
                        cc.mov(val, SpSlot(static_cast<int>(kPtrBytes), 4));
                        cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) + 4));
                        cc.mov(asmjit::x86::dword_ptr(evRaw, static_cast<std::int32_t>(ev.rawOffset)), val);
                    }
                    ++stats.intrinsicHits;
                    continue;
                }
            }
            if ((ci.opcode == asBC_CALL || ci.opcode == asBC_CALLINTF) && depth == 0) {
                const auto nit = plan.nestedTargetByInst.find(k);
                if (nit != plan.nestedTargetByInst.end()) {
                    InlineCalleePlan nestedPlan;
                    if (AnalyzeInlineCallee(nit->second, depth + 1, nullptr, nestedPlan)) {
                        materializeInlVReg();
                        EmitInlinedBody(nestedPlan, nit->second, callerIp, depth + 1, throwFp, throwSp);
                        inlVRegValid = false;
                        hooks->registerInlineDep(hooks->userData, nit->second, func);
                        ++stats.inlinedCallees;
                        continue;
                    }
                }
            }
            switch (ci.opcode) {
            case asBC_JitEntry:
            case asBC_LABEL:
            case asBC_Block:
            case asBC_ObjInfo:
            case asBC_VarDecl:
            case asBC_LINE:
            case asBC_SUSPEND:
                break;
            case asBC_ClrHi:
                materializeInlVReg();
                cc.mov(RegPtr(kRegValueRegister + 1, 1), asmjit::imm(0));
                cc.mov(RegPtr(kRegValueRegister + 2, 2), asmjit::imm(0));
                break;
            case asBC_RET:
                if (callee->GetReturnTypeId() != asTYPEID_VOID) {
                    materializeInlVReg();
                }
                inlVRegValid = false;
                cc.jmp(inlineDone);
                inlReachable = false;
                break;
            case asBC_JMP: {
                materializeInlVReg();
                const int rel = ReadBcIntArg(cip, 1);
                const std::int64_t tw = static_cast<std::int64_t>(ci.wordOffset) + ci.sizeWords + rel;
                cc.jmp(tw >= 0 ? cLabelForWord(static_cast<std::size_t>(tw)) : inlineDone);
                inlReachable = false;
                break;
            }
            case asBC_JZ:
            case asBC_JNZ:
            case asBC_JS:
            case asBC_JNS:
            case asBC_JP:
            case asBC_JNP:
            case asBC_JLowZ:
            case asBC_JLowNZ: {
                materializeInlVReg();
                const int rel = ReadBcIntArg(cip, 1);
                const std::int64_t tw = static_cast<std::int64_t>(ci.wordOffset) + ci.sizeWords + rel;
                asmjit::Label tgt = (tw >= 0) ? cLabelForWord(static_cast<std::size_t>(tw)) : inlineDone;
                asmjit::x86::Gp v = cc.new_gp32("inl_vr");
                if (ci.opcode == asBC_JLowZ || ci.opcode == asBC_JLowNZ) {
                    cc.movzx(v, RegPtr(kRegValueRegister, 1));
                } else {
                    cc.mov(v, RegPtr(kRegValueRegister, 4));
                }
                cc.test(v, v);
                if (ci.opcode == asBC_JZ || ci.opcode == asBC_JLowZ)
                    cc.jz(tgt);
                else if (ci.opcode == asBC_JNZ || ci.opcode == asBC_JLowNZ)
                    cc.jnz(tgt);
                else if (ci.opcode == asBC_JS)
                    cc.js(tgt);
                else if (ci.opcode == asBC_JNS)
                    cc.jns(tgt);
                else if (ci.opcode == asBC_JP)
                    cc.jg(tgt);
                else
                    cc.jle(tgt);
                break;
            }
            case asBC_TZ:
            case asBC_TNZ:
            case asBC_TS:
            case asBC_TNS:
            case asBC_TP:
            case asBC_TNP: {
                materializeInlVReg();
                asmjit::x86::Gp v = cc.new_gp32("inl_tv");
                asmjit::x86::Gp r = cc.new_gp32("inl_tr");
                cc.mov(v, RegPtr(kRegValueRegister, 4));
                cc.xor_(r, r);
                cc.test(v, v);
                if (ci.opcode == asBC_TZ)
                    cc.sete(r.r8());
                else if (ci.opcode == asBC_TNZ)
                    cc.setne(r.r8());
                else if (ci.opcode == asBC_TS)
                    cc.sets(r.r8());
                else if (ci.opcode == asBC_TNS)
                    cc.setns(r.r8());
                else if (ci.opcode == asBC_TP)
                    cc.setg(r.r8());
                else
                    cc.setle(r.r8());
                cc.mov(RegPtr(kRegValueRegister, 4), r);
                cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                break;
            }
            case asBC_NOT: {
                const short s = ReadBcSWordArg0(cip);
                inlConstInt32.erase(s);
                asmjit::x86::Gp v = cc.new_gp32("inl_not");
                cc.cmp(inlFpSlot(s, 1), asmjit::imm(0));
                cc.sete(v.r8());
                cc.movzx(v, v.r8());
                cc.mov(inlFpSlot(s, 4), v);
                break;
            }
            case asBC_SetV1: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                cc.mov(inlFpSlot(dst, 4), asmjit::imm(ReadBcDWordArg(cip, 1) & 0xFFu));
                break;
            }
            case asBC_SetV2: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                cc.mov(inlFpSlot(dst, 4), asmjit::imm(ReadBcDWordArg(cip, 1) & 0xFFFFu));
                break;
            }
            case asBC_SetV4: {
                const short dst = ReadBcSWordArg0(cip);
                const asDWORD immVal = ReadBcDWordArg(cip, 1);
                inlConstInt32[dst] = static_cast<std::int32_t>(immVal);
                if (auto it = inlIntRegs.find(dst); it != inlIntRegs.end()) {
                    cc.mov(it->second, asmjit::imm(immVal));
                } else if (auto fit = inlFloatRegs.find(dst); fit != inlFloatRegs.end()) {
                    asmjit::x86::Gp t = cc.new_gp32("inl_sv4f");
                    cc.mov(t, asmjit::imm(immVal));
                    cc.movd(fit->second, t);
                } else {
                    cc.mov(inlFpSlot(dst, 4), asmjit::imm(immVal));
                }
                break;
            }
            case asBC_SetG4: {
                asmjit::x86::Gp gp = cc.new_gp_ptr("inl_sg4");
                cc.mov(gp, asmjit::imm(ReadBcPtrArg(cip, 1)));
                cc.mov(asmjit::x86::dword_ptr(gp), asmjit::imm(ReadBcDWordArg(cip, 1 + kPtrWords)));
                break;
            }
            case asBC_ClrVPtr: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                cc.mov(inlFpSlot(dst, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                break;
            }
            case asBC_CpyVtoV4: {
                const short dst = ReadBcSWordArg0(cip);
                const short src = ReadBcSWordArg1(cip);
                if (auto sfit = inlFloatRegs.find(src); sfit != inlFloatRegs.end()) {
                    storeInlFloat(dst, sfit->second);
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("inl_vv4");
                    loadInlAny32(v, src);
                    storeInlAny32(dst, v);
                    if (auto cit = inlConstInt32.find(src); cit != inlConstInt32.end()) {
                        inlConstInt32[dst] = cit->second;
                    }
                }
                break;
            }
            case asBC_CpyVtoR4: {
                inlVRegValid = false;
                const short src = ReadBcSWordArg0(cip);
                if (auto sfit = inlFloatRegs.find(src); sfit != inlFloatRegs.end()) {
                    cc.movss(RegPtr(kRegValueRegister, 4), sfit->second);
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("inl_vr4");
                    loadInlAny32(v, src);
                    cc.mov(RegPtr(kRegValueRegister, 4), v);
                }
                break;
            }
            case asBC_CpyRtoV4: {
                materializeInlVReg();
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                if (auto dfit = inlFloatRegs.find(dst); dfit != inlFloatRegs.end()) {
                    cc.movss(dfit->second, RegPtr(kRegValueRegister, 4));
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("inl_rv4");
                    cc.mov(v, RegPtr(kRegValueRegister, 4));
                    storeInlAny32(dst, v);
                }
                break;
            }
            case asBC_CpyGtoV4: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp gp = cc.new_gp_ptr("inl_gv4p");
                asmjit::x86::Gp v = cc.new_gp32("inl_gv4v");
                cc.mov(gp, asmjit::imm(ReadBcPtrArg(cip, 1)));
                cc.mov(v, asmjit::x86::dword_ptr(gp));
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_CpyVtoG4: {
                asmjit::x86::Gp gp = cc.new_gp_ptr("inl_vg4p");
                asmjit::x86::Gp v = cc.new_gp32("inl_vg4v");
                cc.mov(gp, asmjit::imm(ReadBcPtrArg(cip, 1)));
                cc.mov(v, inlFpSlot(ReadBcSWordArg0(cip), 4));
                cc.mov(asmjit::x86::dword_ptr(gp), v);
                break;
            }
            case asBC_LdGRdR4: {
                inlVRegValid = false;
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp gp = cc.new_gp_ptr("inl_lgr");
                asmjit::x86::Gp v = cc.new_gp32("inl_lgrv");
                cc.mov(gp, asmjit::imm(ReadBcPtrArg(cip, 1)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), gp);
                cc.mov(v, asmjit::x86::dword_ptr(gp));
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_ADDi: {
                asmjit::x86::Gp v = cc.new_gp32("inl_addi");
                loadInlInt(v, ReadBcSWordArg1(cip));
                const short rhs = ReadBcSWordArg2(cip);
                if (auto rit = inlIntRegs.find(rhs); rit != inlIntRegs.end())
                    cc.add(v, rit->second);
                else
                    cc.add(v, inlFpSlot(rhs, 4));
                storeInlInt(ReadBcSWordArg0(cip), v);
                break;
            }
            case asBC_SUBi: {
                asmjit::x86::Gp v = cc.new_gp32("inl_subi");
                loadInlInt(v, ReadBcSWordArg1(cip));
                const short rhs = ReadBcSWordArg2(cip);
                if (auto rit = inlIntRegs.find(rhs); rit != inlIntRegs.end())
                    cc.sub(v, rit->second);
                else
                    cc.sub(v, inlFpSlot(rhs, 4));
                storeInlInt(ReadBcSWordArg0(cip), v);
                break;
            }
            case asBC_MULi: {
                asmjit::x86::Gp v = cc.new_gp32("inl_muli");
                loadInlInt(v, ReadBcSWordArg1(cip));
                const short rhs = ReadBcSWordArg2(cip);
                if (auto rit = inlIntRegs.find(rhs); rit != inlIntRegs.end())
                    cc.imul(v, rit->second);
                else
                    cc.imul(v, inlFpSlot(rhs, 4));
                storeInlInt(ReadBcSWordArg0(cip), v);
                break;
            }
            case asBC_ADDIi: {
                asmjit::x86::Gp v = cc.new_gp32("inl_addii");
                loadInlInt(v, ReadBcSWordArg1(cip));
                cc.add(v, asmjit::imm(ReadBcIntArg(cip, 2)));
                storeInlInt(ReadBcSWordArg0(cip), v);
                break;
            }
            case asBC_SUBIi: {
                asmjit::x86::Gp v = cc.new_gp32("inl_subii");
                loadInlInt(v, ReadBcSWordArg1(cip));
                cc.sub(v, asmjit::imm(ReadBcIntArg(cip, 2)));
                storeInlInt(ReadBcSWordArg0(cip), v);
                break;
            }
            case asBC_MULIi: {
                asmjit::x86::Gp v = cc.new_gp32("inl_mulii");
                const int imm = ReadBcIntArg(cip, 2);
                loadInlInt(v, ReadBcSWordArg1(cip));
                if (imm > 0 && (imm & (imm - 1)) == 0) {
                    int shift = 0;
                    int t = imm;
                    while (t > 1) {
                        t >>= 1;
                        ++shift;
                    }
                    if (shift > 0)
                        cc.shl(v, asmjit::imm(shift));
                } else {
                    cc.imul(v, v, asmjit::imm(imm));
                }
                storeInlInt(ReadBcSWordArg0(cip), v);
                break;
            }
            case asBC_DIVi:
            case asBC_MODi: {
                const short dstSlot = ReadBcSWordArg0(cip);
                const short lhsSlot = ReadBcSWordArg1(cip);
                const short rhsSlot = ReadBcSWordArg2(cip);
                if (auto cit = inlConstInt32.find(rhsSlot); cit != inlConstInt32.end()) {
                    const std::int32_t d = cit->second;
                    if (d != 0 && d != 1 && d != -1 && d != INT_MIN) {
                        const SignedDivMagic mg = ComputeSignedDivMagic(d);
                        asmjit::x86::Gp lhs = cc.new_gp32("inl_cdm_l");
                        asmjit::x86::Gp hi = cc.new_gp32("inl_cdm_h");
                        asmjit::x86::Gp lo = cc.new_gp32("inl_cdm_o");
                        asmjit::x86::Gp mreg = cc.new_gp32("inl_cdm_m");
                        asmjit::x86::Gp sgn = cc.new_gp32("inl_cdm_s");
                        loadInlInt(lhs, lhsSlot);
                        cc.mov(lo, lhs);
                        cc.mov(mreg, asmjit::imm(mg.multiplier));
                        cc.imul(hi, lo, mreg);
                        if (d > 0 && mg.multiplier < 0) {
                            cc.add(hi, lhs);
                        } else if (d < 0 && mg.multiplier > 0) {
                            cc.sub(hi, lhs);
                        }
                        if (mg.shift > 0) {
                            cc.sar(hi, asmjit::imm(mg.shift));
                        }
                        cc.mov(sgn, hi);
                        cc.shr(sgn, asmjit::imm(31));
                        cc.add(hi, sgn);
                        if (ci.opcode == asBC_DIVi) {
                            storeInlInt(dstSlot, hi);
                        } else {
                            asmjit::x86::Gp prod = cc.new_gp32("inl_cdm_p");
                            cc.imul(prod, hi, asmjit::imm(d));
                            cc.sub(lhs, prod);
                            storeInlInt(dstSlot, lhs);
                        }
                        break;
                    }
                }
                asmjit::x86::Gp rhs = cc.new_gp32("inl_dr");
                asmjit::x86::Gp lhs = cc.new_gp32("inl_dl");
                asmjit::x86::Gp rem = cc.new_gp32("inl_dm");
                asmjit::Label ok = cc.new_label();
                asmjit::Label norm = cc.new_label();
                loadInlInt(rhs, rhsSlot);
                cc.test(rhs, rhs);
                cc.jnz(ok);
                emitFailThrow(&JitDivZero);
                cc.bind(ok);
                loadInlInt(lhs, lhsSlot);
                cc.cmp(rhs, asmjit::imm(-1));
                cc.jne(norm);
                cc.cmp(lhs, asmjit::imm(INT_MIN));
                cc.jne(norm);
                emitFailThrow(&JitDivOverflow);
                cc.bind(norm);
                cc.cdq(rem, lhs);
                cc.idiv(rem, lhs, rhs);
                storeInlInt(dstSlot, ci.opcode == asBC_DIVi ? lhs : rem);
                break;
            }
            case asBC_DIVu:
            case asBC_MODu: {
                const short dstSlot = ReadBcSWordArg0(cip);
                const short lhsSlot = ReadBcSWordArg1(cip);
                const short rhsSlot = ReadBcSWordArg2(cip);
                if (auto cit = inlConstInt32.find(rhsSlot); cit != inlConstInt32.end()) {
                    const std::uint32_t d = static_cast<std::uint32_t>(cit->second);
                    if (d > 1u) {
                        const UnsignedDivMagic mg = ComputeUnsignedDivMagic(d);
                        asmjit::x86::Gp lhs = cc.new_gp32("inl_cum_l");
                        asmjit::x86::Gp hi = cc.new_gp32("inl_cum_h");
                        asmjit::x86::Gp lo = cc.new_gp32("inl_cum_o");
                        asmjit::x86::Gp mreg = cc.new_gp32("inl_cum_m");
                        loadInlInt(lhs, lhsSlot);
                        cc.mov(lo, lhs);
                        cc.mov(mreg, asmjit::imm(mg.multiplier));
                        cc.mul(hi, lo, mreg);
                        if (mg.add) {
                            asmjit::x86::Gp t = cc.new_gp32("inl_cum_t");
                            cc.mov(t, lhs);
                            cc.sub(t, hi);
                            cc.shr(t, asmjit::imm(1));
                            cc.add(hi, t);
                            if (mg.shift > 1) {
                                cc.shr(hi, asmjit::imm(mg.shift - 1));
                            }
                        } else if (mg.shift > 0) {
                            cc.shr(hi, asmjit::imm(mg.shift));
                        }
                        if (ci.opcode == asBC_DIVu) {
                            storeInlInt(dstSlot, hi);
                        } else {
                            asmjit::x86::Gp prod = cc.new_gp32("inl_cum_p");
                            cc.imul(prod, hi, asmjit::imm(static_cast<std::int32_t>(d)));
                            cc.sub(lhs, prod);
                            storeInlInt(dstSlot, lhs);
                        }
                        break;
                    }
                }
                asmjit::x86::Gp rhs = cc.new_gp32("inl_udr");
                asmjit::x86::Gp lhs = cc.new_gp32("inl_udl");
                asmjit::x86::Gp rem = cc.new_gp32("inl_udm");
                asmjit::Label ok = cc.new_label();
                loadInlInt(rhs, rhsSlot);
                cc.test(rhs, rhs);
                cc.jnz(ok);
                emitFailThrow(&JitDivZero);
                cc.bind(ok);
                loadInlInt(lhs, lhsSlot);
                cc.xor_(rem, rem);
                cc.div(rem, lhs, rhs);
                storeInlInt(dstSlot, ci.opcode == asBC_DIVu ? lhs : rem);
                break;
            }
            case asBC_IncVi: {
                const short s = ReadBcSWordArg0(cip);
                inlConstInt32.erase(s);
                if (auto it = inlIntRegs.find(s); it != inlIntRegs.end())
                    cc.inc(it->second);
                else
                    cc.inc(inlFpSlot(s, 4));
                break;
            }
            case asBC_DecVi: {
                const short s = ReadBcSWordArg0(cip);
                inlConstInt32.erase(s);
                if (auto it = inlIntRegs.find(s); it != inlIntRegs.end())
                    cc.dec(it->second);
                else
                    cc.dec(inlFpSlot(s, 4));
                break;
            }
            case asBC_NEGi: {
                const short s = ReadBcSWordArg0(cip);
                inlConstInt32.erase(s);
                if (auto it = inlIntRegs.find(s); it != inlIntRegs.end())
                    cc.neg(it->second);
                else
                    cc.neg(inlFpSlot(s, 4));
                break;
            }
            case asBC_BNOT: {
                const short s = ReadBcSWordArg0(cip);
                inlConstInt32.erase(s);
                if (auto it = inlIntRegs.find(s); it != inlIntRegs.end())
                    cc.not_(it->second);
                else
                    cc.not_(inlFpSlot(s, 4));
                break;
            }
            case asBC_BAND:
            case asBC_BOR:
            case asBC_BXOR: {
                asmjit::x86::Gp v = cc.new_gp32("inl_bw");
                loadInlInt(v, ReadBcSWordArg1(cip));
                const short rhs = ReadBcSWordArg2(cip);
                if (auto rit = inlIntRegs.find(rhs); rit != inlIntRegs.end()) {
                    if (ci.opcode == asBC_BAND)
                        cc.and_(v, rit->second);
                    else if (ci.opcode == asBC_BOR)
                        cc.or_(v, rit->second);
                    else
                        cc.xor_(v, rit->second);
                } else {
                    if (ci.opcode == asBC_BAND)
                        cc.and_(v, inlFpSlot(rhs, 4));
                    else if (ci.opcode == asBC_BOR)
                        cc.or_(v, inlFpSlot(rhs, 4));
                    else
                        cc.xor_(v, inlFpSlot(rhs, 4));
                }
                storeInlInt(ReadBcSWordArg0(cip), v);
                break;
            }
            case asBC_BSLL:
            case asBC_BSRL:
            case asBC_BSRA: {
                asmjit::x86::Gp v = cc.new_gp32("inl_sv");
                asmjit::x86::Gp c = cc.new_gp32("inl_sc");
                loadInlInt(v, ReadBcSWordArg1(cip));
                loadInlInt(c, ReadBcSWordArg2(cip));
                if (ci.opcode == asBC_BSLL)
                    cc.shl(v, c);
                else if (ci.opcode == asBC_BSRL)
                    cc.shr(v, c);
                else
                    cc.sar(v, c);
                storeInlInt(ReadBcSWordArg0(cip), v);
                break;
            }
            case asBC_ADDf:
            case asBC_SUBf:
            case asBC_MULf:
            case asBC_DIVf: {
                asmjit::x86::Vec a = cc.new_xmm("inl_fa");
                asmjit::x86::Vec b = cc.new_xmm("inl_fb");
                loadInlFloat(a, ReadBcSWordArg1(cip));
                loadInlFloat(b, ReadBcSWordArg2(cip));
                if (ci.opcode == asBC_ADDf)
                    cc.addss(a, b);
                else if (ci.opcode == asBC_SUBf)
                    cc.subss(a, b);
                else if (ci.opcode == asBC_MULf)
                    cc.mulss(a, b);
                else
                    cc.divss(a, b);
                storeInlFloat(ReadBcSWordArg0(cip), a);
                break;
            }
            case asBC_ADDIf:
            case asBC_SUBIf:
            case asBC_MULIf: {
                asmjit::x86::Vec a = cc.new_xmm("inl_fia");
                asmjit::x86::Vec b = cc.new_xmm("inl_fib");
                asmjit::x86::Gp bits = cc.new_gp32("inl_fibs");
                loadInlFloat(a, ReadBcSWordArg1(cip));
                cc.mov(bits, asmjit::imm(ReadBcDWordArg(cip, 2)));
                cc.movd(b, bits);
                if (ci.opcode == asBC_ADDIf)
                    cc.addss(a, b);
                else if (ci.opcode == asBC_SUBIf)
                    cc.subss(a, b);
                else
                    cc.mulss(a, b);
                storeInlFloat(ReadBcSWordArg0(cip), a);
                break;
            }
            case asBC_NEGf: {
                const short s = ReadBcSWordArg0(cip);
                asmjit::x86::Gp v = cc.new_gp32("inl_nf");
                loadInlAny32(v, s);
                cc.xor_(v, asmjit::imm(0x80000000u));
                storeInlAny32(s, v);
                break;
            }
            case asBC_CMPi:
            case asBC_CMPIi:
            case asBC_CMPu:
            case asBC_CMPIu: {
                const bool isSigned = (ci.opcode == asBC_CMPi || ci.opcode == asBC_CMPIi);
                const bool isImm = (ci.opcode == asBC_CMPIi || ci.opcode == asBC_CMPIu);
                asmjit::x86::Gp a = cc.new_gp32("inl_ca");
                asmjit::x86::Gp res = cc.new_gp32("inl_cr");
                asmjit::x86::Gp tmp = cc.new_gp32("inl_ct");
                cc.xor_(res, res);
                loadInlInt(a, ReadBcSWordArg0(cip));
                if (isImm) {
                    cc.cmp(a, asmjit::imm(ReadBcIntArg(cip, 1)));
                } else {
                    const short rhs = ReadBcSWordArg1(cip);
                    if (auto rit = inlIntRegs.find(rhs); rit != inlIntRegs.end())
                        cc.cmp(a, rit->second);
                    else
                        cc.cmp(a, inlFpSlot(rhs, 4));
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
                inlVRegValid = false;
                break;
            }
            case asBC_CMPf:
            case asBC_CMPIf: {
                asmjit::x86::Vec a = cc.new_xmm("inl_cfa");
                asmjit::x86::Vec b = cc.new_xmm("inl_cfb");
                asmjit::x86::Gp res = cc.new_gp32("inl_cfr");
                asmjit::x86::Gp tmp = cc.new_gp32("inl_cft");
                asmjit::Label done = cc.new_label();
                loadInlFloat(a, ReadBcSWordArg0(cip));
                if (ci.opcode == asBC_CMPIf) {
                    asmjit::x86::Gp bits = cc.new_gp32("inl_cfib");
                    cc.mov(bits, asmjit::imm(ReadBcDWordArg(cip, 1)));
                    cc.movd(b, bits);
                } else {
                    loadInlFloat(b, ReadBcSWordArg1(cip));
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
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Vec v = cc.new_xmm("inl_itof");
                cc.xorps(v, v);
                cc.cvtsi2ss(v, inlFpSlot(dst, 4));
                cc.movss(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_fTOi: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp v = cc.new_gp32("inl_ftoi");
                cc.cvttss2si(v, inlFpSlot(dst, 4));
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_sbTOi: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp v = cc.new_gp32("inl_sb");
                cc.movsx(v, inlFpSlot(dst, 1));
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_swTOi: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp v = cc.new_gp32("inl_sw");
                cc.movsx(v, inlFpSlot(dst, 2));
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_ubTOi:
            case asBC_iTOb: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp v = cc.new_gp32("inl_ub");
                cc.movzx(v, inlFpSlot(dst, 1));
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_uwTOi:
            case asBC_iTOw: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp v = cc.new_gp32("inl_uw");
                cc.movzx(v, inlFpSlot(dst, 2));
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_LoadThisR: {
                const std::int32_t fieldOff = static_cast<std::int32_t>(ReadBcSWordArg0(cip));
                asmjit::x86::Gp base = inlThisReg;
                if (!hasInlThisReg) {
                    base = cc.new_gp_ptr("inl_lthis");
                    cc.mov(base, inlFpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                }
                if (!inlThisNonNull) {
                    asmjit::Label ok = cc.new_label();
                    cc.test(base, base);
                    cc.jnz(ok);
                    emitFailThrow(&JitChkRef);
                    cc.bind(ok);
                }
                if (k + 1 < ca.insts.size() && !ca.insts[k + 1].isJumpTarget) {
                    const auto& nextCi = ca.insts[k + 1];
                    const asDWORD* nextIp = cbc + nextCi.wordOffset;
                    if (nextCi.opcode == asBC_RDR4 || nextCi.opcode == asBC_WRTV4) {
                        if (nextCi.opcode == asBC_RDR4) {
                            const short dst = ReadBcSWordArg0(nextIp);
                            inlConstInt32.erase(dst);
                            if (auto fit = inlFloatRegs.find(dst); fit != inlFloatRegs.end()) {
                                cc.movss(fit->second, asmjit::x86::dword_ptr(base, fieldOff));
                            } else {
                                asmjit::x86::Gp v = cc.new_gp32("inl_lt_r4");
                                cc.mov(v, asmjit::x86::dword_ptr(base, fieldOff));
                                storeInlAny32(dst, v);
                            }
                        } else {
                            asmjit::x86::Gp v = cc.new_gp32("inl_lt_w4");
                            loadInlAny32(v, ReadBcSWordArg0(nextIp));
                            cc.mov(asmjit::x86::dword_ptr(base, fieldOff), v);
                        }
                        if (!IsValueRegDeadAfter(ca, callee, k + 2)) {
                            inlVRegBase = base;
                            inlVRegOff = fieldOff;
                            inlVRegValid = true;
                        } else {
                            inlVRegValid = false;
                        }
                        ++k;
                        break;
                    }
                }
                inlVRegBase = base;
                inlVRegOff = fieldOff;
                inlVRegValid = true;
                break;
            }
            case asBC_LoadRObjR: {
                const short varOff = ReadBcSWordArg0(cip);
                const std::int32_t fieldOff = static_cast<std::int32_t>(ReadBcSWordArg1(cip));
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_lrobj");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, inlFpSlot(varOff, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                emitFailThrow(&JitChkRef);
                cc.bind(ok);
                if (k + 1 < ca.insts.size() && !ca.insts[k + 1].isJumpTarget) {
                    const auto& nextCi = ca.insts[k + 1];
                    const asDWORD* nextIp = cbc + nextCi.wordOffset;
                    if (nextCi.opcode == asBC_RDR4 || nextCi.opcode == asBC_WRTV4) {
                        if (nextCi.opcode == asBC_RDR4) {
                            const short dst = ReadBcSWordArg0(nextIp);
                            inlConstInt32.erase(dst);
                            if (auto fit = inlFloatRegs.find(dst); fit != inlFloatRegs.end()) {
                                cc.movss(fit->second, asmjit::x86::dword_ptr(p, fieldOff));
                            } else {
                                asmjit::x86::Gp v = cc.new_gp32("inl_lr_r4");
                                cc.mov(v, asmjit::x86::dword_ptr(p, fieldOff));
                                storeInlAny32(dst, v);
                            }
                        } else {
                            asmjit::x86::Gp v = cc.new_gp32("inl_lr_w4");
                            loadInlAny32(v, ReadBcSWordArg0(nextIp));
                            cc.mov(asmjit::x86::dword_ptr(p, fieldOff), v);
                        }
                        if (!IsValueRegDeadAfter(ca, callee, k + 2)) {
                            inlVRegBase = p;
                            inlVRegOff = fieldOff;
                            inlVRegValid = true;
                        } else {
                            inlVRegValid = false;
                        }
                        ++k;
                        break;
                    }
                }
                inlVRegBase = p;
                inlVRegOff = fieldOff;
                inlVRegValid = true;
                break;
            }
            case asBC_LoadVObjR: {
                inlVRegValid = false;
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_lvobj");
                cc.lea(p, inlFpSlot(ReadBcSWordArg0(cip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg1(cip))));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_LDV: {
                inlVRegValid = false;
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_ldv");
                cc.lea(p, inlFpSlot(ReadBcSWordArg0(cip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_LDG: {
                inlVRegValid = false;
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_ldg");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(cip, 1)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_RDR1: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp v = cc.new_gp32("inl_r1v");
                if (inlVRegValid) {
                    cc.movzx(v, asmjit::x86::byte_ptr(inlVRegBase, inlVRegOff));
                } else {
                    asmjit::x86::Gp p = cc.new_gp_ptr("inl_r1p");
                    cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.movzx(v, asmjit::x86::byte_ptr(p));
                }
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_RDR2: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Gp v = cc.new_gp32("inl_r2v");
                if (inlVRegValid) {
                    cc.movzx(v, asmjit::x86::word_ptr(inlVRegBase, inlVRegOff));
                } else {
                    asmjit::x86::Gp p = cc.new_gp_ptr("inl_r2p");
                    cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.movzx(v, asmjit::x86::word_ptr(p));
                }
                cc.mov(inlFpSlot(dst, 4), v);
                break;
            }
            case asBC_RDR4: {
                const short dst = ReadBcSWordArg0(cip);
                inlConstInt32.erase(dst);
                asmjit::x86::Mem mem;
                if (inlVRegValid) {
                    mem = asmjit::x86::dword_ptr(inlVRegBase, inlVRegOff);
                } else {
                    asmjit::x86::Gp p = cc.new_gp_ptr("inl_r4p");
                    cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                    mem = asmjit::x86::dword_ptr(p);
                }
                if (auto fit = inlFloatRegs.find(dst); fit != inlFloatRegs.end()) {
                    cc.movss(fit->second, mem);
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("inl_r4v");
                    cc.mov(v, mem);
                    storeInlAny32(dst, v);
                }
                break;
            }
            case asBC_WRTV1: {
                asmjit::x86::Gp v = cc.new_gp32("inl_w1v");
                cc.movzx(v, inlFpSlot(ReadBcSWordArg0(cip), 1));
                if (inlVRegValid) {
                    cc.mov(asmjit::x86::byte_ptr(inlVRegBase, inlVRegOff), v.r8());
                } else {
                    asmjit::x86::Gp p = cc.new_gp_ptr("inl_w1p");
                    cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.mov(asmjit::x86::byte_ptr(p), v.r8());
                }
                break;
            }
            case asBC_WRTV2: {
                asmjit::x86::Gp v = cc.new_gp32("inl_w2v");
                cc.movzx(v, inlFpSlot(ReadBcSWordArg0(cip), 2));
                if (inlVRegValid) {
                    cc.mov(asmjit::x86::word_ptr(inlVRegBase, inlVRegOff), v.r16());
                } else {
                    asmjit::x86::Gp p = cc.new_gp_ptr("inl_w2p");
                    cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.mov(asmjit::x86::word_ptr(p), v.r16());
                }
                break;
            }
            case asBC_WRTV4: {
                const short src = ReadBcSWordArg0(cip);
                asmjit::x86::Mem mem;
                if (inlVRegValid) {
                    mem = asmjit::x86::dword_ptr(inlVRegBase, inlVRegOff);
                } else {
                    asmjit::x86::Gp p = cc.new_gp_ptr("inl_w4p");
                    cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                    mem = asmjit::x86::dword_ptr(p);
                }
                if (auto fit = inlFloatRegs.find(src); fit != inlFloatRegs.end()) {
                    cc.movss(mem, fit->second);
                } else {
                    asmjit::x86::Gp v = cc.new_gp32("inl_w4v");
                    loadInlAny32(v, src);
                    cc.mov(mem, v);
                }
                break;
            }
            case asBC_INCi: {
                if (inlVRegValid) {
                    cc.inc(asmjit::x86::dword_ptr(inlVRegBase, inlVRegOff));
                } else {
                    asmjit::x86::Gp p = cc.new_gp_ptr("inl_incp");
                    cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.inc(asmjit::x86::dword_ptr(p));
                }
                break;
            }
            case asBC_DECi: {
                if (inlVRegValid) {
                    cc.dec(asmjit::x86::dword_ptr(inlVRegBase, inlVRegOff));
                } else {
                    asmjit::x86::Gp p = cc.new_gp_ptr("inl_decp");
                    cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.dec(asmjit::x86::dword_ptr(p));
                }
                break;
            }
            case asBC_PSF: {
                inlConstInt32.clear();
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_psf");
                cc.lea(p, inlFpSlot(ReadBcSWordArg0(cip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_VAR: {
                asmjit::x86::Gp v = cc.new_gp_ptr("inl_var");
                cc.mov(v, asmjit::imm(static_cast<asPWORD>(static_cast<std::intptr_t>(ReadBcSWordArg0(cip)))));
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), v);
                break;
            }
            case asBC_PshVPtr: {
                const short ptrSlot = ReadBcSWordArg0(cip);
                std::size_t scan = k + 1;
                std::int64_t totalOff = 0;
                std::size_t addSiCount = 0;
                bool okChain = true;
                while (scan < ca.insts.size() && !ca.insts[scan].isJumpTarget && ca.insts[scan].opcode == asBC_ADDSi) {
                    const std::int32_t off =
                        static_cast<std::int32_t>(ReadBcSWordArg0(cbc + ca.insts[scan].wordOffset));
                    if (off < 0 || totalOff + off > INT32_MAX) {
                        okChain = false;
                        break;
                    }
                    totalOff += off;
                    ++addSiCount;
                    ++scan;
                }
                if (okChain && addSiCount >= 1 && scan < ca.insts.size() && !ca.insts[scan].isJumpTarget &&
                    ca.insts[scan].opcode == asBC_PopRPtr) {
                    const std::int32_t fieldOff = static_cast<std::int32_t>(totalOff);
                    asmjit::x86::Gp base;
                    if (ptrSlot == 0 && hasInlThisReg) {
                        base = inlThisReg;
                    } else {
                        base = cc.new_gp_ptr("inl_pvp_b");
                        cc.mov(base, inlFpSlot(ptrSlot, static_cast<std::uint32_t>(kPtrBytes)));
                    }
                    if (!(ptrSlot == 0 && inlThisNonNull)) {
                        asmjit::Label ok = cc.new_label();
                        cc.test(base, base);
                        cc.jnz(ok);
                        emitFailThrow(&JitChkRef);
                        cc.bind(ok);
                    }
                    std::size_t lastIdx = scan;
                    if (scan + 1 < ca.insts.size() && !ca.insts[scan + 1].isJumpTarget) {
                        const auto& rwCi = ca.insts[scan + 1];
                        const asDWORD* rwIp = cbc + rwCi.wordOffset;
                        if (rwCi.opcode == asBC_RDR4 || rwCi.opcode == asBC_WRTV4) {
                            if (rwCi.opcode == asBC_RDR4) {
                                const short dst = ReadBcSWordArg0(rwIp);
                                inlConstInt32.erase(dst);
                                if (auto fit = inlFloatRegs.find(dst); fit != inlFloatRegs.end()) {
                                    cc.movss(fit->second, asmjit::x86::dword_ptr(base, fieldOff));
                                } else {
                                    asmjit::x86::Gp v = cc.new_gp32("inl_pa_r4");
                                    cc.mov(v, asmjit::x86::dword_ptr(base, fieldOff));
                                    storeInlAny32(dst, v);
                                }
                            } else {
                                asmjit::x86::Gp v = cc.new_gp32("inl_pa_w4");
                                loadInlAny32(v, ReadBcSWordArg0(rwIp));
                                cc.mov(asmjit::x86::dword_ptr(base, fieldOff), v);
                            }
                            lastIdx = scan + 1;
                            if (!IsValueRegDeadAfter(ca, callee, lastIdx + 1)) {
                                inlVRegBase = base;
                                inlVRegOff = fieldOff;
                                inlVRegValid = true;
                            } else {
                                inlVRegValid = false;
                            }
                            k = lastIdx;
                            break;
                        }
                    }
                    inlVRegBase = base;
                    inlVRegOff = fieldOff;
                    inlVRegValid = true;
                    k = lastIdx;
                    break;
                }
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_pvp");
                cc.mov(p, inlFpSlot(ptrSlot, static_cast<std::uint32_t>(kPtrBytes)));
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_PshV4: {
                asmjit::x86::Gp v = cc.new_gp32("inl_pv4");
                loadInlAny32(v, ReadBcSWordArg0(cip));
                cc.sub(spPtr, asmjit::imm(4));
                cc.mov(SpSlot(0, 4), v);
                break;
            }
            case asBC_PshC4:
                cc.sub(spPtr, asmjit::imm(4));
                cc.mov(SpSlot(0, 4), asmjit::imm(ReadBcDWordArg(cip, 1)));
                break;
            case asBC_PshNull:
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                break;
            case asBC_PshRPtr: {
                materializeInlVReg();
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_prp");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_PshGPtr: {
                asmjit::x86::Gp gp = cc.new_gp_ptr("inl_pgp");
                asmjit::x86::Gp gv = cc.new_gp_ptr("inl_pgv");
                cc.mov(gp, asmjit::imm(ReadBcPtrArg(cip, 1)));
                cc.mov(gv, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), gv);
                break;
            }
            case asBC_PshG4: {
                asmjit::x86::Gp gp = cc.new_gp_ptr("inl_pg4p");
                asmjit::x86::Gp gv = cc.new_gp32("inl_pg4v");
                cc.mov(gp, asmjit::imm(ReadBcPtrArg(cip, 1)));
                cc.mov(gv, asmjit::x86::dword_ptr(gp));
                cc.sub(spPtr, asmjit::imm(4));
                cc.mov(SpSlot(0, 4), gv);
                break;
            }
            case asBC_PGA: {
                asmjit::x86::Gp gp = cc.new_gp_ptr("inl_pga");
                cc.mov(gp, asmjit::imm(ReadBcPtrArg(cip, 1)));
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), gp);
                break;
            }
            case asBC_PopPtr:
                cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                break;
            case asBC_PopRPtr: {
                inlVRegValid = false;
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_poprp");
                cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_GETREF: {
                const int byteOff = static_cast<int>(ReadBcWordArg0(cip)) * static_cast<int>(kWordBytes);
                asmjit::x86::Gp offR = cc.new_gp_ptr("inl_gr_o");
                asmjit::x86::Gp pR = cc.new_gp_ptr("inl_gr_p");
                if constexpr (kPtrBytes == 8)
                    cc.movsxd(offR, SpSlot(byteOff, 4));
                else
                    cc.mov(offR, SpSlot(byteOff, 4));
                cc.imul(offR, offR, asmjit::imm(-static_cast<std::int32_t>(kWordBytes)));
                cc.lea(pR, asmjit::x86::ptr(fpPtr, offR));
                cc.mov(SpSlot(byteOff, static_cast<std::uint32_t>(kPtrBytes)), pR);
                break;
            }
            case asBC_GETOBJREF: {
                const int byteOff = static_cast<int>(ReadBcWordArg0(cip)) * static_cast<int>(kWordBytes);
                asmjit::x86::Gp offR = cc.new_gp_ptr("inl_gor_o");
                asmjit::x86::Gp vR = cc.new_gp_ptr("inl_gor_v");
                if constexpr (kPtrBytes == 8)
                    cc.movsxd(offR, SpSlot(byteOff, 4));
                else
                    cc.mov(offR, SpSlot(byteOff, 4));
                cc.imul(offR, offR, asmjit::imm(-static_cast<std::int32_t>(kWordBytes)));
                cc.mov(vR, asmjit::x86::ptr(fpPtr, offR, 0, 0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(SpSlot(byteOff, static_cast<std::uint32_t>(kPtrBytes)), vR);
                break;
            }
            case asBC_COPY: {
                const asWORD dwords = ReadBcWordArg0(cip);
                asmjit::x86::Gp d = cc.new_gp_ptr("inl_cpd");
                asmjit::x86::Gp s = cc.new_gp_ptr("inl_cps");
                asmjit::Label ok = cc.new_label();
                asmjit::Label err = cc.new_label();
                cc.mov(d, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(s, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(d, d);
                cc.jz(err);
                cc.test(s, s);
                cc.jnz(ok);
                cc.bind(err);
                emitFailThrow(&JitChkRef);
                cc.bind(ok);
                cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                for (asWORD w = 0; w < dwords; ++w) {
                    asmjit::x86::Gp tmp = cc.new_gp32("inl_cpw");
                    cc.mov(tmp, asmjit::x86::dword_ptr(s, static_cast<std::int32_t>(w * 4)));
                    cc.mov(asmjit::x86::dword_ptr(d, static_cast<std::int32_t>(w * 4)), tmp);
                }
                break;
            }
            case asBC_ADDSi: {
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_addsi");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                emitFailThrow(&JitChkRef);
                cc.bind(ok);
                cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg0(cip))));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_RDSPtr: {
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_rds");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                emitFailThrow(&JitChkRef);
                cc.bind(ok);
                cc.mov(p, asmjit::x86::ptr(p, 0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_CHKREF:
            case asBC_ChkNullS:
            case asBC_ChkRefS: {
                const int byteOff = (ci.opcode == asBC_CHKREF)
                                        ? 0
                                        : static_cast<int>(ReadBcWordArg0(cip)) * static_cast<int>(kWordBytes);
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_chk");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, SpSlot(byteOff, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                emitFailThrow(ci.opcode == asBC_ChkNullS ? &JitChkNullS : &JitChkRef);
                cc.bind(ok);
                break;
            }
            case asBC_ChkNullV: {
                const short slot = ReadBcSWordArg0(cip);
                const bool provenNonNull = (slot == 0 && inlThisNonNull) ||
                                           std::any_of(plan.evParams.begin(), plan.evParams.end(),
                                                       [slot](const InlineEvParam& ep) { return ep.slot == slot; });
                if (provenNonNull) {
                    break;
                }
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_chkv");
                asmjit::Label ok = cc.new_label();
                cc.mov(p, inlFpSlot(slot, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jnz(ok);
                emitFailThrow(&JitChkNullV);
                cc.bind(ok);
                break;
            }
            case asBC_FREE: {
                const short varOff = ReadBcSWordArg0(cip);
                const auto fit = plan.freeObjTypeByInst.find(k);
                if (fit == plan.freeObjTypeByInst.end()) {
                    emitFailThrow(&JitChkRef);
                    break;
                }
                asmjit::x86::Gp p = cc.new_gp_ptr("inl_frp");
                asmjit::Label doneFree = cc.new_label();
                cc.mov(p, inlFpSlot(varOff, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(p, p);
                cc.jz(doneFree);
                cc.mov(inlFpSlot(varOff, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                cc.sub(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                       asmjit::imm(1));
                cc.jnz(doneFree);
                cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                       asmjit::imm(1));
                asmjit::InvokeNode* relCall = nullptr;
                cc.invoke(asmjit::Out(relCall), asmjit::imm(&JitReleaseObject),
                          asmjit::FuncSignature::build<void, asSVMRegisters*, void*, asPWORD>());
                relCall->set_arg(0, regsPtr);
                relCall->set_arg(1, p);
                relCall->set_arg(2, asmjit::imm(fit->second));
                cc.bind(doneFree);
                break;
            }
            case asBC_CmpPtr: {
                asmjit::x86::Gp a = cc.new_gp_ptr("inl_cmpp");
                asmjit::x86::Gp res = cc.new_gp32("inl_cppr");
                asmjit::x86::Gp tmp = cc.new_gp32("inl_cppt");
                cc.xor_(res, res);
                cc.mov(a, inlFpSlot(ReadBcSWordArg0(cip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.cmp(a, inlFpSlot(ReadBcSWordArg1(cip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(tmp, asmjit::imm(-1));
                cc.cmovb(res, tmp);
                cc.mov(tmp, asmjit::imm(1));
                cc.cmova(res, tmp);
                cc.mov(RegPtr(kRegValueRegister, 4), res);
                inlVRegValid = false;
                break;
            }
            default:
                emitFailThrow(&JitChkRef);
                break;
            }
        }

        cc.bind(inlineDone);
        inlVRegValid = false;
        if (!skipInlFrame) {
            cc.mov(fpPtr, savedFp);
        }
        if (depth == 0) {
            if (!plan.noCallerStackEscape) {
                cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), savedFp);
                cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
                ReloadAllRegsFromFrame();
            }
        }
    }

    bool TryEmitInlinedCall(std::size_t /*index*/, const asDWORD* ip, const asDWORD* nextIp, asDWORD funcId,
                            asCScriptFunction* callee) {
        InlineCalleePlan plan;
        if (!AnalyzeInlineCallee(callee, 0, nullptr, plan)) {
            return false;
        }
        std::unordered_map<short, std::int32_t> seedConst;
        if (!callee->DoesReturnOnStack()) {
            const int argWords = callee->GetSpaceNeededForArguments() + (callee->objectType != nullptr ? kPtrWords : 0);
            int curWord = 0;
            for (std::size_t k = vStack.size(); k > 0 && curWord < argWords; --k) {
                const VStackItem& it = vStack[k - 1];
                const int w = ItemSizeBytes(it) / 4;
                if (w == 1) {
                    if (it.kind == VStackKind::PshC4) {
                        seedConst[static_cast<short>(-curWord)] = static_cast<std::int32_t>(it.imm32);
                    } else if (it.kind == VStackKind::PshV4) {
                        if (auto cit = bbConstInt32.find(it.slot); cit != bbConstInt32.end()) {
                            seedConst[static_cast<short>(-curWord)] = static_cast<std::int32_t>(cit->second);
                        }
                    }
                }
                curWord += w;
            }
        }
        const auto* seedPtr = seedConst.empty() ? nullptr : &seedConst;
        MaterializeVReg();
        FlushVStack();
        if (!plan.evParams.empty()) {
            asmjit::Label fallback = cc.new_label();
            asmjit::Label done = cc.new_label();
            for (auto& ep : plan.evParams) {
                asmjit::x86::Gp wrap = cc.new_gp_ptr("inl_evw");
                ep.rawReg = cc.new_gp_ptr("inl_evr");
                cc.mov(wrap, SpSlot((-ep.slot) * static_cast<int>(kWordBytes), static_cast<std::uint32_t>(kPtrBytes)));
                if (ep.writes && !config.entVars.unchecked) {
                    asmjit::x86::Gp st = cc.new_gp32("inl_evs");
                    EmitEntVarsCheckRaw(wrap, ep.rawReg, &st, fallback);
                    cc.cmp(st, asmjit::imm(2));
                    cc.jl(fallback);
                } else {
                    EmitEntVarsCheckRaw(wrap, ep.rawReg, nullptr, fallback);
                }
            }
            if (!plan.noCallerStackEscape) {
                SyncAllRegsToFrame();
            }
            EmitInlinedBody(plan, callee, ip, 0, {}, {}, {}, false, nullptr, seedPtr);
            ClearVReg();
            hooks->registerInlineDep(hooks->userData, callee, func);
            ++stats.inlinedCallees;
            cc.jmp(done);

            cc.bind(fallback);
            SyncAllRegsToFrame();
            cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
            cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
            asmjit::InvokeNode* call = nullptr;
            cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallScriptFunc),
                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
            call->set_arg(0, regsPtr);
            call->set_arg(1, asmjit::imm(nextIp));
            call->set_arg(2, asmjit::imm(funcId));
            cc.jmp(exitLabel);
            cc.bind(done);
            return true;
        }
        if (!plan.noCallerStackEscape) {
            SyncAllRegsToFrame();
        }
        EmitInlinedBody(plan, callee, ip, 0, {}, {}, {}, false, nullptr, seedPtr);
        ClearVReg();
        hooks->registerInlineDep(hooks->userData, callee, func);
        ++stats.inlinedCallees;
        return true;
    }

    bool EmitCallScriptOptimized(std::size_t index, const asDWORD* ip, const asDWORD* nextIp, asDWORD funcId) {
        asCScriptFunction* callee = (engine != nullptr && funcId < engine->scriptFunctions.GetLength())
                                        ? engine->scriptFunctions[funcId]
                                        : nullptr;
        if (callee != nullptr && TryEmitInlinedCall(index, ip, nextIp, funcId, callee)) {
            return true;
        }
        if (callee != nullptr && callee != func && hooks != nullptr && hooks->lookupThinCall != nullptr &&
            hooks->registerInlineDep != nullptr) {
            ThinCallTarget tgt;
            if (hooks->lookupThinCall(hooks->userData, callee, tgt)) {
                const std::size_t expectedItems = (tgt.hasObj ? 1u : 0u) + static_cast<std::size_t>(tgt.argCount);
                bool canUseVStack = false;
                if (vStack.size() >= expectedItems) {
                    canUseVStack = true;
                    const std::size_t base = vStack.size() - expectedItems;
                    for (std::size_t k = 0; k < tgt.argCount; ++k) {
                        const auto kd = vStack[base + k].kind;
                        if (kd != VStackKind::PshV4 && kd != VStackKind::PshC4) {
                            canUseVStack = false;
                            break;
                        }
                    }
                    if (canUseVStack && tgt.hasObj) {
                        const auto okd = vStack.back().kind;
                        if (okd != VStackKind::PshVPtr && okd != VStackKind::PshNull && okd != VStackKind::PGA &&
                            okd != VStackKind::PshGPtr) {
                            canUseVStack = false;
                        }
                    }
                }
                if (canUseVStack || vStack.empty()) {
                    if (canUseVStack && vStack.size() > expectedItems) {
                        const std::size_t prefixCount = vStack.size() - expectedItems;
                        int totalBytes = 0;
                        for (std::size_t k = 0; k < prefixCount; ++k) {
                            totalBytes += ItemSizeBytes(vStack[k]);
                        }
                        cc.sub(spPtr, asmjit::imm(totalBytes));
                        int curOff = 0;
                        for (std::size_t k = prefixCount; k > 0; --k) {
                            if (vStack[k - 1].kind == VStackKind::PshRPtr) {
                                MaterializeVReg();
                            }
                            EmitMaterializeItem(vStack[k - 1], curOff);
                            curOff += ItemSizeBytes(vStack[k - 1]);
                        }
                        vStack.erase(vStack.begin(), vStack.begin() + static_cast<std::ptrdiff_t>(prefixCount));
                    }
                    asmjit::x86::Gp objReg = cc.new_gp_ptr("t2_tc_obj");
                    asmjit::x86::Gp a0 = cc.new_gp32("t2_tc_a0");
                    asmjit::x86::Gp a1 = cc.new_gp32("t2_tc_a1");
                    if (canUseVStack) {
                        const std::size_t base = 0;
                        if (tgt.hasObj) {
                            const VStackItem objIt = vStack.back();
                            if (objIt.kind == VStackKind::PshVPtr) {
                                cc.mov(objReg, FpSlot(objIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                            } else if (objIt.kind == VStackKind::PshNull) {
                                cc.xor_(objReg, objReg);
                            } else if (objIt.kind == VStackKind::PGA) {
                                cc.mov(objReg, asmjit::imm(objIt.ptr));
                            } else {
                                asmjit::x86::Gp gp = cc.new_gp_ptr("t2_tc_gp");
                                cc.mov(gp, asmjit::imm(objIt.ptr));
                                cc.mov(objReg, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
                            }
                        } else {
                            cc.xor_(objReg, objReg);
                        }
                        for (std::uint8_t k = 0; k < tgt.argCount; ++k) {
                            const VStackItem ait = vStack[base + (tgt.argCount - 1u - k)];
                            asmjit::x86::Gp dst = (k == 0) ? a0 : a1;
                            if (ait.kind == VStackKind::PshC4) {
                                cc.mov(dst, asmjit::imm(tgt.argIsBool[k] ? (ait.imm32 & 1u) : ait.imm32));
                            } else {
                                LoadAny32(dst, ait.slot);
                                if (tgt.argIsBool[k]) {
                                    cc.and_(dst, asmjit::imm(1u));
                                }
                            }
                        }
                        vStack.clear();
                    } else {
                        int off = 0;
                        if (tgt.hasObj) {
                            cc.mov(objReg, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                            off = static_cast<int>(kPtrBytes);
                        } else {
                            cc.xor_(objReg, objReg);
                        }
                        if (tgt.argCount >= 1) {
                            cc.mov(a0, SpSlot(off, 4));
                            if (tgt.argIsBool[0]) {
                                cc.and_(a0, asmjit::imm(1u));
                            }
                            off += 4;
                        }
                        if (tgt.argCount >= 2) {
                            cc.mov(a1, SpSlot(off, 4));
                            if (tgt.argIsBool[1]) {
                                cc.and_(a1, asmjit::imm(1u));
                            }
                            off += 4;
                        }
                        if (off > 0) {
                            cc.add(spPtr, asmjit::imm(off));
                        }
                    }
                    if (tgt.hasObj) {
                        asmjit::Label okObj = cc.new_label();
                        asmjit::Label nullObjStub = AddColdStub([this, ip]() {
                            FlushVmStateForThrow();
                            asmjit::InvokeNode* nCall = nullptr;
                            cc.invoke(asmjit::Out(nCall), asmjit::imm(&JitChkRef),
                                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                            nCall->set_arg(0, regsPtr);
                            nCall->set_arg(1, asmjit::imm(ip));
                            cc.jmp(exitLabel);
                        });
                        cc.test(objReg, objReg);
                        cc.jnz(okObj);
                        cc.jmp(nullObjStub);
                        cc.bind(okObj);
                    }
                    if (tgt.thinVoidFn != nullptr && tgt.argCount == 0 && !tgt.returnsValue) {
                        asmjit::InvokeNode* tCall = nullptr;
                        cc.invoke(asmjit::Out(tCall), asmjit::imm(tgt.thinVoidFn),
                                  asmjit::FuncSignature::build<void, void*>());
                        tCall->set_arg(0, objReg);
                        ClearVReg();
                    } else if (tgt.thinCallFn != nullptr) {
                        if (tgt.argCount < 1) {
                            cc.xor_(a0, a0);
                        }
                        if (tgt.argCount < 2) {
                            cc.xor_(a1, a1);
                        }
                        asmjit::x86::Gp rGp = cc.new_gp32("t2_tc_ret");
                        asmjit::InvokeNode* tCall = nullptr;
                        cc.invoke(asmjit::Out(tCall), asmjit::imm(tgt.thinCallFn),
                                  asmjit::FuncSignature::build<std::uint32_t, void*, std::uint32_t, std::uint32_t>());
                        tCall->set_arg(0, objReg);
                        tCall->set_arg(1, a0);
                        tCall->set_arg(2, a1);
                        tCall->set_ret(0, rGp);
                        if (tgt.returnsValue) {
                            if (tgt.returnsFloat) {
                                asmjit::x86::Vec fRet = cc.new_xmm("t2_tc_fret");
                                cc.movd(fRet, rGp);
                                SetVRegFloat32(fRet);
                            } else {
                                SetVRegInt32(rGp);
                            }
                        } else {
                            ClearVReg();
                        }
                    }
                    hooks->registerInlineDep(hooks->userData, callee, func);
                    ++stats.directJitCalls;
                    return true;
                }
            }
        }
        FlushVmState();
        if (callee != nullptr && IsDirectJitScriptEligible(callee) && hooks != nullptr &&
            hooks->registerInlineDep != nullptr) {
            hooks->registerInlineDep(hooks->userData, callee, func);
            asmjit::Label slow = cc.new_label();
            asmjit::Label done = cc.new_label();

            asmjit::x86::Gp calleeFnReg = cc.new_gp_ptr("t2_cs_cfn");
            asmjit::x86::Gp sdata = cc.new_gp_ptr("t2_cs_sd");
            asmjit::x86::Gp jitPtr = cc.new_gp_ptr("t2_cs_jit");
            asmjit::x86::Gp lazyPtr = cc.new_gp_ptr("t2_cs_lazy");
            cc.mov(calleeFnReg, asmjit::imm(callee));
            cc.mov(sdata, asmjit::imm(callee->scriptData));
            cc.mov(jitPtr, asmjit::x86::ptr(sdata, static_cast<std::int32_t>(kScriptDataJitFunction),
                                            static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(jitPtr, jitPtr);
            cc.jz(slow);
            cc.mov(lazyPtr, asmjit::imm(&AsmJitCompiler::LazyCompileTrampoline));
            cc.cmp(jitPtr, lazyPtr);
            cc.je(slow);

            asmjit::x86::Gp varSp = cc.new_gp32("t2_cs_vsp");
            asmjit::x86::Gp stNeed = cc.new_gp32("t2_cs_sn");
            asmjit::x86::Gp bcArr = cc.new_gp_ptr("t2_cs_bc");
            cc.mov(varSp, asmjit::imm(callee->scriptData->variableSpace));
            cc.mov(stNeed, asmjit::imm(static_cast<asDWORD>(callee->scriptData->stackNeeded)));
            cc.mov(bcArr, asmjit::x86::ptr(sdata, static_cast<std::int32_t>(kScriptDataByteCodeArray),
                                           static_cast<std::uint32_t>(kPtrBytes)));
            EmitDirectJitCallFastBody(calleeFnReg, jitPtr, varSp, stNeed, bcArr, nextIp, slow, done);

            cc.bind(slow);
            asmjit::InvokeNode* call = nullptr;
            cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallScriptFunc),
                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
            call->set_arg(0, regsPtr);
            call->set_arg(1, asmjit::imm(nextIp));
            call->set_arg(2, asmjit::imm(funcId));
            cc.jmp(exitLabel);
            cc.bind(done);
            ++stats.directJitCalls;
            return true;
        }
        asmjit::InvokeNode* call = nullptr;
        cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallScriptFunc),
                  asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, regsPtr);
        call->set_arg(1, asmjit::imm(nextIp));
        call->set_arg(2, asmjit::imm(funcId));
        cc.jmp(exitLabel);
        lastWasExit = true;
        return true;
    }

    struct PolyInlineArm {
        asCObjectType* subType = nullptr;
        asCScriptFunction* target = nullptr;
        InlineCalleePlan plan;
    };

    bool CollectPolyInlineArms(asCScriptFunction* intfFunc, bool requirePureNoCalls,
                               std::vector<PolyInlineArm>& outArms) const {
        outArms.clear();
        if (!config.enablePolyInline || engine == nullptr || intfFunc == nullptr ||
            (intfFunc->funcType != asFUNC_VIRTUAL && intfFunc->funcType != asFUNC_SCRIPT &&
             intfFunc->funcType != asFUNC_INTERFACE) ||
            intfFunc->objectType == nullptr || intfFunc->vfTableIdx < 0 || hooks == nullptr ||
            hooks->registerInlineDep == nullptr) {
            return false;
        }
        constexpr std::size_t kMaxPolyWays = 4;
        constexpr std::size_t kMaxPolyTotalInsts = 320;
        asCObjectType* baseOt = intfFunc->objectType;
        const bool isInterface = (intfFunc->funcType == asFUNC_INTERFACE);
        auto resolveTarget = [&](asCObjectType* sub) -> asCScriptFunction* {
            if (sub == nullptr || sub->IsInterface()) {
                return nullptr;
            }
            asUINT vidx = 0;
            if (isInterface) {
                bool found = false;
                for (asUINT k = 0; k < sub->interfaces.GetLength(); ++k) {
                    if (sub->interfaces[k] == baseOt) {
                        vidx = sub->interfaceVFTOffsets[k] + static_cast<asUINT>(intfFunc->vfTableIdx);
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    return nullptr;
                }
            } else {
                if (sub != baseOt && !sub->DerivesFrom(baseOt)) {
                    return nullptr;
                }
                vidx = static_cast<asUINT>(intfFunc->vfTableIdx);
            }
            if (vidx >= sub->virtualFunctionTable.GetLength()) {
                return nullptr;
            }
            return sub->virtualFunctionTable[vidx];
        };

        std::vector<asCObjectType*> derivedCandidates;
        std::vector<asCObjectType*> baseCandidates;
        auto* callerImpl = static_cast<asCScriptFunction*>(func);
        auto collectFromModule = [&](asCModule* mod) {
            if (mod == nullptr) {
                return;
            }
            for (asUINT ci = 0; ci < mod->m_classTypes.GetLength(); ++ci) {
                asCObjectType* ot = mod->m_classTypes[ci];
                if (ot == nullptr || ot->IsInterface() || (ot->flags & asOBJ_SCRIPT_OBJECT) == 0) {
                    continue;
                }
                if (isInterface) {
                    if (ot->Implements(baseOt)) {
                        derivedCandidates.push_back(ot);
                    }
                } else if (ot == baseOt) {
                    baseCandidates.push_back(ot);
                } else if (ot->DerivesFrom(baseOt)) {
                    derivedCandidates.push_back(ot);
                }
            }
        };
        if (callerImpl != nullptr && callerImpl->module != nullptr) {
            collectFromModule(callerImpl->module);
        }
        for (asUINT mi = 0; mi < engine->scriptModules.GetLength(); ++mi) {
            asCModule* mod = engine->scriptModules[mi];
            if (callerImpl != nullptr && mod == callerImpl->module) {
                continue;
            }
            collectFromModule(mod);
        }

        std::size_t totalInsts = 0;
        auto tryAdd = [&](asCObjectType* sub) {
            if (outArms.size() >= kMaxPolyWays) {
                return;
            }
            for (const auto& ex : outArms) {
                if (ex.subType == sub) {
                    return;
                }
            }
            asCScriptFunction* target = resolveTarget(sub);
            if (target == nullptr || target == func) {
                return;
            }
            InlineCalleePlan plan;
            if (!AnalyzeInlineCallee(target, 0, sub, plan)) {
                return;
            }
            if (requirePureNoCalls) {
                if (!plan.noCallerStackEscape || !plan.evParams.empty()) {
                    return;
                }
                for (const auto& ci : plan.ca.insts) {
                    if (ci.opcode == asBC_CALL || ci.opcode == asBC_CALLSYS || ci.opcode == asBC_CALLINTF ||
                        ci.opcode == asBC_CALLBND || ci.opcode == asBC_CallPtr || ci.opcode == asBC_Thiscall1 ||
                        ci.opcode == asBC_ALLOC || ci.opcode == asBC_FREE || ci.opcode == asBC_REFCPY ||
                        ci.opcode == asBC_RefCpyV || ci.opcode == asBC_CpyVtoG4 || ci.opcode == asBC_SetG4) {
                        return;
                    }
                }
            }
            if (totalInsts + plan.ca.insts.size() > kMaxPolyTotalInsts) {
                return;
            }
            totalInsts += plan.ca.insts.size();
            outArms.push_back(PolyInlineArm{sub, target, std::move(plan)});
        };
        for (asCObjectType* sub : derivedCandidates) {
            tryAdd(sub);
        }
        for (asCObjectType* sub : baseCandidates) {
            tryAdd(sub);
        }
        if (hooks != nullptr && hooks->getObservedReceiverFreq != nullptr && outArms.size() > 1) {
            std::stable_sort(outArms.begin(), outArms.end(), [&](const PolyInlineArm& a, const PolyInlineArm& b) {
                return hooks->getObservedReceiverFreq(hooks->userData, func, a.subType) >
                       hooks->getObservedReceiverFreq(hooks->userData, func, b.subType);
            });
        }
        return !outArms.empty();
    }

    bool TryEmitArrayHandleIdiom(std::size_t startIdx, std::size_t& outEndIdx) {
        ArrayHandleIdiom idiom;
        if (!MatchArrayHandleIdiom(startIdx, analysis.insts.size() - 1, idiom)) {
            return false;
        }
        if (vStack.size() < 2) {
            return false;
        }
        const VStackItem arrIt = vStack[vStack.size() - 1];
        const VStackItem idxIt = vStack[vStack.size() - 2];
        const bool supportedArr =
            (arrIt.kind == VStackKind::PshVPtr || arrIt.kind == VStackKind::PGA || arrIt.kind == VStackKind::PshGPtr);
        if (!supportedArr || (idxIt.kind != VStackKind::PshV4 && idxIt.kind != VStackKind::PshC4)) {
            return false;
        }
        std::vector<PolyInlineArm> arms;
        if (!CollectPolyInlineArms(idiom.intfFunc, true, arms)) {
            return false;
        }
        const asDWORD* refCpyIp = bc + analysis.insts[startIdx].wordOffset;
        const asDWORD* callIntfIp = bc + analysis.insts[idiom.callIntfIdx].wordOffset;
        vStack.resize(vStack.size() - 2);
        bool allHaveObj = true;
        const int commonArgWords =
            !arms.empty() && arms[0].target != nullptr ? arms[0].target->GetSpaceNeededForArguments() : -1;
        for (const auto& arm : arms) {
            if (arm.target == nullptr || arm.target->objectType == nullptr ||
                arm.target->GetSpaceNeededForArguments() != commonArgWords) {
                allHaveObj = false;
                break;
            }
        }
        bool useDirectArgs = false;
        std::vector<VStackItem> directArgs;
        if (allHaveObj && commonArgWords >= 0 && static_cast<std::size_t>(commonArgWords) == vStack.size()) {
            useDirectArgs = true;
            for (const auto& it : vStack) {
                if (it.kind != VStackKind::PshV4 && it.kind != VStackKind::PshC4) {
                    useDirectArgs = false;
                    break;
                }
            }
            if (useDirectArgs) {
                directArgs = vStack;
                vStack.clear();
            }
        }
        MaterializeVReg();
        if (!useDirectArgs) {
            FlushVStack();
        }

        HoistedArrayKey arrKey;
        if (arrIt.kind == VStackKind::PshVPtr) {
            arrKey = HoistedArrayKey{HoistedArrayKind::LocalSlot, arrIt.slot, 0};
        } else if (arrIt.kind == VStackKind::PGA) {
            arrKey = HoistedArrayKey{HoistedArrayKind::GlobalObj, 0, arrIt.ptr};
        } else {
            arrKey = HoistedArrayKey{HoistedArrayKind::GlobalHandle, 0, arrIt.ptr};
        }
        const HoistedArrayState* hs = config.enableArrayLicm ? FindHoistedArray(startIdx, arrKey) : nullptr;

        asmjit::Label coldFallback = AddColdStub([this, startIdx, refCpyIp, arrIt, idxIt, useDirectArgs, directArgs]() {
            EmitObsEvent(JitExecEventKind::FallbackBail, static_cast<std::uint32_t>(startIdx),
                         static_cast<std::uint16_t>(analysis.insts[startIdx].opcode),
                         JitFallbackReason::SpeculativeGuardColdBail);
            std::vector<VStackItem> restoreItems;
            if (useDirectArgs) {
                restoreItems.insert(restoreItems.end(), directArgs.begin(), directArgs.end());
            }
            restoreItems.push_back(idxIt);
            restoreItems.push_back(arrIt);
            int totalBytes = 0;
            for (const auto& it : restoreItems) {
                totalBytes += ItemSizeBytes(it);
            }
            cc.sub(spPtr, asmjit::imm(totalBytes));
            int curOff = 0;
            for (std::size_t ri = restoreItems.size(); ri > 0; --ri) {
                EmitMaterializeItem(restoreItems[ri - 1], curOff);
                curOff += ItemSizeBytes(restoreItems[ri - 1]);
            }
            SyncAllRegsToFrame();
            cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
            cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
            asmjit::x86::Gp ipReg = cc.new_gp_ptr("ahi_ip");
            cc.mov(ipReg, asmjit::imm(refCpyIp));
            cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), ipReg);
            cc.jmp(exitLabel);
        });
        asmjit::Label done = cc.new_label();

        // Guard that reused temporary handle slots are empty before skipping RefCpyV/FREE.
        cc.cmp(FpSlot(idiom.tempArrSlot, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
        cc.jne(coldFallback);
        cc.cmp(FpSlot(idiom.tempElemSlot, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
        cc.jne(coldFallback);

        asmjit::x86::Gp idx = cc.new_gp32("ahi_idx");
        if (idxIt.kind == VStackKind::PshC4) {
            cc.mov(idx, asmjit::imm(idxIt.imm32));
        } else {
            LoadIntVal(idx, idxIt.slot);
        }
        asmjit::x86::Gp dataPtr = cc.new_gp_ptr("ahi_data");
        if (hs != nullptr) {
            cc.cmp(idx, hs->countReg);
            cc.jae(coldFallback);
            cc.mov(dataPtr, hs->dataReg);
        } else {
            asmjit::x86::Gp aPtr = cc.new_gp_ptr("ahi_aptr");
            asmjit::x86::Gp buf = cc.new_gp_ptr("ahi_buf");
            asmjit::x86::Gp cnt = cc.new_gp32("ahi_cnt");
            if (arrIt.kind == VStackKind::PshVPtr) {
                cc.mov(aPtr, FpSlot(arrIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
            } else if (arrIt.kind == VStackKind::PGA) {
                cc.mov(aPtr, asmjit::imm(arrIt.ptr));
            } else {
                asmjit::x86::Gp gp = cc.new_gp_ptr("ahi_agp");
                cc.mov(gp, asmjit::imm(arrIt.ptr));
                cc.mov(aPtr, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
            }
            cc.test(aPtr, aPtr);
            cc.jz(coldFallback);
            cc.mov(buf, asmjit::x86::ptr(aPtr, static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                         static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(buf, buf);
            cc.jz(coldFallback);
            cc.mov(cnt, asmjit::x86::dword_ptr(buf, static_cast<std::int32_t>(config.arrayAccess.countOffset)));
            cc.cmp(idx, cnt);
            cc.jae(coldFallback);
            cc.lea(dataPtr, asmjit::x86::ptr(buf, static_cast<std::int32_t>(config.arrayAccess.dataOffset)));
        }

        asmjit::x86::Gp idxZ = cc.new_gp_ptr("ahi_iz");
        if constexpr (kPtrBytes == 8) {
            cc.mov(idxZ.r32(), idx);
        } else {
            cc.mov(idxZ, idx);
        }
        asmjit::x86::Gp elem = cc.new_gp_ptr("ahi_elem");
        const int pShift = (kPtrBytes == 8) ? 3 : 2;
        cc.mov(elem, asmjit::x86::ptr(dataPtr, idxZ, pShift, 0, static_cast<std::uint32_t>(kPtrBytes)));
        cc.test(elem, elem);
        cc.jz(coldFallback);

        asmjit::x86::Gp ot = cc.new_gp_ptr("ahi_ot");
        cc.mov(ot, asmjit::x86::ptr(elem, static_cast<std::int32_t>(kScriptObjObjType),
                                    static_cast<std::uint32_t>(kPtrBytes)));
        std::vector<asmjit::Label> armLabels(arms.size());
        asmjit::Label typeMissFallback = AddColdStub([this, coldFallback]() {
            if (hooks != nullptr && hooks->notifyAdaptiveGuardMiss != nullptr) {
                asmjit::InvokeNode* gmCall = nullptr;
                cc.invoke(asmjit::Out(gmCall), asmjit::imm(hooks->notifyAdaptiveGuardMiss),
                          asmjit::FuncSignature::build<void, void*, asIScriptFunction*, std::uint32_t>());
                gmCall->set_arg(0, asmjit::imm(hooks->userData));
                gmCall->set_arg(1, asmjit::imm(func));
                gmCall->set_arg(2, asmjit::imm(hooks->codeGeneration));
            }
            cc.jmp(coldFallback);
        });
        for (std::size_t w = 0; w < arms.size(); ++w) {
            armLabels[w] = cc.new_label();
            asmjit::x86::Gp gExp = cc.new_gp_ptr("ahi_exp");
            cc.mov(gExp, asmjit::imm(arms[w].subType));
            cc.cmp(ot, gExp);
            cc.je(armLabels[w]);
        }
        cc.jmp(typeMissFallback);

        for (std::size_t sk = startIdx + 1; sk <= idiom.endIdx; ++sk) {
            if (analysis.insts[sk].hasJitEntry) {
                const asDWORD* nextSkipIp = bc + analysis.insts[sk].wordOffset + analysis.insts[sk].sizeWords;
                coldStubs.push_back(
                    ColdStub{instLabels[sk], [this, nextSkipIp]() {
                                 asmjit::x86::Gp skIp = cc.new_gp_ptr("ahi_skip_ip");
                                 cc.mov(skIp, asmjit::imm(nextSkipIp));
                                 cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), skIp);
                                 cc.jmp(exitLabel);
                             }});
            }
        }

        for (std::size_t w = 0; w < arms.size(); ++w) {
            cc.bind(armLabels[w]);
            EmitObsEvent(JitExecEventKind::SpeculativeHit, static_cast<std::uint32_t>(idiom.callIntfIdx),
                         static_cast<std::uint16_t>(asBC_CALLINTF));
            if (arms[w].target->objectType != nullptr) {
                EmitInlinedBody(arms[w].plan, arms[w].target, callIntfIp, 0, {}, {}, elem, true,
                                useDirectArgs ? &directArgs : nullptr);
            } else {
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), elem);
                EmitInlinedBody(arms[w].plan, arms[w].target, callIntfIp, 0);
            }
            hooks->registerInlineDep(hooks->userData, arms[w].target, func);
            if (hooks->registerInlineModuleDep != nullptr && arms[w].subType->module != nullptr) {
                hooks->registerInlineModuleDep(hooks->userData, arms[w].subType->module, func);
            }
            if (arms[w].subType->beh.factories.GetLength() > 0) {
                const int facId = arms[w].subType->beh.factories[0];
                if (facId >= 0 && static_cast<asUINT>(facId) < engine->scriptFunctions.GetLength() &&
                    engine->scriptFunctions[facId] != nullptr) {
                    hooks->registerInlineDep(hooks->userData, engine->scriptFunctions[facId], func);
                }
            }
            ++stats.inlinedCallees;
            if (w + 1 < arms.size()) {
                cc.jmp(done);
            }
        }
        cc.bind(done);
        if (idiom.hasCpyRtoV4) {
            const short s = idiom.cpyDstSlot;
            if (auto it = intRegs.find(s); it != intRegs.end()) {
                cc.mov(it->second, RegPtr(kRegValueRegister, 4));
            } else if (auto fit = floatRegs.find(s); fit != floatRegs.end()) {
                cc.movss(fit->second, RegPtr(kRegValueRegister, 4));
            } else {
                asmjit::x86::Gp tv = cc.new_gp32("ahi_rv");
                cc.mov(tv, RegPtr(kRegValueRegister, 4));
                cc.mov(FpSlot(s, 4), tv);
            }
        }
        ClearVReg();
        outEndIdx = idiom.endIdx;
        return true;
    }

    void EmitCallIntfPic(std::size_t index, const asDWORD* ip, const asDWORD* nextIp, asDWORD funcId) {
        asCScriptFunction* intfFunc = (engine != nullptr && funcId < engine->scriptFunctions.GetLength())
                                          ? engine->scriptFunctions[funcId]
                                          : nullptr;
        if (config.enablePolyInline && engine != nullptr && intfFunc != nullptr &&
            (intfFunc->funcType == asFUNC_VIRTUAL || intfFunc->funcType == asFUNC_SCRIPT ||
             intfFunc->funcType == asFUNC_INTERFACE) &&
            intfFunc->objectType != nullptr && intfFunc->vfTableIdx >= 0 && hooks != nullptr &&
            hooks->registerInlineDep != nullptr) {
            constexpr std::size_t kMaxPolyWays = 4;
            constexpr std::size_t kMaxPolyTotalInsts = 320;
            struct PolyArm {
                asCObjectType* subType = nullptr;
                asCScriptFunction* target = nullptr;
                InlineCalleePlan plan;
            };
            asCObjectType* baseOt = intfFunc->objectType;
            const bool isInterface = (intfFunc->funcType == asFUNC_INTERFACE);
            auto resolveTarget = [&](asCObjectType* sub) -> asCScriptFunction* {
                if (sub == nullptr || sub->IsInterface()) {
                    return nullptr;
                }
                asUINT vidx = 0;
                if (isInterface) {
                    bool found = false;
                    for (asUINT k = 0; k < sub->interfaces.GetLength(); ++k) {
                        if (sub->interfaces[k] == baseOt) {
                            vidx = sub->interfaceVFTOffsets[k] + static_cast<asUINT>(intfFunc->vfTableIdx);
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        return nullptr;
                    }
                } else {
                    if (sub != baseOt && !sub->DerivesFrom(baseOt)) {
                        return nullptr;
                    }
                    vidx = static_cast<asUINT>(intfFunc->vfTableIdx);
                }
                if (vidx >= sub->virtualFunctionTable.GetLength()) {
                    return nullptr;
                }
                return sub->virtualFunctionTable[vidx];
            };

            std::vector<asCObjectType*> derivedCandidates;
            std::vector<asCObjectType*> baseCandidates;
            auto* callerImpl = static_cast<asCScriptFunction*>(func);
            auto collectFromModule = [&](asCModule* mod) {
                if (mod == nullptr) {
                    return;
                }
                for (asUINT ci = 0; ci < mod->m_classTypes.GetLength(); ++ci) {
                    asCObjectType* ot = mod->m_classTypes[ci];
                    if (ot == nullptr || ot->IsInterface() || (ot->flags & asOBJ_SCRIPT_OBJECT) == 0) {
                        continue;
                    }
                    if (isInterface) {
                        if (!ot->Implements(baseOt)) {
                            continue;
                        }
                        derivedCandidates.push_back(ot);
                    } else if (ot == baseOt) {
                        baseCandidates.push_back(ot);
                    } else if (ot->DerivesFrom(baseOt)) {
                        derivedCandidates.push_back(ot);
                    }
                }
            };
            if (callerImpl != nullptr && callerImpl->module != nullptr) {
                collectFromModule(callerImpl->module);
            }
            for (asUINT mi = 0; mi < engine->scriptModules.GetLength(); ++mi) {
                asCModule* mod = engine->scriptModules[mi];
                if (callerImpl != nullptr && mod == callerImpl->module) {
                    continue;
                }
                collectFromModule(mod);
            }

            std::vector<PolyArm> arms;
            std::size_t totalInsts = 0;
            auto tryAddCandidate = [&](asCObjectType* sub) {
                if (arms.size() >= kMaxPolyWays) {
                    return;
                }
                for (const auto& existing : arms) {
                    if (existing.subType == sub) {
                        return;
                    }
                }
                asCScriptFunction* target = resolveTarget(sub);
                if (target == nullptr || target == func) {
                    return;
                }
                InlineCalleePlan plan;
                if (!AnalyzeInlineCallee(target, 0, sub, plan)) {
                    return;
                }
                if (totalInsts + plan.ca.insts.size() > kMaxPolyTotalInsts) {
                    return;
                }
                totalInsts += plan.ca.insts.size();
                arms.push_back(PolyArm{sub, target, std::move(plan)});
            };
            for (asCObjectType* sub : derivedCandidates) {
                tryAddCandidate(sub);
            }
            for (asCObjectType* sub : baseCandidates) {
                tryAddCandidate(sub);
            }
            if (hooks != nullptr && hooks->getObservedReceiverFreq != nullptr && arms.size() > 1) {
                std::stable_sort(arms.begin(), arms.end(), [&](const PolyArm& a, const PolyArm& b) {
                    return hooks->getObservedReceiverFreq(hooks->userData, func, a.subType) >
                           hooks->getObservedReceiverFreq(hooks->userData, func, b.subType);
                });
            }

            if (!arms.empty()) {
                MaterializeVReg();
                FlushVStack();
                asmjit::Label nullFallback = cc.new_label();
                asmjit::Label typeMissFallback = cc.new_label();
                asmjit::Label picFallback = cc.new_label();
                asmjit::Label done = cc.new_label();

                asmjit::x86::Gp gObj = cc.new_gp_ptr("t2_pi_gobj");
                asmjit::x86::Gp gOt = cc.new_gp_ptr("t2_pi_got");
                cc.mov(gObj, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(gObj, gObj);
                cc.jz(nullFallback);
                cc.mov(gOt, asmjit::x86::ptr(gObj, static_cast<std::int32_t>(kScriptObjObjType),
                                             static_cast<std::uint32_t>(kPtrBytes)));

                std::vector<asmjit::Label> armLabels(arms.size());
                for (std::size_t w = 0; w < arms.size(); ++w) {
                    armLabels[w] = cc.new_label();
                    asmjit::x86::Gp gExp = cc.new_gp_ptr("t2_pi_gexp");
                    cc.mov(gExp, asmjit::imm(arms[w].subType));
                    cc.cmp(gOt, gExp);
                    cc.je(armLabels[w]);
                }
                cc.jmp(typeMissFallback);

                for (std::size_t w = 0; w < arms.size(); ++w) {
                    PolyArm& arm = arms[w];
                    cc.bind(armLabels[w]);
                    EmitObsEvent(JitExecEventKind::SpeculativeHit, static_cast<std::uint32_t>(index),
                                 static_cast<std::uint16_t>(asBC_CALLINTF));
                    for (auto& ep : arm.plan.evParams) {
                        asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_pi_evw");
                        ep.rawReg = cc.new_gp_ptr("t2_pi_evr");
                        cc.mov(wrap, SpSlot((-ep.slot) * static_cast<int>(kWordBytes),
                                            static_cast<std::uint32_t>(kPtrBytes)));
                        if (ep.writes && !config.entVars.unchecked) {
                            asmjit::x86::Gp st = cc.new_gp32("t2_pi_evs");
                            EmitEntVarsCheckRaw(wrap, ep.rawReg, &st, nullFallback);
                            cc.cmp(st, asmjit::imm(2));
                            cc.jl(nullFallback);
                        } else {
                            EmitEntVarsCheckRaw(wrap, ep.rawReg, nullptr, nullFallback);
                        }
                    }
                    if (!arm.plan.noCallerStackEscape) {
                        SyncAllRegsToFrame();
                    }
                    EmitInlinedBody(arm.plan, arm.target, ip, 0);
                    ClearVReg();
                    hooks->registerInlineDep(hooks->userData, arm.target, func);
                    if (hooks->registerInlineModuleDep != nullptr && arm.subType->module != nullptr) {
                        hooks->registerInlineModuleDep(hooks->userData, arm.subType->module, func);
                    }
                    if (arm.subType->beh.factories.GetLength() > 0) {
                        const int facId = arm.subType->beh.factories[0];
                        if (facId >= 0 && static_cast<asUINT>(facId) < engine->scriptFunctions.GetLength() &&
                            engine->scriptFunctions[facId] != nullptr) {
                            hooks->registerInlineDep(hooks->userData, engine->scriptFunctions[facId], func);
                        }
                    }
                    ++stats.inlinedCallees;
                    cc.jmp(done);
                }

                cc.bind(typeMissFallback);
                EmitObsEvent(JitExecEventKind::SpeculativeMiss, static_cast<std::uint32_t>(index),
                             static_cast<std::uint16_t>(asBC_CALLINTF));
                if (config.adaptiveAuto && hooks != nullptr && hooks->notifyAdaptiveGuardMiss != nullptr) {
                    asmjit::InvokeNode* missCall = nullptr;
                    cc.invoke(asmjit::Out(missCall), asmjit::imm(hooks->notifyAdaptiveGuardMiss),
                              asmjit::FuncSignature::build<void, void*, void*, std::uint32_t>());
                    missCall->set_arg(0, asmjit::imm(hooks->userData));
                    missCall->set_arg(1, asmjit::imm(func));
                    missCall->set_arg(2, asmjit::imm(hooks->codeGeneration));
                }
                cc.jmp(picFallback);

                cc.bind(nullFallback);
                cc.bind(picFallback);
                SyncAllRegsToFrame();
                cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
                cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
                const HoistedLoopInfo* loopHl = FindHoistedLoopContaining(index);
                if (loopHl != nullptr && !loopHl->arrayStates.empty()) {
                    asmjit::Label slowDone = cc.new_label();
                    if (EmitCallIntfPicSlowBody(ip, nextIp, funcId, slowDone)) {
                        cc.bind(slowDone);
                        EmitReloadHoistedArrays(const_cast<HoistedLoopInfo&>(*loopHl));
                        cc.jmp(done);
                    }
                } else {
                    EmitCallIntfPicSlowBody(ip, nextIp, funcId, done);
                }
                cc.bind(done);
                return;
            }
        }
        if (intfFunc != nullptr && (intfFunc->funcType == asFUNC_VIRTUAL || intfFunc->funcType == asFUNC_SCRIPT) &&
            intfFunc->objectType != nullptr && intfFunc->vfTableIdx >= 0) {
            asCObjectType* expectedType = intfFunc->objectType;
            const asUINT vidx = static_cast<asUINT>(intfFunc->vfTableIdx);
            asCScriptFunction* target = (vidx < expectedType->virtualFunctionTable.GetLength())
                                            ? expectedType->virtualFunctionTable[vidx]
                                            : nullptr;
            InlineCalleePlan plan;
            if (target != nullptr && AnalyzeInlineCallee(target, 0, expectedType, plan)) {
                MaterializeVReg();
                FlushVStack();
                asmjit::Label nullFallback = cc.new_label();
                asmjit::Label typeMissFallback = cc.new_label();
                asmjit::Label picFallback = cc.new_label();
                asmjit::Label done = cc.new_label();

                asmjit::x86::Gp gObj = cc.new_gp_ptr("t2_pi_gobj");
                asmjit::x86::Gp gOt = cc.new_gp_ptr("t2_pi_got");
                cc.mov(gObj, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(gObj, gObj);
                cc.jz(nullFallback);
                cc.mov(gOt, asmjit::x86::ptr(gObj, static_cast<std::int32_t>(kScriptObjObjType),
                                             static_cast<std::uint32_t>(kPtrBytes)));
                asmjit::x86::Gp gExpected = cc.new_gp_ptr("t2_pi_gexp");
                cc.mov(gExpected, asmjit::imm(expectedType));
                cc.cmp(gOt, gExpected);
                cc.jne(typeMissFallback);
                EmitObsEvent(JitExecEventKind::SpeculativeHit, static_cast<std::uint32_t>(index),
                             static_cast<std::uint16_t>(asBC_CALLINTF));

                for (auto& ep : plan.evParams) {
                    asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_pi_evw");
                    ep.rawReg = cc.new_gp_ptr("t2_pi_evr");
                    cc.mov(wrap,
                           SpSlot((-ep.slot) * static_cast<int>(kWordBytes), static_cast<std::uint32_t>(kPtrBytes)));
                    if (ep.writes && !config.entVars.unchecked) {
                        asmjit::x86::Gp st = cc.new_gp32("t2_pi_evs");
                        EmitEntVarsCheckRaw(wrap, ep.rawReg, &st, nullFallback);
                        cc.cmp(st, asmjit::imm(2));
                        cc.jl(nullFallback);
                    } else {
                        EmitEntVarsCheckRaw(wrap, ep.rawReg, nullptr, nullFallback);
                    }
                }

                if (!plan.noCallerStackEscape) {
                    SyncAllRegsToFrame();
                }
                EmitInlinedBody(plan, target, ip, 0);
                ClearVReg();
                hooks->registerInlineDep(hooks->userData, target, func);
                ++stats.inlinedCallees;
                cc.jmp(done);

                cc.bind(typeMissFallback);
                EmitObsEvent(JitExecEventKind::SpeculativeMiss, static_cast<std::uint32_t>(index),
                             static_cast<std::uint16_t>(asBC_CALLINTF));
                if (config.adaptiveAuto && hooks != nullptr && hooks->notifyAdaptiveGuardMiss != nullptr) {
                    asmjit::InvokeNode* missCall = nullptr;
                    cc.invoke(asmjit::Out(missCall), asmjit::imm(hooks->notifyAdaptiveGuardMiss),
                              asmjit::FuncSignature::build<void, void*, void*, std::uint32_t>());
                    missCall->set_arg(0, asmjit::imm(hooks->userData));
                    missCall->set_arg(1, asmjit::imm(func));
                    missCall->set_arg(2, asmjit::imm(hooks->codeGeneration));
                }
                cc.jmp(picFallback);

                cc.bind(nullFallback);
                cc.bind(picFallback);
                SyncAllRegsToFrame();
                cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
                cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
                const HoistedLoopInfo* loopHl = FindHoistedLoopContaining(index);
                if (loopHl != nullptr && !loopHl->arrayStates.empty()) {
                    asmjit::Label slowDone = cc.new_label();
                    if (EmitCallIntfPicSlowBody(ip, nextIp, funcId, slowDone)) {
                        cc.bind(slowDone);
                        EmitReloadHoistedArrays(const_cast<HoistedLoopInfo&>(*loopHl));
                        cc.jmp(done);
                    }
                } else {
                    EmitCallIntfPicSlowBody(ip, nextIp, funcId, done);
                }
                cc.bind(done);
                return;
            }
        }
        FlushVmState();
        asmjit::Label done = cc.new_label();
        const HoistedLoopInfo* loopHl = FindHoistedLoopContaining(index);
        if (loopHl != nullptr && !loopHl->arrayStates.empty()) {
            asmjit::Label slowDone = cc.new_label();
            if (EmitCallIntfPicSlowBody(ip, nextIp, funcId, slowDone)) {
                cc.bind(slowDone);
                EmitReloadHoistedArrays(const_cast<HoistedLoopInfo&>(*loopHl));
                cc.bind(done);
            } else {
                lastWasExit = true;
            }
        } else if (EmitCallIntfPicSlowBody(ip, nextIp, funcId, done)) {
            cc.bind(done);
        } else {
            lastWasExit = true;
        }
    }

    bool EmitCallIntfPicSlowBody(const asDWORD* ip, const asDWORD* nextIp, asDWORD funcId, const asmjit::Label& done) {
        JitInlineCacheSlot* slot =
            (hooks != nullptr && hooks->allocPicSlot != nullptr) ? hooks->allocPicSlot(hooks->userData, func) : nullptr;
        if (slot == nullptr) {
            asmjit::InvokeNode* call = nullptr;
            cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallIntfMethod),
                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
            call->set_arg(0, regsPtr);
            call->set_arg(1, asmjit::imm(ip));
            call->set_arg(2, asmjit::imm(funcId));
            cc.jmp(exitLabel);
            return false;
        }
        ++stats.picSites;
        asmjit::Label hit[JitInlineCacheSlot::kPicWays];
        for (std::size_t w = 0; w < JitInlineCacheSlot::kPicWays; ++w) {
            hit[w] = cc.new_label();
        }
        asmjit::Label hitCommon = cc.new_label();
        asmjit::Label slow = cc.new_label();

        asmjit::x86::Gp obj = cc.new_gp_ptr("t2_pi_obj");
        cc.mov(obj, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        cc.test(obj, obj);
        cc.jz(slow);
        asmjit::x86::Gp ot = cc.new_gp_ptr("t2_pi_ot");
        cc.mov(ot, asmjit::x86::ptr(obj, static_cast<std::int32_t>(kScriptObjObjType),
                                    static_cast<std::uint32_t>(kPtrBytes)));
        cc.test(ot, ot);
        cc.jz(slow);

        asmjit::x86::Gp slotReg = cc.new_gp_ptr("t2_pi_slot");
        cc.mov(slotReg, asmjit::imm(slot));
        asmjit::x86::Gp wayIdx = cc.new_gp_ptr("t2_pi_way");
        for (std::size_t w = 0; w < JitInlineCacheSlot::kPicWays; ++w) {
            const std::int32_t off =
                static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedType) + w * kPtrBytes);
            cc.cmp(ot, asmjit::x86::ptr(slotReg, off, static_cast<std::uint32_t>(kPtrBytes)));
            cc.je(hit[w]);
        }
        cc.jmp(slow);

        for (std::size_t w = 0; w < JitInlineCacheSlot::kPicWays; ++w) {
            cc.bind(hit[w]);
            if (w == 0) {
                cc.xor_(wayIdx, wayIdx);
            } else {
                cc.mov(wayIdx, asmjit::imm(w));
            }
            if (w + 1 < JitInlineCacheSlot::kPicWays) {
                cc.jmp(hitCommon);
            }
        }

        cc.bind(hitCommon);
        cc.add(asmjit::x86::dword_ptr(slotReg, wayIdx, 2,
                                      static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, hitCount))),
               asmjit::imm(1));
        const int pShift = (kPtrBytes == 8) ? 3 : 2;
        asmjit::x86::Gp cFunc = cc.new_gp_ptr("t2_pi_fn");
        asmjit::x86::Gp cJit = cc.new_gp_ptr("t2_pi_jit");
        asmjit::x86::Gp cVar = cc.new_gp32("t2_pi_vs");
        asmjit::x86::Gp cNeed = cc.new_gp32("t2_pi_sn");
        asmjit::x86::Gp cBc = cc.new_gp_ptr("t2_pi_bc");
        cc.mov(cFunc, asmjit::x86::ptr(slotReg, wayIdx, pShift,
                                       static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedFunc)),
                                       static_cast<std::uint32_t>(kPtrBytes)));
        cc.mov(cJit, asmjit::x86::ptr(slotReg, wayIdx, pShift,
                                      static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedJit)),
                                      static_cast<std::uint32_t>(kPtrBytes)));
        cc.test(cFunc, cFunc);
        cc.jz(slow);
        cc.test(cJit, cJit);
        cc.jz(slow);
        cc.mov(cVar, asmjit::x86::ptr(slotReg, wayIdx, 2,
                                      static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedVarSpace)), 4));
        cc.mov(cNeed, asmjit::x86::ptr(slotReg, wayIdx, 2,
                                       static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedStackNeed)), 4));
        cc.mov(cBc, asmjit::x86::ptr(slotReg, wayIdx, pShift,
                                     static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedBc)),
                                     static_cast<std::uint32_t>(kPtrBytes)));
        EmitDirectJitCallFastBody(cFunc, cJit, cVar, cNeed, cBc, nextIp, slow, done);

        cc.bind(slow);
        asmjit::InvokeNode* call = nullptr;
        cc.invoke(asmjit::Out(call), asmjit::imm(&JitResolvePicIntf),
                  asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD, asPWORD>());
        call->set_arg(0, regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(funcId));
        call->set_arg(3, asmjit::imm(reinterpret_cast<asPWORD>(slot)));
        cc.jmp(exitLabel);
        return true;
    }

    void EmitCallBoundPic(const asDWORD* ip, const asDWORD* nextIp, asDWORD funcId) {
        FlushVmState();
        JitInlineCacheSlot* slot =
            (hooks != nullptr && hooks->allocPicSlot != nullptr) ? hooks->allocPicSlot(hooks->userData, func) : nullptr;
        if (slot == nullptr) {
            asmjit::InvokeNode* call = nullptr;
            cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallBoundFunc),
                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
            call->set_arg(0, regsPtr);
            call->set_arg(1, asmjit::imm(ip));
            call->set_arg(2, asmjit::imm(funcId));
            cc.jmp(exitLabel);
            lastWasExit = true;
            return;
        }
        ++stats.picSites;
        asmjit::Label slow = cc.new_label();
        asmjit::Label done = cc.new_label();
        const asUINT impIdx = static_cast<asUINT>(funcId & ~FUNC_IMPORTED);
        asmjit::x86::Gp ctx = cc.new_gp_ptr("t2_pb_ctx");
        asmjit::x86::Gp eng = cc.new_gp_ptr("t2_pb_eng");
        asmjit::x86::Gp impArr = cc.new_gp_ptr("t2_pb_arr");
        asmjit::x86::Gp bindInfo = cc.new_gp_ptr("t2_pb_bi");
        asmjit::x86::Gp curId = cc.new_gp32("t2_pb_id");
        asmjit::x86::Gp slotReg = cc.new_gp_ptr("t2_pb_slot");
        cc.mov(ctx, RegPtr(kRegCtx, static_cast<std::uint32_t>(kPtrBytes)));
        cc.mov(eng,
               asmjit::x86::ptr(ctx, static_cast<std::int32_t>(kCtxEngine), static_cast<std::uint32_t>(kPtrBytes)));
        cc.cmp(asmjit::x86::dword_ptr(eng, static_cast<std::int32_t>(kEngineImportedFuncsLen)), asmjit::imm(impIdx));
        cc.jbe(slow);
        cc.mov(impArr, asmjit::x86::ptr(eng, static_cast<std::int32_t>(kEngineImportedFuncsArray),
                                        static_cast<std::uint32_t>(kPtrBytes)));
        cc.mov(bindInfo, asmjit::x86::ptr(impArr, static_cast<std::int32_t>(impIdx * kPtrBytes),
                                          static_cast<std::uint32_t>(kPtrBytes)));
        cc.test(bindInfo, bindInfo);
        cc.jz(slow);
        cc.mov(curId, asmjit::x86::dword_ptr(bindInfo, static_cast<std::int32_t>(kBindInfoBoundFuncId)));
        cc.test(curId, curId);
        cc.js(slow);
        cc.mov(slotReg, asmjit::imm(slot));
        cc.cmp(curId,
               asmjit::x86::dword_ptr(slotReg, static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedBoundId))));
        cc.jne(slow);
        asmjit::x86::Gp cFunc = cc.new_gp_ptr("t2_pb_fn");
        asmjit::x86::Gp cJit = cc.new_gp_ptr("t2_pb_jit");
        cc.mov(cFunc, asmjit::x86::ptr(slotReg, static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedFunc[0])),
                                       static_cast<std::uint32_t>(kPtrBytes)));
        cc.mov(cJit, asmjit::x86::ptr(slotReg, static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedJit[0])),
                                      static_cast<std::uint32_t>(kPtrBytes)));
        cc.test(cFunc, cFunc);
        cc.jz(slow);
        cc.test(cJit, cJit);
        cc.jz(slow);
        asmjit::x86::Gp cVar = cc.new_gp32("t2_pb_vs");
        asmjit::x86::Gp cNeed = cc.new_gp32("t2_pb_sn");
        asmjit::x86::Gp cBc = cc.new_gp_ptr("t2_pb_bc");
        cc.mov(cVar, asmjit::x86::ptr(slotReg,
                                      static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedVarSpace[0])), 4));
        cc.mov(cNeed, asmjit::x86::ptr(slotReg,
                                       static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedStackNeed[0])), 4));
        cc.mov(cBc, asmjit::x86::ptr(slotReg, static_cast<std::int32_t>(offsetof(JitInlineCacheSlot, cachedBc[0])),
                                     static_cast<std::uint32_t>(kPtrBytes)));
        EmitDirectJitCallFastBody(cFunc, cJit, cVar, cNeed, cBc, nextIp, slow, done);

        cc.bind(slow);
        asmjit::InvokeNode* call = nullptr;
        cc.invoke(asmjit::Out(call), asmjit::imm(&JitResolvePicBound),
                  asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD, asPWORD>());
        call->set_arg(0, regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(funcId));
        call->set_arg(3, asmjit::imm(reinterpret_cast<asPWORD>(slot)));
        cc.jmp(exitLabel);
        cc.bind(done);
    }

    bool TryEmitVecOpVStack(std::size_t index, asCScriptFunction* callee, VecOpKind vk) {
        const asDWORD* ip = bc + analysis.insts[index].wordOffset;
        const asDWORD funcId = ReadBcDWordArg(ip, 1);

        if (vk == VecOpKind::ZeroInit && vStack.size() >= 1 && vStack.back().kind == VStackKind::PSF) {
            pendingFma.active = false;
            const short slot = vStack.back().slot;
            vStack.pop_back();
            if (auto vit = vecRegs.find(slot); vit != vecRegs.end()) {
                // Skip Vector zero-init when overwritten by VecGet or VecOp.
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
            pendingFma.active = false;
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

        if (vk == VecOpKind::ZeroInit || vk == VecOpKind::InitXYZ) {
            pendingFma.active = false;
            const bool isInitXyz = (vk == VecOpKind::InitXYZ);
            if (!vStack.empty() && vStack.back().kind == VStackKind::PSF) {
                const VStackItem selfIt = vStack.back();
                vStack.pop_back();
                FlushVStack();
                if (isInitXyz) {
                    if (auto vit = vecRegs.find(selfIt.slot); vit != vecRegs.end()) {
                        asmjit::x86::Vec vx = cc.new_xmm("t2_ixs");
                        asmjit::x86::Vec vy = cc.new_xmm("t2_iys");
                        asmjit::x86::Vec vz = cc.new_xmm("t2_izs");
                        cc.movss(vx, SpSlot(0, 4));
                        cc.movss(vy, SpSlot(4, 4));
                        cc.movss(vz, SpSlot(8, 4));
                        cc.add(spPtr, asmjit::imm(12));
                        cc.unpcklps(vx, vy);
                        cc.movlhps(vx, vz);
                        cc.movaps(vit->second, vx);
                    } else {
                        asmjit::x86::Gp x = cc.new_gp32("t2_ixg");
                        asmjit::x86::Gp y = cc.new_gp32("t2_iyg");
                        asmjit::x86::Gp z = cc.new_gp32("t2_izg");
                        cc.mov(x, SpSlot(0, 4));
                        cc.mov(y, SpSlot(4, 4));
                        cc.mov(z, SpSlot(8, 4));
                        cc.add(spPtr, asmjit::imm(12));
                        const std::int32_t baseOff =
                            -static_cast<std::int32_t>(selfIt.slot) * static_cast<std::int32_t>(kWordBytes);
                        cc.mov(asmjit::x86::dword_ptr(fpPtr, baseOff + static_cast<std::int32_t>(config.vec3.xOffset)),
                               x);
                        cc.mov(asmjit::x86::dword_ptr(fpPtr, baseOff + static_cast<std::int32_t>(config.vec3.yOffset)),
                               y);
                        cc.mov(asmjit::x86::dword_ptr(fpPtr, baseOff + static_cast<std::int32_t>(config.vec3.zOffset)),
                               z);
                    }
                } else {
                    if (auto vit = vecRegs.find(selfIt.slot); vit != vecRegs.end()) {
                        cc.xorps(vit->second, vit->second);
                    } else {
                        const std::int32_t baseOff =
                            -static_cast<std::int32_t>(selfIt.slot) * static_cast<std::int32_t>(kWordBytes);
                        cc.mov(asmjit::x86::dword_ptr(fpPtr, baseOff + static_cast<std::int32_t>(config.vec3.xOffset)),
                               asmjit::imm(0));
                        cc.mov(asmjit::x86::dword_ptr(fpPtr, baseOff + static_cast<std::int32_t>(config.vec3.yOffset)),
                               asmjit::imm(0));
                        cc.mov(asmjit::x86::dword_ptr(fpPtr, baseOff + static_cast<std::int32_t>(config.vec3.zOffset)),
                               asmjit::imm(0));
                    }
                }
                return true;
            }
            FlushVStack();
            for (const auto& kv : vecRegs) {
                const std::int32_t baseOff =
                    -static_cast<std::int32_t>(kv.first) * static_cast<std::int32_t>(kWordBytes);
                StoreVecToMem(fpPtr, kv.second, baseOff);
            }
            asmjit::x86::Gp p = cc.new_gp_ptr("t2_vsp_p");
            cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
            if (isInitXyz) {
                asmjit::x86::Gp x = cc.new_gp32("t2_vsp_x");
                asmjit::x86::Gp y = cc.new_gp32("t2_vsp_y");
                asmjit::x86::Gp z = cc.new_gp32("t2_vsp_z");
                cc.mov(x, SpSlot(static_cast<int>(kPtrBytes), 4));
                cc.mov(y, SpSlot(static_cast<int>(kPtrBytes) + 4, 4));
                cc.mov(z, SpSlot(static_cast<int>(kPtrBytes) + 8, 4));
                cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes) + 12));
                cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.xOffset)), x);
                cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.yOffset)), y);
                cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.zOffset)), z);
            } else {
                cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.xOffset)), asmjit::imm(0));
                cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.yOffset)), asmjit::imm(0));
                cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.vec3.zOffset)), asmjit::imm(0));
            }
            for (const auto& kv : vecRegs) {
                const std::int32_t baseOff =
                    -static_cast<std::int32_t>(kv.first) * static_cast<std::int32_t>(kWordBytes);
                LoadVecFromMem(kv.second, fpPtr, baseOff);
            }
            return true;
        }

        if ((vk == VecOpKind::Add || vk == VecOpKind::Sub) && vStack.size() >= 3) {
            const VStackItem bIt = vStack[vStack.size() - 3];
            const VStackItem retIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && retIt.kind == VStackKind::PSF && bIt.kind == VStackKind::PSF) {
                vStack.resize(vStack.size() - 3);
                if (vecRegs.find(retIt.slot) == vecRegs.end()) {
                    cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                }
                asmjit::x86::Vec av = LoadVecItem(aIt, "t2_va");
                asmjit::x86::Vec bv = LoadVecItem(bIt, "t2_vb");
                asmjit::x86::Vec dst = cc.new_xmm("t2_vr");
                if (useFma && vk == VecOpKind::Add && pendingFma.active &&
                    (bIt.slot == pendingFma.tempSlot || aIt.slot == pendingFma.tempSlot)) {
                    asmjit::x86::Vec otherV = (bIt.slot == pendingFma.tempSlot) ? av : bv;
                    cc.vmovaps(dst, otherV);
                    cc.vfmadd231ps(dst, pendingFma.vecVal, pendingFma.scalarVal);
                    pendingFma.active = false;
                } else {
                    pendingFma.active = false;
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
                const bool retIsSra = (vecRegs.find(retIt.slot) != vecRegs.end());
                if (!retIsSra) {
                    cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                }
                asmjit::x86::Vec av = LoadVecItem(aIt, "t2_vma");
                asmjit::x86::Vec s = cc.new_xmm("t2_vms_s");
                LoadFloatItem(sIt, s);
                cc.shufps(s, s, asmjit::imm(0x00));
                if (useFma && retIsSra && (vk == VecOpKind::Mul || vk == VecOpKind::MulR)) {
                    // Keep exact mul result in retIt and arm FMA for an immediately following Vector opAdd.
                    asmjit::x86::Vec avCopy = cc.new_xmm("t2_fma_a");
                    asmjit::x86::Vec sCopy = cc.new_xmm("t2_fma_s");
                    cc.vmovaps(avCopy, av);
                    cc.vmovaps(sCopy, s);
                    pendingFma.active = true;
                    pendingFma.tempSlot = retIt.slot;
                    pendingFma.vecSlot = aIt.slot;
                    pendingFma.vecVal = avCopy;
                    pendingFma.scalarVal = sCopy;
                } else {
                    pendingFma.active = false;
                }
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
                if (vecRegs.find(retIt.slot) == vecRegs.end()) {
                    cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                }
                pendingFma.active = false;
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
                pendingFma.active = false;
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
                SetVRegInt32(res);
                return true;
            }
        }

        if ((vk == VecOpKind::Length || vk == VecOpKind::Length2D) && vStack.size() >= 1 &&
            vStack.back().kind == VStackKind::PSF) {
            pendingFma.active = false;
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
                    cc.pshufd(vz, av, asmjit::imm(0xAA));
                    cc.mulss(vz, vz);
                    cc.addss(res, vz);
                }
                cc.sqrtss(res, res);
            }
            SetVRegFloat32(res);
            return true;
        }

        if (vk == VecOpKind::Dot && vStack.size() >= 2) {
            const VStackItem bIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && bIt.kind == VStackKind::PSF) {
                pendingFma.active = false;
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
                    cc.pshufd(az, av, asmjit::imm(0xAA));
                    cc.pshufd(bz, bv, asmjit::imm(0xAA));
                    cc.mulss(az, bz);
                    cc.addss(res, az);
                }
                SetVRegFloat32(res);
                return true;
            }
        }

        if (vk == VecOpKind::Normalize && vStack.size() >= 2) {
            const VStackItem retIt = vStack[vStack.size() - 2];
            const VStackItem aIt = vStack[vStack.size() - 1];
            if (aIt.kind == VStackKind::PSF && retIt.kind == VStackKind::PSF) {
                pendingFma.active = false;
                vStack.resize(vStack.size() - 2);
                if (vecRegs.find(retIt.slot) == vecRegs.end()) {
                    cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                }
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
                    cc.pshufd(vz, av, asmjit::imm(0xAA));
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
                bool cacheableBbEv = false;
                if (const HoistedEvGuard* hg = FindHoistedGuard(index, wrapIt.slot)) {
                    raw = hg->rawReg;
                    if (!config.entVars.unchecked) {
                        cc.test(hg->statusReg, hg->statusReg);
                        cc.jz(slow);
                    } else {
                        cc.test(raw, raw);
                        cc.jz(slow);
                    }
                } else if (auto eit = bbEvGuards.find(wrapIt.slot); eit != bbEvGuards.end()) {
                    raw = eit->second.rawReg;
                    cacheableBbEv = true;
                    cc.test(raw, raw);
                    cc.jz(slow);
                } else {
                    asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_vg_w");
                    raw = cc.new_gp_ptr("t2_vg_r");
                    cacheableBbEv = true;
                    cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                    EmitEntVarsCheckRaw(wrap, raw, nullptr, slow);
                    bbEvGuards[wrapIt.slot] = CachedBbEv{raw, false};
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
                if (cacheableBbEv) {
                    cc.xor_(raw, raw);
                }
                vStack.push_back(retIt);
                vStack.push_back(wrapIt);
                auto savedBbEv = bbEvGuards;
                EmitSysSlow(ip, funcId, done);
                bbEvGuards = std::move(savedBbEv);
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
                bool cacheableBbEv = false;
                if (const HoistedEvGuard* hg = FindHoistedGuard(index, wrapIt.slot)) {
                    raw = hg->rawReg;
                    if (!config.entVars.unchecked) {
                        cc.cmp(hg->statusReg, asmjit::imm(2));
                        cc.jb(slow);
                    } else {
                        cc.test(raw, raw);
                        cc.jz(slow);
                    }
                } else if (auto eit = bbEvGuards.find(wrapIt.slot);
                           eit != bbEvGuards.end() && (config.entVars.unchecked || eit->second.validatedForWrite)) {
                    raw = eit->second.rawReg;
                    cacheableBbEv = true;
                    cc.test(raw, raw);
                    cc.jz(slow);
                } else {
                    asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_vs_w");
                    raw = cc.new_gp_ptr("t2_vs_r");
                    asmjit::x86::Gp st = cc.new_gp32("t2_vs_st");
                    cacheableBbEv = true;
                    cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                    EmitEntVarsCheckRaw(wrap, raw, &st, slow);
                    cc.cmp(st, asmjit::imm(2));
                    cc.jb(slow);
                    bbEvGuards[wrapIt.slot] = CachedBbEv{raw, !config.entVars.unchecked};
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
                if (cacheableBbEv) {
                    cc.xor_(raw, raw);
                }
                vStack.push_back(srcIt);
                vStack.push_back(wrapIt);
                auto savedBbEv = bbEvGuards;
                EmitSysSlow(ip, funcId, done);
                bbEvGuards = std::move(savedBbEv);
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
            bool cacheableBbEv = false;
            if (const HoistedEvGuard* hg = FindHoistedGuard(index, wrapIt.slot)) {
                raw = hg->rawReg;
                if (!config.entVars.unchecked) {
                    cc.test(hg->statusReg, hg->statusReg);
                    cc.jz(slow);
                } else {
                    cc.test(raw, raw);
                    cc.jz(slow);
                }
            } else if (auto eit = bbEvGuards.find(wrapIt.slot); eit != bbEvGuards.end()) {
                raw = eit->second.rawReg;
                cacheableBbEv = true;
                cc.test(raw, raw);
                cc.jz(slow);
            } else {
                asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_eg_w");
                raw = cc.new_gp_ptr("t2_eg_r");
                cacheableBbEv = true;
                cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                EmitEntVarsCheckRaw(wrap, raw, nullptr, slow);
                bbEvGuards[wrapIt.slot] = CachedBbEv{raw, false};
            }
            asmjit::x86::Gp val = cc.new_gp32("t2_ev_g");
            cc.mov(val, asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)));
            cc.mov(RegPtr(kRegValueRegister, 4), val);
            cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
            cc.jmp(done);
            cc.bind(slow);
            if (cacheableBbEv) {
                cc.xor_(raw, raw);
            }
            vStack.push_back(wrapIt);
            auto savedBbEv = bbEvGuards;
            EmitSysSlow(ip, funcId, done);
            bbEvGuards = std::move(savedBbEv);
            cc.bind(done);
            ClearVReg();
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
                bool cacheableBbEv = false;
                if (const HoistedEvGuard* hg = FindHoistedGuard(index, wrapIt.slot)) {
                    raw = hg->rawReg;
                    if (!config.entVars.unchecked) {
                        cc.cmp(hg->statusReg, asmjit::imm(2));
                        cc.jb(slow);
                    } else {
                        cc.test(raw, raw);
                        cc.jz(slow);
                    }
                } else if (auto eit = bbEvGuards.find(wrapIt.slot);
                           eit != bbEvGuards.end() && (config.entVars.unchecked || eit->second.validatedForWrite)) {
                    raw = eit->second.rawReg;
                    cacheableBbEv = true;
                    cc.test(raw, raw);
                    cc.jz(slow);
                } else {
                    asmjit::x86::Gp wrap = cc.new_gp_ptr("t2_es_w");
                    raw = cc.new_gp_ptr("t2_es_r");
                    asmjit::x86::Gp st = cc.new_gp32("t2_es_st");
                    cacheableBbEv = true;
                    cc.mov(wrap, FpSlot(wrapIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                    EmitEntVarsCheckRaw(wrap, raw, &st, slow);
                    cc.cmp(st, asmjit::imm(2));
                    cc.jb(slow);
                    bbEvGuards[wrapIt.slot] = CachedBbEv{raw, !config.entVars.unchecked};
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
                if (cacheableBbEv) {
                    cc.xor_(raw, raw);
                }
                vStack.push_back(valIt);
                vStack.push_back(wrapIt);
                auto savedBbEv = bbEvGuards;
                EmitSysSlow(ip, funcId, done);
                bbEvGuards = std::move(savedBbEv);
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
            if (ev.kind == EvOpKind::AddRef) {
                auto savedBbEv = bbEvGuards;
                EmitSysSlow(ip, funcId, done);
                bbEvGuards = std::move(savedBbEv);
            } else {
                EmitSysSlow(ip, funcId, done);
                bbEvGuards.clear();
            }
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
        if (cmpInst.opcode == asBC_CMPf || cmpInst.opcode == asBC_CMPIf) {
            asmjit::x86::Vec a = cc.new_xmm("t2_fcf_a");
            asmjit::x86::Vec b = cc.new_xmm("t2_fcf_b");
            LoadFloatVal(a, ReadBcSWordArg0(cmpIp));
            if (cmpInst.opcode == asBC_CMPIf) {
                asmjit::x86::Gp immBits = cc.new_gp32("t2_fcf_ib");
                cc.mov(immBits, asmjit::imm(ReadBcDWordArg(cmpIp, 1)));
                cc.movd(b, immBits);
            } else {
                LoadFloatVal(b, ReadBcSWordArg1(cmpIp));
            }
            cc.ucomiss(a, b);
            auto emitFloatBranch = [&](asmjit::Label dst) {
                switch (jmpInst.opcode) {
                case asBC_JZ: {
                    asmjit::Label skip = cc.new_label();
                    cc.jp(skip);
                    cc.je(dst);
                    cc.bind(skip);
                    break;
                }
                case asBC_JNZ:
                    cc.jp(dst);
                    cc.jne(dst);
                    break;
                case asBC_JS: {
                    asmjit::Label skip = cc.new_label();
                    cc.jp(skip);
                    cc.jb(dst);
                    cc.bind(skip);
                    break;
                }
                case asBC_JNS:
                    cc.jp(dst);
                    cc.jae(dst);
                    break;
                case asBC_JP:
                    cc.jp(dst);
                    cc.ja(dst);
                    break;
                case asBC_JNP: {
                    asmjit::Label skip = cc.new_label();
                    cc.jp(skip);
                    cc.jbe(dst);
                    cc.bind(skip);
                    break;
                }
                default:
                    break;
                }
            };
            if (outsideEntryHl != nullptr ||
                (jmpInst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll)) {
                asmjit::Label taken = cc.new_label();
                asmjit::Label fall = cc.new_label();
                emitFloatBranch(taken);
                cc.jmp(fall);
                cc.bind(taken);
                if (jmpInst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll) {
                    EmitBackedgePoll(jmpIp);
                }
                if (outsideEntryHl != nullptr) {
                    EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*outsideEntryHl));
                }
                cc.jmp(target);
                cc.bind(fall);
            } else {
                emitFloatBranch(target);
            }
            return true;
        }
        if (cmpInst.opcode == asBC_CmpPtr) {
            asmjit::x86::Gp a = cc.new_gp_ptr("t2_fcp_a");
            cc.mov(a, FpSlot(ReadBcSWordArg0(cmpIp), static_cast<std::uint32_t>(kPtrBytes)));
            cc.cmp(a, FpSlot(ReadBcSWordArg1(cmpIp), static_cast<std::uint32_t>(kPtrBytes)));
            auto emitPtrBranch = [&](asmjit::Label dst) {
                switch (jmpInst.opcode) {
                case asBC_JZ:
                    cc.je(dst);
                    break;
                case asBC_JNZ:
                    cc.jne(dst);
                    break;
                case asBC_JS:
                    cc.jb(dst);
                    break;
                case asBC_JNS:
                    cc.jae(dst);
                    break;
                case asBC_JP:
                    cc.ja(dst);
                    break;
                case asBC_JNP:
                    cc.jbe(dst);
                    break;
                default:
                    break;
                }
            };
            if (outsideEntryHl != nullptr ||
                (jmpInst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll)) {
                asmjit::Label taken = cc.new_label();
                asmjit::Label fall = cc.new_label();
                emitPtrBranch(taken);
                cc.jmp(fall);
                cc.bind(taken);
                if (jmpInst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll) {
                    EmitBackedgePoll(jmpIp);
                }
                if (outsideEntryHl != nullptr) {
                    EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*outsideEntryHl));
                }
                cc.jmp(target);
                cc.bind(fall);
            } else {
                emitPtrBranch(target);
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
            for (const auto& ak : plan.arrayKeys) {
                HoistedArrayState as;
                as.key = ak;
                as.arrayReg = cc.new_gp_ptr("ha_arr");
                as.dataReg = cc.new_gp_ptr("ha_data");
                as.countReg = cc.new_gp32("ha_cnt");
                hl.arrayStates.push_back(as);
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
        if (func != nullptr && func->GetObjectType() != nullptr) {
            thisReg = cc.new_gp_ptr("t2_this");
            cc.mov(thisReg, FpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
            hasThisReg = true;
        }
        ReloadAllRegsFromFrame();
        EmitObsEvent(JitExecEventKind::Tier2Entry, 0u, 0u, JitFallbackReason::None, JitExecRoute::LegacyTier2,
                     caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar);

        for (auto& hl : hoistedLoops) {
            for (auto& kv : hl.guards) {
                cc.xor_(kv.second.rawReg, kv.second.rawReg);
                if (!config.entVars.unchecked) {
                    cc.xor_(kv.second.statusReg, kv.second.statusReg);
                }
            }
            for (auto& as : hl.arrayStates) {
                cc.xor_(as.arrayReg, as.arrayReg);
                cc.xor_(as.dataReg, as.dataReg);
                cc.xor_(as.countReg, as.countReg);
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
                    asmjit::Label osrStub = AddColdStub([this, hl, eIdx = entry.instIndex]() {
                        EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*hl));
                        cc.jmp(instLabels[eIdx]);
                    });
                    cc.cmp(jitArg, asmjit::imm(entry.jitArg));
                    cc.je(osrStub);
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
            if (rinst.opcode != asBC_JMP && rinst.opcode != asBC_JMPP && rinst.opcode != asBC_RET &&
                idx + 1 < analysis.insts.size() && !reachable[idx + 1]) {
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
            if (rinst.opcode == asBC_JMPP) {
                std::size_t scan = idx + 1;
                std::size_t count = 0;
                while (scan < analysis.insts.size() && analysis.insts[scan].opcode == asBC_JMP && count < 128) {
                    const asDWORD* jmpIp = bc + analysis.insts[scan].wordOffset;
                    const int rel = ReadBcIntArg(jmpIp, 1);
                    const std::int64_t tw = static_cast<std::int64_t>(analysis.insts[scan].wordOffset) +
                                            analysis.insts[scan].sizeWords + rel;
                    if (tw >= 0) {
                        const auto tit = analysis.wordOffsetToInst.find(static_cast<std::size_t>(tw));
                        if (tit != analysis.wordOffsetToInst.end() && !reachable[tit->second]) {
                            reachable[tit->second] = true;
                            work.push_back(tit->second);
                        }
                    }
                    ++scan;
                    ++count;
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
                    MaterializeVReg();
                    FlushVStack();
                    if (i > 0) {
                        if (const HoistedLoopInfo* hl = FindHoistedLoopContaining(i);
                            hl != nullptr && IsOutsideLoop(*hl, i - 1)) {
                            EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*hl));
                        }
                    }
                }
                vStack.clear();
                ClearVReg();
                pendingFma.active = false;
                bbConstInt32.clear();
                bbEvGuards.clear();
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
            case asBC_ObjInfo:
            case asBC_VarDecl:
            case asBC_LINE:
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
            case asBC_PshVPtr: {
                const short slot = ReadBcSWordArg0(ip);
                // Fuse PshVPtr + ADDSi* + RDSPtr with deferred null check.
                std::size_t scan = i + 1;
                std::int64_t totalOff = 0;
                std::size_t addSiCount = 0;
                while (scan < analysis.insts.size() && analysis.insts[scan].opcode == asBC_ADDSi &&
                       !analysis.insts[scan].isJumpTarget && !analysis.insts[scan].hasJitEntry) {
                    const std::int32_t off =
                        static_cast<std::int32_t>(ReadBcSWordArg0(bc + analysis.insts[scan].wordOffset));
                    if (off < 0 || totalOff + off > INT32_MAX) {
                        addSiCount = 0;
                        break;
                    }
                    totalOff += off;
                    ++addSiCount;
                    ++scan;
                }
                if (addSiCount >= 1 && scan < analysis.insts.size() && analysis.insts[scan].opcode == asBC_RDSPtr &&
                    !analysis.insts[scan].isJumpTarget && !analysis.insts[scan].hasJitEntry) {
                    MaterializeVReg();
                    FlushVStack();
                    const asDWORD* addSiIp = bc + analysis.insts[i + 1].wordOffset;
                    asmjit::Label coldNull = AddColdStub([this, addSiIp]() {
                        cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                        cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                        SyncAllRegsToFrame();
                        cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
                        cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
                        asmjit::InvokeNode* call = nullptr;
                        cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                                  asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                        call->set_arg(0, regsPtr);
                        call->set_arg(1, asmjit::imm(addSiIp));
                        cc.jmp(exitLabel);
                    });
                    asmjit::x86::Gp base = cc.new_gp_ptr("t2_pvr_b");
                    cc.mov(base, FpSlot(slot, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.test(base, base);
                    cc.jz(coldNull);
                    asmjit::x86::Gp val = cc.new_gp_ptr("t2_pvr_v");
                    cc.mov(val, asmjit::x86::ptr(base, static_cast<std::int32_t>(totalOff),
                                                 static_cast<std::uint32_t>(kPtrBytes)));
                    cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                    cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), val);
                    i = scan;
                    continue;
                }
                vStack.push_back({VStackKind::PshVPtr, slot, 0, 0});
                continue;
            }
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
                MaterializeVReg();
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
                        ClearVReg();
                        continue;
                    }
                    if (it.kind == VStackKind::PshVPtr) {
                        asmjit::x86::Gp p = cc.new_gp_ptr("t2_prp_vp");
                        cc.mov(p, FpSlot(it.slot, static_cast<std::uint32_t>(kPtrBytes)));
                        cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                        ClearVReg();
                        continue;
                    }
                    if (it.kind == VStackKind::PshRPtr) {
                        continue;
                    }
                    if (it.kind == VStackKind::PshNull) {
                        cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                        ClearVReg();
                        continue;
                    }
                    vStack.push_back(it);
                }
                FlushVStack();
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_poprptr");
                cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                ClearVReg();
                continue;
            }
            case asBC_COPY: {
                pendingFma.active = false;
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
                if (dwords >= 1 && dwords <= 16 && vStack.size() >= 2) {
                    const VStackItem srcIt = vStack[vStack.size() - 2];
                    const VStackItem dstIt = vStack[vStack.size() - 1];
                    if (srcIt.kind == VStackKind::PSF && dstIt.kind == VStackKind::PSF) {
                        const short srcLo = static_cast<short>(srcIt.slot - (static_cast<int>(dwords) - 1));
                        const short srcHi = srcIt.slot;
                        const short dstLo = static_cast<short>(dstIt.slot - (static_cast<int>(dwords) - 1));
                        const short dstHi = dstIt.slot;
                        auto overlapsRegs = [&](short lo, short hi) {
                            for (const auto& kv : intRegs) {
                                if (lo <= kv.first && kv.first <= hi) {
                                    return true;
                                }
                            }
                            for (const auto& kv : floatRegs) {
                                if (lo <= kv.first && kv.first <= hi) {
                                    return true;
                                }
                            }
                            for (const auto& kv : vecRegs) {
                                if (lo <= kv.first && kv.first - 2 <= hi) {
                                    return true;
                                }
                            }
                            return false;
                        };
                        const bool safeCopyOrder = (srcLo > dstHi || dstLo > srcHi || srcIt.slot == dstIt.slot);
                        if (safeCopyOrder && !overlapsRegs(srcLo, srcHi) && !overlapsRegs(dstLo, dstHi)) {
                            vStack.pop_back();
                            for (short w = dstLo; w <= dstHi; ++w) {
                                bbConstInt32.erase(w);
                            }
                            if (srcIt.slot != dstIt.slot) {
                                const std::int32_t srcBase =
                                    -static_cast<std::int32_t>(srcIt.slot) * static_cast<std::int32_t>(kWordBytes);
                                const std::int32_t dstBase =
                                    -static_cast<std::int32_t>(dstIt.slot) * static_cast<std::int32_t>(kWordBytes);
                                for (asWORD w = 0; w < dwords;) {
                                    if constexpr (kPtrBytes == 8) {
                                        if (w + 2 <= dwords) {
                                            asmjit::x86::Gp tmp = cc.new_gp_ptr("t2_cpq");
                                            cc.mov(tmp, asmjit::x86::qword_ptr(
                                                            fpPtr, srcBase + static_cast<std::int32_t>(w * 4)));
                                            cc.mov(asmjit::x86::qword_ptr(fpPtr,
                                                                          dstBase + static_cast<std::int32_t>(w * 4)),
                                                   tmp);
                                            w = static_cast<asWORD>(w + 2);
                                            continue;
                                        }
                                    }
                                    asmjit::x86::Gp tmp = cc.new_gp32("t2_cpd");
                                    cc.mov(tmp,
                                           asmjit::x86::dword_ptr(fpPtr, srcBase + static_cast<std::int32_t>(w * 4)));
                                    cc.mov(asmjit::x86::dword_ptr(fpPtr, dstBase + static_cast<std::int32_t>(w * 4)),
                                           tmp);
                                    ++w;
                                }
                            }
                            continue;
                        }
                    }
                }
                FlushVStack();
                SyncAllRegsToFrame();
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
                pendingFma.active = false;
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
                            cc.movaps(lane, vit->second);
                        } else if (byteOff == static_cast<short>(config.vec3.yOffset)) {
                            cc.pshufd(lane, vit->second, asmjit::imm(0x55));
                        } else {
                            cc.pshufd(lane, vit->second, asmjit::imm(0xAA));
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
                const std::int32_t totalOff = -static_cast<std::int32_t>(off) * static_cast<std::int32_t>(kWordBytes) +
                                              static_cast<std::int32_t>(byteOff);
                if (i + 1 < analysis.insts.size() && !analysis.insts[i + 1].isJumpTarget &&
                    !analysis.insts[i + 1].hasJitEntry) {
                    const auto& next = analysis.insts[i + 1];
                    const asDWORD* nip = bc + next.wordOffset;
                    if (next.opcode == asBC_RDR4 || next.opcode == asBC_WRTV4) {
                        if (next.opcode == asBC_RDR4) {
                            const short dst = ReadBcSWordArg0(nip);
                            bbConstInt32.erase(dst);
                            if (auto fit = floatRegs.find(dst); fit != floatRegs.end()) {
                                cc.movss(fit->second, asmjit::x86::dword_ptr(fpPtr, totalOff));
                            } else {
                                asmjit::x86::Gp v = cc.new_gp32("t2_lv_r4");
                                cc.mov(v, asmjit::x86::dword_ptr(fpPtr, totalOff));
                                StoreIntVal(dst, v);
                            }
                        } else {
                            asmjit::x86::Gp v = cc.new_gp32("t2_lv_w4");
                            LoadAny32(v, ReadBcSWordArg0(nip));
                            cc.mov(asmjit::x86::dword_ptr(fpPtr, totalOff), v);
                        }
                        if (!IsValueRegDeadAfter(analysis, static_cast<const asCScriptFunction*>(func), i + 2)) {
                            asmjit::x86::Gp p = cc.new_gp_ptr("t2_lvobj");
                            cc.lea(p, asmjit::x86::ptr(fpPtr, totalOff));
                            cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                        }
                        ClearVReg();
                        ++i;
                        continue;
                    }
                }
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_lvobj");
                cc.lea(p, asmjit::x86::ptr(fpPtr, totalOff));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                ClearVReg();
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
                    pendingFma.active = false;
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
                            SetVRegInt32(bits);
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
                            asmjit::x86::Vec pz = cc.new_xmm("t2_sqrt_pz");
                            cc.xorps(pz, pz);
                            cc.maxss(z, x);
                            cc.addss(z, pz);
                            cc.sqrtss(z, z);
                            SetVRegFloat32(z);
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
                            SetVRegFloat32(x);
                            ++stats.intrinsicHits;
                            continue;
                        }
                    }
                    const ArrayOpInfo arr = ClassifyArrayOp(callee);
                    if (arr.matched && vStack.size() >= 2) {
                        bool hasPrefixRPtr = false;
                        for (std::size_t pi = 0; pi + 2 < vStack.size(); ++pi) {
                            if (vStack[pi].kind == VStackKind::PshRPtr) {
                                hasPrefixRPtr = true;
                                break;
                            }
                        }
                        const VStackItem idxIt = vStack[vStack.size() - 2];
                        const VStackItem arrIt = vStack[vStack.size() - 1];
                        const bool supportedArr = (arrIt.kind == VStackKind::PshVPtr || arrIt.kind == VStackKind::PGA ||
                                                   arrIt.kind == VStackKind::PshGPtr);
                        if (!hasPrefixRPtr && supportedArr &&
                            (idxIt.kind == VStackKind::PshV4 || idxIt.kind == VStackKind::PshC4)) {
                            vStack.resize(vStack.size() - 2);
                            HoistedArrayKey arrKey;
                            if (arrIt.kind == VStackKind::PshVPtr) {
                                arrKey = HoistedArrayKey{HoistedArrayKind::LocalSlot, arrIt.slot, 0};
                            } else if (arrIt.kind == VStackKind::PGA) {
                                arrKey = HoistedArrayKey{HoistedArrayKind::GlobalObj, 0, arrIt.ptr};
                            } else {
                                arrKey = HoistedArrayKey{HoistedArrayKind::GlobalHandle, 0, arrIt.ptr};
                            }
                            asmjit::x86::Gp idx = cc.new_gp32("t2_ai");
                            asmjit::Label ok = cc.new_label();
                            asmjit::Label oobLbl = AddColdStub([this, ip]() {
                                FlushVmStateForThrow();
                                asmjit::InvokeNode* oCall = nullptr;
                                cc.invoke(asmjit::Out(oCall), asmjit::imm(&JitArrayOutOfBounds),
                                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                                oCall->set_arg(0, regsPtr);
                                oCall->set_arg(1, asmjit::imm(ip));
                                cc.jmp(exitLabel);
                            });
                            asmjit::Label nullLbl = AddColdStub([this, ip]() {
                                FlushVmStateForThrow();
                                asmjit::InvokeNode* nCall = nullptr;
                                cc.invoke(asmjit::Out(nCall), asmjit::imm(&JitChkRef),
                                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                                nCall->set_arg(0, regsPtr);
                                nCall->set_arg(1, asmjit::imm(ip));
                                cc.jmp(exitLabel);
                            });
                            if (idxIt.kind == VStackKind::PshC4) {
                                cc.mov(idx, asmjit::imm(idxIt.imm32));
                            } else {
                                LoadIntVal(idx, idxIt.slot);
                            }
                            const HoistedArrayState* hs =
                                config.enableArrayLicm ? FindHoistedArray(i, arrKey) : nullptr;
                            asmjit::x86::Gp buf = cc.new_gp_ptr("t2_ab");
                            if (hs != nullptr) {
                                cc.cmp(idx, hs->countReg);
                                cc.jb(ok);
                                cc.test(hs->arrayReg, hs->arrayReg);
                                cc.jz(nullLbl);
                                cc.jmp(oobLbl);
                            } else {
                                asmjit::x86::Gp aPtr = cc.new_gp_ptr("t2_ap");
                                asmjit::x86::Gp cnt = cc.new_gp32("t2_ac");
                                if (arrIt.kind == VStackKind::PshVPtr) {
                                    cc.mov(aPtr, FpSlot(arrIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                                } else if (arrIt.kind == VStackKind::PGA) {
                                    cc.mov(aPtr, asmjit::imm(arrIt.ptr));
                                } else {
                                    asmjit::x86::Gp gp = cc.new_gp_ptr("t2_agp");
                                    cc.mov(gp, asmjit::imm(arrIt.ptr));
                                    cc.mov(aPtr, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
                                }
                                cc.test(aPtr, aPtr);
                                cc.jz(nullLbl);
                                cc.mov(buf, asmjit::x86::ptr(aPtr,
                                                             static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                                             static_cast<std::uint32_t>(kPtrBytes)));
                                cc.test(buf, buf);
                                cc.jz(oobLbl);
                                cc.mov(cnt, asmjit::x86::dword_ptr(
                                                buf, static_cast<std::int32_t>(config.arrayAccess.countOffset)));
                                cc.cmp(idx, cnt);
                                cc.jae(oobLbl);
                            }
                            cc.bind(ok);
                            asmjit::x86::Gp idxZ = cc.new_gp_ptr("t2_aiz");
                            if constexpr (kPtrBytes == 8) {
                                cc.mov(idxZ.r32(), idx);
                            } else {
                                cc.mov(idxZ, idx);
                            }
                            const std::uint32_t strideShift =
                                (arr.stride == 8) ? 3u : (arr.stride == 4 ? 2u : (arr.stride == 2 ? 1u : 0u));
                            asmjit::x86::Gp elemPtr = cc.new_gp_ptr("t2_aelem");
                            if (hs != nullptr) {
                                cc.lea(elemPtr, asmjit::x86::ptr(hs->dataReg, idxZ, strideShift, 0));
                            } else {
                                cc.lea(elemPtr,
                                       asmjit::x86::ptr(buf, idxZ, strideShift,
                                                        static_cast<std::int32_t>(config.arrayAccess.dataOffset)));
                            }
                            cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), elemPtr);
                            ClearVReg();
                            ++stats.intrinsicHits;
                            continue;
                        }
                    }
                    if (TryEmitDirectNativeVStack(i, callee)) {
                        std::uint32_t eff = NativeEffectFlags::kNone;
                        const auto eit = config.nativeEffectFlags.find(callee->id);
                        if (eit != config.nativeEffectFlags.end()) {
                            eff = eit->second;
                        }
                        if (!IsPureNoEntityDestroy(callee) && (eff & NativeEffectFlags::kNoEntityDestroy) == 0u) {
                            bbEvGuards.clear();
                        }
                        ++stats.directNativeCalls;
                        continue;
                    }
                }
                bbEvGuards.clear();
                asmjit::Label done = cc.new_label();
                EmitSysSlow(ip, funcId, done);
                cc.bind(done);
                continue;
            }
            case asBC_CALL: {
                const asDWORD funcId = ReadBcDWordArg(ip, 1);
                pendingFma.active = false;
                bbEvGuards.clear();
                EmitCallScriptOptimized(i, ip, nextIp, funcId);
                if (lastWasExit) {
                    unreachable = true;
                }
                continue;
            }
            case asBC_CALLINTF: {
                const asDWORD funcId = ReadBcDWordArg(ip, 1);
                pendingFma.active = false;
                bbEvGuards.clear();
                EmitCallIntfPic(i, ip, nextIp, funcId);
                if (lastWasExit) {
                    unreachable = true;
                }
                continue;
            }
            case asBC_CALLBND: {
                const asDWORD funcId = ReadBcDWordArg(ip, 1);
                pendingFma.active = false;
                bbEvGuards.clear();
                EmitCallBoundPic(ip, nextIp, funcId);
                if (lastWasExit) {
                    unreachable = true;
                }
                continue;
            }
            case asBC_CpyRtoV4: {
                if (vStack.empty()) {
                    const short s = ReadBcSWordArg0(ip);
                    bbConstInt32.erase(s);
                    if (vregKind == VRegKind::Int32) {
                        if (auto it = intRegs.find(s); it != intRegs.end()) {
                            cc.mov(it->second, vregGp);
                        } else if (auto fit = floatRegs.find(s); fit != floatRegs.end()) {
                            cc.movd(fit->second, vregGp);
                        } else {
                            cc.mov(FpSlot(s, 4), vregGp);
                        }
                        continue;
                    }
                    if (vregKind == VRegKind::Float32) {
                        if (auto fit = floatRegs.find(s); fit != floatRegs.end()) {
                            cc.movaps(fit->second, vregVec);
                        } else if (auto it = intRegs.find(s); it != intRegs.end()) {
                            cc.movd(it->second, vregVec);
                        } else {
                            cc.movss(FpSlot(s, 4), vregVec);
                        }
                        continue;
                    }
                }
                break;
            }
            case asBC_CHKREF: {
                if (!vStack.empty()) {
                    const VStackItem& top = vStack.back();
                    if (top.kind == VStackKind::PshVPtr || top.kind == VStackKind::PGA ||
                        top.kind == VStackKind::PshGPtr) {
                        asmjit::x86::Gp p = cc.new_gp_ptr("t2_chkr_v");
                        asmjit::Label ok = cc.new_label();
                        if (top.kind == VStackKind::PshVPtr) {
                            cc.mov(p, FpSlot(top.slot, static_cast<std::uint32_t>(kPtrBytes)));
                        } else if (top.kind == VStackKind::PGA) {
                            cc.mov(p, asmjit::imm(top.ptr));
                        } else {
                            asmjit::x86::Gp gp = cc.new_gp_ptr("t2_chkr_gp");
                            cc.mov(gp, asmjit::imm(top.ptr));
                            cc.mov(p, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
                        }
                        cc.test(p, p);
                        cc.jnz(ok);
                        FlushVmStateForThrow();
                        {
                            asmjit::InvokeNode* call = nullptr;
                            cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                            call->set_arg(0, regsPtr);
                            call->set_arg(1, asmjit::imm(ip));
                        }
                        cc.jmp(exitLabel);
                        cc.bind(ok);
                        continue;
                    }
                }
                break;
            }
            case asBC_RefCpyV: {
                std::size_t endIdx = i;
                if (TryEmitArrayHandleIdiom(i, endIdx)) {
                    bbEvGuards.clear();
                    i = endIdx;
                    continue;
                }
                break;
            }
            case asBC_Thiscall1: {
                const asDWORD funcId = ReadBcDWordArg(ip, 1);
                if (engine != nullptr && funcId < engine->scriptFunctions.GetLength()) {
                    asCScriptFunction* callee = engine->scriptFunctions[funcId];
                    const ArrayOpInfo arr = ClassifyArrayOp(callee);
                    if (arr.matched && vStack.size() >= 2) {
                        bool hasPrefixRPtr = false;
                        for (std::size_t pi = 0; pi + 2 < vStack.size(); ++pi) {
                            if (vStack[pi].kind == VStackKind::PshRPtr) {
                                hasPrefixRPtr = true;
                                break;
                            }
                        }
                        const VStackItem idxIt = vStack[vStack.size() - 2];
                        const VStackItem arrIt = vStack[vStack.size() - 1];
                        const bool supportedArr = (arrIt.kind == VStackKind::PshVPtr || arrIt.kind == VStackKind::PGA ||
                                                   arrIt.kind == VStackKind::PshGPtr);
                        if (!hasPrefixRPtr && supportedArr &&
                            (idxIt.kind == VStackKind::PshV4 || idxIt.kind == VStackKind::PshC4)) {
                            vStack.resize(vStack.size() - 2);
                            HoistedArrayKey arrKey;
                            if (arrIt.kind == VStackKind::PshVPtr) {
                                arrKey = HoistedArrayKey{HoistedArrayKind::LocalSlot, arrIt.slot, 0};
                            } else if (arrIt.kind == VStackKind::PGA) {
                                arrKey = HoistedArrayKey{HoistedArrayKind::GlobalObj, 0, arrIt.ptr};
                            } else {
                                arrKey = HoistedArrayKey{HoistedArrayKind::GlobalHandle, 0, arrIt.ptr};
                            }
                            asmjit::x86::Gp idx = cc.new_gp32("t2_tcai");
                            asmjit::Label ok = cc.new_label();
                            asmjit::Label oobLbl = AddColdStub([this, ip]() {
                                FlushVmStateForThrow();
                                asmjit::InvokeNode* oCall = nullptr;
                                cc.invoke(asmjit::Out(oCall), asmjit::imm(&JitArrayOutOfBounds),
                                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                                oCall->set_arg(0, regsPtr);
                                oCall->set_arg(1, asmjit::imm(ip));
                                cc.jmp(exitLabel);
                            });
                            asmjit::Label nullLbl = AddColdStub([this, ip]() {
                                FlushVmStateForThrow();
                                asmjit::InvokeNode* nCall = nullptr;
                                cc.invoke(asmjit::Out(nCall), asmjit::imm(&JitChkRef),
                                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                                nCall->set_arg(0, regsPtr);
                                nCall->set_arg(1, asmjit::imm(ip));
                                cc.jmp(exitLabel);
                            });
                            if (idxIt.kind == VStackKind::PshC4) {
                                cc.mov(idx, asmjit::imm(idxIt.imm32));
                            } else {
                                LoadIntVal(idx, idxIt.slot);
                            }
                            const HoistedArrayState* hs =
                                config.enableArrayLicm ? FindHoistedArray(i, arrKey) : nullptr;
                            asmjit::x86::Gp buf = cc.new_gp_ptr("t2_tcab");
                            if (hs != nullptr) {
                                cc.cmp(idx, hs->countReg);
                                cc.jb(ok);
                                cc.test(hs->arrayReg, hs->arrayReg);
                                cc.jz(nullLbl);
                                cc.jmp(oobLbl);
                            } else {
                                asmjit::x86::Gp aPtr = cc.new_gp_ptr("t2_tcap");
                                asmjit::x86::Gp cnt = cc.new_gp32("t2_tcac");
                                if (arrIt.kind == VStackKind::PshVPtr) {
                                    cc.mov(aPtr, FpSlot(arrIt.slot, static_cast<std::uint32_t>(kPtrBytes)));
                                } else if (arrIt.kind == VStackKind::PGA) {
                                    cc.mov(aPtr, asmjit::imm(arrIt.ptr));
                                } else {
                                    asmjit::x86::Gp gp = cc.new_gp_ptr("t2_tcagp");
                                    cc.mov(gp, asmjit::imm(arrIt.ptr));
                                    cc.mov(aPtr, asmjit::x86::ptr(gp, 0, static_cast<std::uint32_t>(kPtrBytes)));
                                }
                                cc.test(aPtr, aPtr);
                                cc.jz(nullLbl);
                                cc.mov(buf, asmjit::x86::ptr(aPtr,
                                                             static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                                             static_cast<std::uint32_t>(kPtrBytes)));
                                cc.test(buf, buf);
                                cc.jz(oobLbl);
                                cc.mov(cnt, asmjit::x86::dword_ptr(
                                                buf, static_cast<std::int32_t>(config.arrayAccess.countOffset)));
                                cc.cmp(idx, cnt);
                                cc.jae(oobLbl);
                            }
                            cc.bind(ok);
                            asmjit::x86::Gp idxZ = cc.new_gp_ptr("t2_tcaiz");
                            if constexpr (kPtrBytes == 8) {
                                cc.mov(idxZ.r32(), idx);
                            } else {
                                cc.mov(idxZ, idx);
                            }
                            const std::uint32_t strideShift =
                                (arr.stride == 8) ? 3u : (arr.stride == 4 ? 2u : (arr.stride == 2 ? 1u : 0u));
                            asmjit::x86::Gp elemPtr = cc.new_gp_ptr("t2_tcaelem");
                            if (hs != nullptr) {
                                cc.lea(elemPtr, asmjit::x86::ptr(hs->dataReg, idxZ, strideShift, 0));
                            } else {
                                cc.lea(elemPtr,
                                       asmjit::x86::ptr(buf, idxZ, strideShift,
                                                        static_cast<std::int32_t>(config.arrayAccess.dataOffset)));
                            }
                            cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), elemPtr);
                            ClearVReg();
                            ++stats.intrinsicHits;
                            continue;
                        }
                    }
                }
                FlushVmState();
                {
                    asmjit::x86::Gp stop = cc.new_gp32("t2_tc1_stop");
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallThiscall1),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                    call->set_arg(2, asmjit::imm(funcId));
                    call->set_ret(0, stop);
                    EmitReturnIfNonZero(stop);
                    ReloadVmState();
                }
                continue;
            }
            case asBC_RET: {
                MaterializeVReg();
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

            // Flush virtual stack and virtualized valueRegister before control flow or general instructions.
            pendingFma.active = false;
            MaterializeVReg();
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
                const int imm = ReadBcIntArg(ip, 2);
                LoadIntVal(v, ReadBcSWordArg1(ip));
                if (imm > 0 && (imm & (imm - 1)) == 0) {
                    int shift = 0;
                    int t = imm;
                    while (t > 1) {
                        t >>= 1;
                        ++shift;
                    }
                    if (shift > 0) {
                        cc.shl(v, asmjit::imm(shift));
                    }
                } else {
                    cc.imul(v, v, asmjit::imm(imm));
                }
                StoreIntVal(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_IncVi: {
                const short s = ReadBcSWordArg0(ip);
                bbConstInt32.erase(s);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.inc(it->second);
                } else {
                    cc.inc(FpSlot(s, 4));
                }
                break;
            }
            case asBC_DecVi: {
                const short s = ReadBcSWordArg0(ip);
                bbConstInt32.erase(s);
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.dec(it->second);
                } else {
                    cc.dec(FpSlot(s, 4));
                }
                break;
            }
            case asBC_SetV1: {
                const short s = ReadBcSWordArg0(ip);
                bbConstInt32.erase(s);
                const asDWORD imm = ReadBcDWordArg(ip, 1) & 0xFFu;
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.mov(it->second, asmjit::imm(imm));
                } else if (auto fit = floatRegs.find(s); fit != floatRegs.end()) {
                    asmjit::x86::Gp tmp = cc.new_gp32("t2_s1f");
                    cc.mov(tmp, asmjit::imm(imm));
                    cc.movd(fit->second, tmp);
                } else {
                    cc.mov(FpSlot(s, 4), asmjit::imm(imm));
                }
                break;
            }
            case asBC_SetV2: {
                const short s = ReadBcSWordArg0(ip);
                bbConstInt32.erase(s);
                const asDWORD imm = ReadBcDWordArg(ip, 1) & 0xFFFFu;
                if (auto it = intRegs.find(s); it != intRegs.end()) {
                    cc.mov(it->second, asmjit::imm(imm));
                } else if (auto fit = floatRegs.find(s); fit != floatRegs.end()) {
                    asmjit::x86::Gp tmp = cc.new_gp32("t2_s2f");
                    cc.mov(tmp, asmjit::imm(imm));
                    cc.movd(fit->second, tmp);
                } else {
                    cc.mov(FpSlot(s, 4), asmjit::imm(imm));
                }
                break;
            }
            case asBC_SetV4: {
                const short s = ReadBcSWordArg0(ip);
                const asDWORD imm = ReadBcDWordArg(ip, 1);
                if (!taintedSlots.count(s)) {
                    bbConstInt32[s] = static_cast<std::uint32_t>(imm);
                } else {
                    bbConstInt32.erase(s);
                }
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
                bbConstInt32.erase(s);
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
                if (auto cit = bbConstInt32.find(src); cit != bbConstInt32.end() && !taintedSlots.count(dst)) {
                    bbConstInt32[dst] = cit->second;
                } else {
                    bbConstInt32.erase(dst);
                }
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
                bbConstInt32.erase(dst);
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
                const short dst = ReadBcSWordArg0(ip);
                bbConstInt32.erase(dst);
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_gp");
                asmjit::x86::Gp v = cc.new_gp32("t2_gv");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
                cc.mov(v, asmjit::x86::dword_ptr(p));
                StoreAny32(dst, v);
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
                const short dstSlot = ReadBcSWordArg0(ip);
                const short lhsSlot = ReadBcSWordArg1(ip);
                const short rhsSlot = ReadBcSWordArg2(ip);
                if (auto cit = bbConstInt32.find(rhsSlot); cit != bbConstInt32.end() && cit->second != 0u &&
                                                           static_cast<std::int32_t>(cit->second) != INT_MIN) {
                    const std::int32_t d = static_cast<std::int32_t>(cit->second);
                    const bool isDiv = (inst.opcode == asBC_DIVi);
                    if (d == 1) {
                        asmjit::x86::Gp r = cc.new_gp32("t2_cd_1");
                        if (isDiv) {
                            LoadIntVal(r, lhsSlot);
                        } else {
                            cc.xor_(r, r);
                        }
                        StoreIntVal(dstSlot, r);
                        break;
                    }
                    if (d == -1) {
                        asmjit::x86::Gp r = cc.new_gp32("t2_cd_m1");
                        asmjit::Label ok = cc.new_label();
                        LoadIntVal(r, lhsSlot);
                        cc.cmp(r, asmjit::imm(INT_MIN));
                        cc.jne(ok);
                        FlushVmState();
                        {
                            asmjit::InvokeNode* call = nullptr;
                            cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivOverflow),
                                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                            call->set_arg(0, regsPtr);
                            call->set_arg(1, asmjit::imm(ip));
                        }
                        cc.jmp(exitLabel);
                        cc.bind(ok);
                        if (isDiv) {
                            cc.neg(r);
                        } else {
                            cc.xor_(r, r);
                        }
                        StoreIntVal(dstSlot, r);
                        break;
                    }
                    const std::uint32_t ad =
                        (d < 0) ? (0u - static_cast<std::uint32_t>(d)) : static_cast<std::uint32_t>(d);
                    if ((ad & (ad - 1u)) == 0u) {
                        int k = 0;
                        std::uint32_t tmpAd = ad;
                        while (tmpAd > 1u) {
                            tmpAd >>= 1u;
                            ++k;
                        }
                        asmjit::x86::Gp lhs = cc.new_gp32("t2_cdp_l");
                        asmjit::x86::Gp bias = cc.new_gp32("t2_cdp_b");
                        asmjit::x86::Gp q = cc.new_gp32("t2_cdp_q");
                        LoadIntVal(lhs, lhsSlot);
                        cc.mov(bias, lhs);
                        cc.sar(bias, asmjit::imm(31));
                        cc.shr(bias, asmjit::imm(32 - k));
                        cc.mov(q, lhs);
                        cc.add(q, bias);
                        cc.sar(q, asmjit::imm(k));
                        if (d < 0) {
                            cc.neg(q);
                        }
                        if (isDiv) {
                            StoreIntVal(dstSlot, q);
                        } else {
                            asmjit::x86::Gp prod = cc.new_gp32("t2_cdp_p");
                            cc.mov(prod, q);
                            cc.shl(prod, asmjit::imm(k));
                            if (d < 0) {
                                cc.add(lhs, prod);
                            } else {
                                cc.sub(lhs, prod);
                            }
                            StoreIntVal(dstSlot, lhs);
                        }
                        break;
                    }
                    const SignedDivMagic mg = ComputeSignedDivMagic(d);
                    asmjit::x86::Gp lhs = cc.new_gp32("t2_cdm_l");
                    asmjit::x86::Gp mreg = cc.new_gp32("t2_cdm_m");
                    asmjit::x86::Gp hi = cc.new_gp32("t2_cdm_hi");
                    asmjit::x86::Gp lo = cc.new_gp32("t2_cdm_lo");
                    LoadIntVal(lhs, lhsSlot);
                    cc.mov(lo, lhs);
                    cc.mov(mreg, asmjit::imm(static_cast<std::uint32_t>(mg.multiplier)));
                    cc.imul(hi, lo, mreg);
                    if (d > 0 && mg.multiplier < 0) {
                        cc.add(hi, lhs);
                    } else if (d < 0 && mg.multiplier > 0) {
                        cc.sub(hi, lhs);
                    }
                    if (mg.shift > 0) {
                        cc.sar(hi, asmjit::imm(mg.shift));
                    }
                    asmjit::x86::Gp sgn = cc.new_gp32("t2_cdm_s");
                    cc.mov(sgn, hi);
                    cc.shr(sgn, asmjit::imm(31));
                    cc.add(hi, sgn);
                    if (isDiv) {
                        StoreIntVal(dstSlot, hi);
                    } else {
                        asmjit::x86::Gp prod = cc.new_gp32("t2_cdm_p");
                        cc.imul(prod, hi, asmjit::imm(d));
                        cc.sub(lhs, prod);
                        StoreIntVal(dstSlot, lhs);
                    }
                    break;
                }
                asmjit::x86::Gp divisor = cc.new_gp32("t2_div_rhs");
                asmjit::x86::Gp dividend = cc.new_gp32("t2_div_lhs");
                asmjit::x86::Gp rem = cc.new_gp32("t2_div_rem");
                asmjit::Label ok = cc.new_label();
                asmjit::Label normal = cc.new_label();
                LoadIntVal(divisor, rhsSlot);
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
                LoadIntVal(dividend, lhsSlot);
                cc.cmp(divisor, asmjit::imm(-1));
                cc.jne(normal);
                cc.cmp(dividend, asmjit::imm(INT_MIN));
                cc.jne(normal);
                FlushVmState();
                {
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivOverflow),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                }
                cc.jmp(exitLabel);
                cc.bind(normal);
                cc.cdq(rem, dividend);
                cc.idiv(rem, dividend, divisor);
                StoreIntVal(dstSlot, inst.opcode == asBC_DIVi ? dividend : rem);
                break;
            }
            case asBC_DIVu:
            case asBC_MODu: {
                const short dstSlot = ReadBcSWordArg0(ip);
                const short lhsSlot = ReadBcSWordArg1(ip);
                const short rhsSlot = ReadBcSWordArg2(ip);
                if (auto cit = bbConstInt32.find(rhsSlot); cit != bbConstInt32.end() && cit->second != 0u) {
                    const std::uint32_t d = cit->second;
                    const bool isDiv = (inst.opcode == asBC_DIVu);
                    if (d == 1u) {
                        asmjit::x86::Gp r = cc.new_gp32("t2_cu_1");
                        if (isDiv) {
                            LoadIntVal(r, lhsSlot);
                        } else {
                            cc.xor_(r, r);
                        }
                        StoreIntVal(dstSlot, r);
                        break;
                    }
                    if ((d & (d - 1u)) == 0u) {
                        int k = 0;
                        std::uint32_t tmpD = d;
                        while (tmpD > 1u) {
                            tmpD >>= 1u;
                            ++k;
                        }
                        asmjit::x86::Gp r = cc.new_gp32("t2_cup_r");
                        LoadIntVal(r, lhsSlot);
                        if (isDiv) {
                            cc.shr(r, asmjit::imm(k));
                        } else {
                            cc.and_(r, asmjit::imm(d - 1u));
                        }
                        StoreIntVal(dstSlot, r);
                        break;
                    }
                    const UnsignedDivMagic mg = ComputeUnsignedDivMagic(d);
                    asmjit::x86::Gp lhs = cc.new_gp32("t2_cum_l");
                    asmjit::x86::Gp mreg = cc.new_gp32("t2_cum_m");
                    asmjit::x86::Gp hi = cc.new_gp32("t2_cum_hi");
                    asmjit::x86::Gp lo = cc.new_gp32("t2_cum_lo");
                    LoadIntVal(lhs, lhsSlot);
                    cc.mov(lo, lhs);
                    cc.mov(mreg, asmjit::imm(mg.multiplier));
                    cc.mul(hi, lo, mreg);
                    if (mg.add) {
                        asmjit::x86::Gp tmp = cc.new_gp32("t2_cum_t");
                        cc.mov(tmp, lhs);
                        cc.sub(tmp, hi);
                        cc.shr(tmp, asmjit::imm(1));
                        cc.add(hi, tmp);
                        if (mg.shift > 1) {
                            cc.shr(hi, asmjit::imm(mg.shift - 1));
                        }
                    } else if (mg.shift > 0) {
                        cc.shr(hi, asmjit::imm(mg.shift));
                    }
                    if (isDiv) {
                        StoreIntVal(dstSlot, hi);
                    } else {
                        asmjit::x86::Gp prod = cc.new_gp32("t2_cum_p");
                        cc.imul(prod, hi, asmjit::imm(d));
                        cc.sub(lhs, prod);
                        StoreIntVal(dstSlot, lhs);
                    }
                    break;
                }
                asmjit::x86::Gp divisor = cc.new_gp32("t2_udiv_rhs");
                asmjit::x86::Gp dividend = cc.new_gp32("t2_udiv_lhs");
                asmjit::x86::Gp rem = cc.new_gp32("t2_udiv_rem");
                asmjit::Label ok = cc.new_label();
                LoadIntVal(divisor, rhsSlot);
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
                LoadIntVal(dividend, lhsSlot);
                cc.xor_(rem, rem);
                cc.div(rem, dividend, divisor);
                StoreIntVal(dstSlot, inst.opcode == asBC_DIVu ? dividend : rem);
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
                cc.xorps(v, v);
                cc.cvtsi2ss(v, i);
                StoreAny32FromXmm(s, v);
                break;
            }
            case asBC_fTOi: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Vec f = cc.new_xmm("t2_ftoi_f");
                asmjit::x86::Gp v = cc.new_gp32("t2_ftoi_v");
                LoadFloatVal(f, s);
                cc.cvttss2si(v, f);
                StoreAny32(s, v);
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
                const std::int32_t fieldOff = static_cast<std::int32_t>(ReadBcSWordArg0(ip));
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_lthisr");
                asmjit::Label ok = cc.new_label();
                if (hasThisReg) {
                    cc.mov(p, thisReg);
                } else {
                    cc.mov(p, FpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                }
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
                if (i + 1 < analysis.insts.size() && !analysis.insts[i + 1].isJumpTarget &&
                    !analysis.insts[i + 1].hasJitEntry) {
                    const auto& next = analysis.insts[i + 1];
                    const asDWORD* nip = bc + next.wordOffset;
                    if (next.opcode == asBC_RDR4 || next.opcode == asBC_WRTV4) {
                        if (next.opcode == asBC_RDR4) {
                            const short dst = ReadBcSWordArg0(nip);
                            bbConstInt32.erase(dst);
                            if (auto fit = floatRegs.find(dst); fit != floatRegs.end()) {
                                cc.movss(fit->second, asmjit::x86::dword_ptr(p, fieldOff));
                            } else {
                                asmjit::x86::Gp v = cc.new_gp32("t2_lt_r4");
                                cc.mov(v, asmjit::x86::dword_ptr(p, fieldOff));
                                StoreIntVal(dst, v);
                            }
                        } else {
                            asmjit::x86::Gp v = cc.new_gp32("t2_lt_w4");
                            LoadAny32(v, ReadBcSWordArg0(nip));
                            cc.mov(asmjit::x86::dword_ptr(p, fieldOff), v);
                        }
                        if (!IsValueRegDeadAfter(analysis, static_cast<const asCScriptFunction*>(func), i + 2)) {
                            if (fieldOff != 0) {
                                cc.add(p, asmjit::imm(fieldOff));
                            }
                            cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                        }
                        ++i;
                        break;
                    }
                }
                if (fieldOff != 0) {
                    cc.add(p, asmjit::imm(fieldOff));
                }
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_LoadRObjR: {
                const std::int32_t fieldOff = static_cast<std::int32_t>(ReadBcSWordArg1(ip));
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
                if (i + 1 < analysis.insts.size() && !analysis.insts[i + 1].isJumpTarget &&
                    !analysis.insts[i + 1].hasJitEntry) {
                    const auto& next = analysis.insts[i + 1];
                    const asDWORD* nip = bc + next.wordOffset;
                    if (next.opcode == asBC_RDR4 || next.opcode == asBC_WRTV4) {
                        if (next.opcode == asBC_RDR4) {
                            const short dst = ReadBcSWordArg0(nip);
                            bbConstInt32.erase(dst);
                            if (auto fit = floatRegs.find(dst); fit != floatRegs.end()) {
                                cc.movss(fit->second, asmjit::x86::dword_ptr(p, fieldOff));
                            } else {
                                asmjit::x86::Gp v = cc.new_gp32("t2_lr_r4");
                                cc.mov(v, asmjit::x86::dword_ptr(p, fieldOff));
                                StoreIntVal(dst, v);
                            }
                        } else {
                            asmjit::x86::Gp v = cc.new_gp32("t2_lr_w4");
                            LoadAny32(v, ReadBcSWordArg0(nip));
                            cc.mov(asmjit::x86::dword_ptr(p, fieldOff), v);
                        }
                        if (!IsValueRegDeadAfter(analysis, static_cast<const asCScriptFunction*>(func), i + 2)) {
                            if (fieldOff != 0) {
                                cc.add(p, asmjit::imm(fieldOff));
                            }
                            cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                        }
                        ++i;
                        break;
                    }
                }
                if (fieldOff != 0) {
                    cc.add(p, asmjit::imm(fieldOff));
                }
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
            case asBC_ClrVPtr: {
                const short s = ReadBcSWordArg0(ip);
                InvalidateEvGuardForSlot(s, kPtrWords);
                cc.mov(FpSlot(s, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                break;
            }
            case asBC_FREE: {
                bbEvGuards.clear();
                const short varOff = ReadBcSWordArg0(ip);
                const asPWORD objTypePtr = ReadBcPtrArg(ip, 1);
                const auto* oti = reinterpret_cast<const asITypeInfo*>(objTypePtr);
                if (config.entVars.IsValid() && config.entVars.inlineRefcount && oti != nullptr &&
                    oti->GetName() != nullptr && config.entVars.typeName == oti->GetName()) {
                    asmjit::x86::Gp p = cc.new_gp_ptr("t2_free_p");
                    asmjit::Label skipFree = cc.new_label();
                    cc.mov(p, FpSlot(varOff, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.test(p, p);
                    cc.jz(skipFree);
                    cc.mov(FpSlot(varOff, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                    cc.sub(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                           asmjit::imm(1));
                    cc.jnz(skipFree);
                    cc.mov(asmjit::x86::dword_ptr(p, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                           asmjit::imm(1));
                    asmjit::InvokeNode* relCall = nullptr;
                    cc.invoke(asmjit::Out(relCall), asmjit::imm(&JitReleaseObject),
                              asmjit::FuncSignature::build<void, asSVMRegisters*, void*, asPWORD>());
                    relCall->set_arg(0, regsPtr);
                    relCall->set_arg(1, p);
                    relCall->set_arg(2, asmjit::imm(objTypePtr));
                    cc.bind(skipFree);
                    break;
                }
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
            case asBC_REFCPY: {
                bbEvGuards.clear();
                const asPWORD objTypePtr = ReadBcPtrArg(ip, 1);
                const auto* oti = reinterpret_cast<const asITypeInfo*>(objTypePtr);
                if (config.entVars.IsValid() && config.entVars.inlineRefcount && oti != nullptr &&
                    oti->GetName() != nullptr && config.entVars.typeName == oti->GetName()) {
                    asmjit::x86::Gp dPtr = cc.new_gp_ptr("t2_rc_dp");
                    asmjit::x86::Gp sObj = cc.new_gp_ptr("t2_rc_s");
                    asmjit::x86::Gp dOld = cc.new_gp_ptr("t2_rc_old");
                    asmjit::Label okPtr = cc.new_label();
                    asmjit::Label skipAdd = cc.new_label();
                    asmjit::Label doneRc = cc.new_label();
                    cc.mov(dPtr, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.add(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                    cc.test(dPtr, dPtr);
                    cc.jnz(okPtr);
                    FlushVmState();
                    {
                        asmjit::InvokeNode* errCall = nullptr;
                        cc.invoke(asmjit::Out(errCall), asmjit::imm(&JitChkRef),
                                  asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                        errCall->set_arg(0, regsPtr);
                        errCall->set_arg(1, asmjit::imm(ip));
                    }
                    cc.jmp(exitLabel);
                    cc.bind(okPtr);
                    cc.mov(sObj, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.mov(dOld, asmjit::x86::ptr(dPtr, 0, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.cmp(dOld, sObj);
                    cc.je(doneRc);
                    cc.test(sObj, sObj);
                    cc.jz(skipAdd);
                    cc.add(asmjit::x86::dword_ptr(sObj, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                           asmjit::imm(1));
                    cc.bind(skipAdd);
                    cc.mov(asmjit::x86::ptr(dPtr, 0, static_cast<std::uint32_t>(kPtrBytes)), sObj);
                    cc.test(dOld, dOld);
                    cc.jz(doneRc);
                    cc.sub(asmjit::x86::dword_ptr(dOld, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                           asmjit::imm(1));
                    cc.jnz(doneRc);
                    cc.mov(asmjit::x86::dword_ptr(dOld, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                           asmjit::imm(1));
                    asmjit::InvokeNode* relCall = nullptr;
                    cc.invoke(asmjit::Out(relCall), asmjit::imm(&JitReleaseObject),
                              asmjit::FuncSignature::build<void, asSVMRegisters*, void*, asPWORD>());
                    relCall->set_arg(0, regsPtr);
                    relCall->set_arg(1, dOld);
                    relCall->set_arg(2, asmjit::imm(objTypePtr));
                    cc.bind(doneRc);
                    break;
                }
                FlushVmState();
                asmjit::x86::Gp stop = cc.new_gp32("t2_rc_stop");
                asmjit::InvokeNode* call = nullptr;
                cc.invoke(asmjit::Out(call), asmjit::imm(&JitExecRefCpy),
                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asPWORD>());
                call->set_arg(0, regsPtr);
                call->set_arg(1, asmjit::imm(ip));
                call->set_arg(2, asmjit::imm(objTypePtr));
                call->set_ret(0, stop);
                EmitReturnIfNonZero(stop);
                ReloadVmState();
                break;
            }
            case asBC_RefCpyV: {
                bbEvGuards.clear();
                const short varOff = ReadBcSWordArg0(ip);
                const asPWORD objTypePtr = ReadBcPtrArg(ip, 1);
                const auto* oti = reinterpret_cast<const asITypeInfo*>(objTypePtr);
                if (config.entVars.IsValid() && config.entVars.inlineRefcount && oti != nullptr &&
                    oti->GetName() != nullptr && config.entVars.typeName == oti->GetName()) {
                    asmjit::x86::Gp sObj = cc.new_gp_ptr("t2_rcv_s");
                    asmjit::x86::Gp dOld = cc.new_gp_ptr("t2_rcv_old");
                    asmjit::Label skipAdd = cc.new_label();
                    asmjit::Label doneRc = cc.new_label();
                    cc.mov(sObj, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.mov(dOld, FpSlot(varOff, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.cmp(dOld, sObj);
                    cc.je(doneRc);
                    cc.test(sObj, sObj);
                    cc.jz(skipAdd);
                    cc.add(asmjit::x86::dword_ptr(sObj, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                           asmjit::imm(1));
                    cc.bind(skipAdd);
                    cc.mov(FpSlot(varOff, static_cast<std::uint32_t>(kPtrBytes)), sObj);
                    cc.test(dOld, dOld);
                    cc.jz(doneRc);
                    cc.sub(asmjit::x86::dword_ptr(dOld, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                           asmjit::imm(1));
                    cc.jnz(doneRc);
                    cc.mov(asmjit::x86::dword_ptr(dOld, static_cast<std::int32_t>(config.entVars.refCountOffset)),
                           asmjit::imm(1));
                    asmjit::InvokeNode* relCall = nullptr;
                    cc.invoke(asmjit::Out(relCall), asmjit::imm(&JitReleaseObject),
                              asmjit::FuncSignature::build<void, asSVMRegisters*, void*, asPWORD>());
                    relCall->set_arg(0, regsPtr);
                    relCall->set_arg(1, dOld);
                    relCall->set_arg(2, asmjit::imm(objTypePtr));
                    cc.bind(doneRc);
                    break;
                }
                FlushVmState();
                asmjit::x86::Gp stop = cc.new_gp32("t2_rcv_stop");
                asmjit::InvokeNode* call = nullptr;
                cc.invoke(asmjit::Out(call), asmjit::imm(&JitExecRefCpyV),
                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asPWORD, short>());
                call->set_arg(0, regsPtr);
                call->set_arg(1, asmjit::imm(ip));
                call->set_arg(2, asmjit::imm(objTypePtr));
                call->set_arg(3, asmjit::imm(varOff));
                call->set_ret(0, stop);
                EmitReturnIfNonZero(stop);
                ReloadVmState();
                break;
            }
            case asBC_CmpPtr: {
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
            case asBC_JLowZ:
            case asBC_JLowNZ: {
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
                asmjit::x86::Gp v = cc.new_gp32("t2_vrl");
                cc.movzx(v, RegPtr(kRegValueRegister, 1));
                cc.test(v, v);
                if (outsideEntryHl != nullptr ||
                    (inst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll)) {
                    asmjit::Label fall = cc.new_label();
                    if (inst.opcode == asBC_JLowZ) {
                        cc.jnz(fall);
                    } else {
                        cc.jz(fall);
                    }
                    if (inst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll) {
                        EmitBackedgePoll(ip);
                    }
                    if (outsideEntryHl != nullptr) {
                        EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*outsideEntryHl));
                    }
                    cc.jmp(target);
                    cc.bind(fall);
                } else if (inst.opcode == asBC_JLowZ) {
                    cc.jz(target);
                } else {
                    cc.jnz(target);
                }
                break;
            }
            case asBC_JMPP: {
                const short varOff = ReadBcSWordArg0(ip);
                asmjit::x86::Gp idx = cc.new_gp32("t2_jmpp_i");
                LoadIntVal(idx, varOff);
                std::vector<asmjit::Label> caseLabels;
                bool anyOutsideHl = false;
                bool allValid = true;
                std::size_t scan = i + 1;
                while (scan < analysis.insts.size() && analysis.insts[scan].opcode == asBC_JMP &&
                       caseLabels.size() < 128) {
                    const asDWORD* jmpIp = bc + analysis.insts[scan].wordOffset;
                    const int rel = ReadBcIntArg(jmpIp, 1);
                    const std::int64_t tw = static_cast<std::int64_t>(analysis.insts[scan].wordOffset) +
                                            analysis.insts[scan].sizeWords + rel;
                    if (tw < 0) {
                        allValid = false;
                        break;
                    }
                    const auto tgtIt = analysis.wordOffsetToInst.find(static_cast<std::size_t>(tw));
                    if (tgtIt != analysis.wordOffsetToInst.end()) {
                        if (const HoistedLoopInfo* hl = FindHoistedLoopContaining(tgtIt->second);
                            hl != nullptr && IsOutsideLoop(*hl, i)) {
                            anyOutsideHl = true;
                        }
                    }
                    caseLabels.push_back(LabelForWordOffset(static_cast<std::size_t>(tw)));
                    ++scan;
                }
                asmjit::Label bailLbl = AddColdStub([this, ip]() {
                    FlushVmState();
                    asmjit::x86::Gp ipReg = cc.new_gp_ptr("t2_jmpp_ip");
                    cc.mov(ipReg, asmjit::imm(ip));
                    cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), ipReg);
                    cc.jmp(exitLabel);
                });
                if (allValid && !anyOutsideHl && caseLabels.size() >= 6) {
                    asmjit::JumpAnnotation* ann = cc.new_jump_annotation();
                    for (const asmjit::Label& lbl : caseLabels) {
                        ann->add_label(lbl);
                    }
                    asmjit::Label tblBase = cc.new_label();
                    jumpTables.push_back(JumpTable{tblBase, caseLabels});
                    cc.cmp(idx, asmjit::imm(static_cast<std::uint32_t>(caseLabels.size())));
                    cc.jae(bailLbl);
                    asmjit::x86::Gp idxZ = cc.new_gp_ptr("t2_jmpp_iz");
                    if constexpr (kPtrBytes == 8) {
                        cc.mov(idxZ.r32(), idx);
                    } else {
                        cc.mov(idxZ, idx);
                    }
                    asmjit::x86::Gp baseReg = cc.new_gp_ptr("t2_jmpp_b");
                    asmjit::x86::Gp offReg = cc.new_gp_ptr("t2_jmpp_o");
                    cc.lea(baseReg, asmjit::x86::ptr(tblBase));
                    if constexpr (kPtrBytes == 8) {
                        cc.movsxd(offReg, asmjit::x86::dword_ptr(baseReg, idxZ, 2));
                    } else {
                        cc.mov(offReg, asmjit::x86::dword_ptr(baseReg, idxZ, 2));
                    }
                    cc.add(baseReg, offReg);
                    cc.jmp(baseReg, ann);
                    lastWasExit = true;
                    break;
                }
                std::size_t caseIdx = 0;
                scan = i + 1;
                while (scan < analysis.insts.size() && analysis.insts[scan].opcode == asBC_JMP && caseIdx < 128) {
                    const asDWORD* jmpIp = bc + analysis.insts[scan].wordOffset;
                    const int rel = ReadBcIntArg(jmpIp, 1);
                    const std::int64_t tw = static_cast<std::int64_t>(analysis.insts[scan].wordOffset) +
                                            analysis.insts[scan].sizeWords + rel;
                    if (tw >= 0) {
                        const HoistedLoopInfo* outsideEntryHl = nullptr;
                        const auto tgtIt = analysis.wordOffsetToInst.find(static_cast<std::size_t>(tw));
                        if (tgtIt != analysis.wordOffsetToInst.end()) {
                            if (const HoistedLoopInfo* hl = FindHoistedLoopContaining(tgtIt->second);
                                hl != nullptr && IsOutsideLoop(*hl, i)) {
                                outsideEntryHl = hl;
                            }
                        }
                        cc.cmp(idx, asmjit::imm(static_cast<std::int32_t>(caseIdx)));
                        if (outsideEntryHl != nullptr) {
                            asmjit::Label nextCase = cc.new_label();
                            cc.jne(nextCase);
                            EmitHoistedLoopValidation(const_cast<HoistedLoopInfo&>(*outsideEntryHl));
                            cc.jmp(LabelForWordOffset(static_cast<std::size_t>(tw)));
                            cc.bind(nextCase);
                        } else {
                            cc.je(LabelForWordOffset(static_cast<std::size_t>(tw)));
                        }
                    }
                    ++caseIdx;
                    ++scan;
                }
                cc.jmp(bailLbl);
                lastWasExit = true;
                break;
            }
            case asBC_NOT: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Gp v = cc.new_gp32("t2_not");
                LoadAny32(v, s);
                cc.test(v.r8(), v.r8());
                cc.sete(v.r8());
                cc.movzx(v, v.r8());
                StoreAny32(s, v);
                break;
            }
            case asBC_SwapPtr: {
                asmjit::x86::Gp a = cc.new_gp_ptr("t2_swp_a");
                asmjit::x86::Gp b = cc.new_gp_ptr("t2_swp_b");
                cc.mov(a, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(b, SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), b);
                cc.mov(SpSlot(static_cast<int>(kPtrBytes), static_cast<std::uint32_t>(kPtrBytes)), a);
                break;
            }
            case asBC_SetG4: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_sg4_p");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
                cc.mov(asmjit::x86::dword_ptr(p), asmjit::imm(ReadBcDWordArg(ip, 1 + kPtrWords)));
                break;
            }
            case asBC_LdGRdR4: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_lgrd_p");
                asmjit::x86::Gp v = cc.new_gp32("t2_lgrd_v");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                cc.mov(v, asmjit::x86::dword_ptr(p));
                StoreAny32(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_LDV: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_ldv");
                cc.lea(p, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_OBJTYPE: {
                asmjit::x86::Gp o = cc.new_gp_ptr("t2_objt");
                cc.mov(o, asmjit::imm(ReadBcPtrArg(ip, 1)));
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), o);
                break;
            }
            case asBC_TYPEID:
                cc.sub(spPtr, asmjit::imm(4));
                cc.mov(SpSlot(0, 4), asmjit::imm(ReadBcDWordArg(ip, 1)));
                break;
            case asBC_FuncPtr: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_fp");
                cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
                cc.sub(spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
                cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
                break;
            }
            case asBC_LOADOBJ: {
                const short s = ReadBcSWordArg0(ip);
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_ldobj");
                cc.mov(p, FpSlot(s, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                cc.mov(RegPtr(kRegObjectRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
                cc.mov(FpSlot(s, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                break;
            }
            case asBC_STOREOBJ: {
                const short s = ReadBcSWordArg0(ip);
                InvalidateEvGuardForSlot(s, kPtrWords);
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_stobj");
                cc.mov(p, RegPtr(kRegObjectRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.mov(FpSlot(s, static_cast<std::uint32_t>(kPtrBytes)), p);
                cc.mov(RegPtr(kRegObjectRegister, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                break;
            }
            case asBC_RDR1: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_r1_p");
                asmjit::x86::Gp v = cc.new_gp32("t2_r1_v");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.movzx(v, asmjit::x86::byte_ptr(p));
                StoreAny32(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_RDR2: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_r2_p");
                asmjit::x86::Gp v = cc.new_gp32("t2_r2_v");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.movzx(v, asmjit::x86::word_ptr(p));
                StoreAny32(ReadBcSWordArg0(ip), v);
                break;
            }
            case asBC_RDR8: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_r8_p");
                asmjit::x86::Vec v = cc.new_xmm("t2_r8_v");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.movsd(v, asmjit::x86::qword_ptr(p));
                cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), v);
                break;
            }
            case asBC_WRTV1: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_w1_p");
                asmjit::x86::Gp v = cc.new_gp32("t2_w1_v");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                LoadAny32(v, ReadBcSWordArg0(ip));
                cc.mov(asmjit::x86::byte_ptr(p), v.r8());
                break;
            }
            case asBC_WRTV2: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_w2_p");
                asmjit::x86::Gp v = cc.new_gp32("t2_w2_v");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                LoadAny32(v, ReadBcSWordArg0(ip));
                cc.mov(asmjit::x86::word_ptr(p), v.r16());
                break;
            }
            case asBC_WRTV8: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_w8_p");
                asmjit::x86::Vec v = cc.new_xmm("t2_w8_v");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.movsd(v, FpSlot(ReadBcSWordArg0(ip), 8));
                cc.movsd(asmjit::x86::qword_ptr(p), v);
                break;
            }
            case asBC_SetV8: {
                const asQWORD q = ReadBcQWordArg(ip, 1);
                const std::int32_t base =
                    -static_cast<std::int32_t>(ReadBcSWordArg0(ip)) * static_cast<std::int32_t>(kWordBytes);
                cc.mov(asmjit::x86::dword_ptr(fpPtr, base), asmjit::imm(static_cast<asDWORD>(q & 0xFFFFFFFFu)));
                cc.mov(asmjit::x86::dword_ptr(fpPtr, base + 4), asmjit::imm(static_cast<asDWORD>(q >> 32)));
                break;
            }
            case asBC_PshC8: {
                const asQWORD q = ReadBcQWordArg(ip, 1);
                cc.sub(spPtr, asmjit::imm(8));
                cc.mov(SpSlot(0, 4), asmjit::imm(static_cast<asDWORD>(q & 0xFFFFFFFFu)));
                cc.mov(SpSlot(4, 4), asmjit::imm(static_cast<asDWORD>(q >> 32)));
                break;
            }
            case asBC_PshV8: {
                asmjit::x86::Vec v = cc.new_xmm("t2_pv8");
                cc.movsd(v, FpSlot(ReadBcSWordArg0(ip), 8));
                cc.sub(spPtr, asmjit::imm(8));
                cc.movsd(SpSlot(0, 8), v);
                break;
            }
            case asBC_CpyVtoV8: {
                asmjit::x86::Vec v = cc.new_xmm("t2_vv8");
                cc.movsd(v, FpSlot(ReadBcSWordArg1(ip), 8));
                cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), v);
                break;
            }
            case asBC_CpyVtoR8: {
                asmjit::x86::Vec v = cc.new_xmm("t2_vr8");
                cc.movsd(v, FpSlot(ReadBcSWordArg0(ip), 8));
                cc.movsd(RegPtr(kRegValueRegister, 8), v);
                break;
            }
            case asBC_CpyRtoV8: {
                asmjit::x86::Vec v = cc.new_xmm("t2_rv8");
                cc.movsd(v, RegPtr(kRegValueRegister, 8));
                cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), v);
                break;
            }
            case asBC_INCi8: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_inc8");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.inc(asmjit::x86::byte_ptr(p));
                break;
            }
            case asBC_DECi8: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_dec8");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.dec(asmjit::x86::byte_ptr(p));
                break;
            }
            case asBC_INCi16: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_inc16");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.inc(asmjit::x86::word_ptr(p));
                break;
            }
            case asBC_DECi16: {
                asmjit::x86::Gp p = cc.new_gp_ptr("t2_dec16");
                cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
                cc.dec(asmjit::x86::word_ptr(p));
                break;
            }
            case asBC_ADDd:
            case asBC_SUBd:
            case asBC_MULd:
            case asBC_DIVd: {
                asmjit::x86::Vec a = cc.new_xmm("t2_da");
                asmjit::x86::Vec b = cc.new_xmm("t2_db");
                cc.movsd(a, FpSlot(ReadBcSWordArg1(ip), 8));
                cc.movsd(b, FpSlot(ReadBcSWordArg2(ip), 8));
                if (useAvx) {
                    if (inst.opcode == asBC_ADDd)
                        cc.vaddsd(a, a, b);
                    else if (inst.opcode == asBC_SUBd)
                        cc.vsubsd(a, a, b);
                    else if (inst.opcode == asBC_MULd)
                        cc.vmulsd(a, a, b);
                    else
                        cc.vdivsd(a, a, b);
                } else {
                    if (inst.opcode == asBC_ADDd)
                        cc.addsd(a, b);
                    else if (inst.opcode == asBC_SUBd)
                        cc.subsd(a, b);
                    else if (inst.opcode == asBC_MULd)
                        cc.mulsd(a, b);
                    else
                        cc.divsd(a, b);
                }
                cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), a);
                break;
            }
            case asBC_NEGd: {
                asmjit::x86::Gp hi = cc.new_gp32("t2_negd_h");
                const std::int32_t hiOff =
                    -static_cast<std::int32_t>(ReadBcSWordArg0(ip)) * static_cast<std::int32_t>(kWordBytes) + 4;
                cc.mov(hi, asmjit::x86::dword_ptr(fpPtr, hiOff));
                cc.xor_(hi, asmjit::imm(0x80000000u));
                cc.mov(asmjit::x86::dword_ptr(fpPtr, hiOff), hi);
                break;
            }
            case asBC_MODf: {
                asmjit::x86::Vec a = cc.new_xmm("t2_mf_a");
                asmjit::x86::Vec b = cc.new_xmm("t2_mf_b");
                asmjit::x86::Gp dstPtr = cc.new_gp_ptr("t2_mf_d");
                LoadFloatVal(a, ReadBcSWordArg1(ip));
                LoadFloatVal(b, ReadBcSWordArg2(ip));
                SyncAllRegsToFrame();
                cc.lea(dstPtr, FpSlot(ReadBcSWordArg0(ip), 4));
                asmjit::InvokeNode* call = nullptr;
                cc.invoke(asmjit::Out(call), asmjit::imm(&JitModF),
                          asmjit::FuncSignature::build<asDWORD, float, float, float*>());
                call->set_arg(0, a);
                call->set_arg(1, b);
                call->set_arg(2, dstPtr);
                ReloadAllRegsFromFrame();
                break;
            }
            case asBC_MODd: {
                asmjit::x86::Vec a = cc.new_xmm("t2_md_a");
                asmjit::x86::Vec b = cc.new_xmm("t2_md_b");
                asmjit::x86::Gp dstPtr = cc.new_gp_ptr("t2_md_d");
                cc.movsd(a, FpSlot(ReadBcSWordArg1(ip), 8));
                cc.movsd(b, FpSlot(ReadBcSWordArg2(ip), 8));
                cc.lea(dstPtr, FpSlot(ReadBcSWordArg0(ip), 8));
                asmjit::InvokeNode* call = nullptr;
                cc.invoke(asmjit::Out(call), asmjit::imm(&JitModD),
                          asmjit::FuncSignature::build<asDWORD, double, double, double*>());
                call->set_arg(0, a);
                call->set_arg(1, b);
                call->set_arg(2, dstPtr);
                break;
            }
            case asBC_CMPd: {
                asmjit::x86::Vec a = cc.new_xmm("t2_cd_a");
                asmjit::x86::Vec b = cc.new_xmm("t2_cd_b");
                asmjit::x86::Gp res = cc.new_gp32("t2_cd_r");
                asmjit::x86::Gp tmp = cc.new_gp32("t2_cd_t");
                asmjit::Label done = cc.new_label();
                cc.movsd(a, FpSlot(ReadBcSWordArg0(ip), 8));
                cc.movsd(b, FpSlot(ReadBcSWordArg1(ip), 8));
                cc.mov(res, asmjit::imm(1));
                cc.ucomisd(a, b);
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
            case asBC_iTOd: {
                asmjit::x86::Gp iv = cc.new_gp32("t2_itod_i");
                asmjit::x86::Vec dv = cc.new_xmm("t2_itod_d");
                LoadAny32(iv, ReadBcSWordArg1(ip));
                cc.xorps(dv, dv);
                cc.cvtsi2sd(dv, iv);
                cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), dv);
                break;
            }
            case asBC_dTOi: {
                asmjit::x86::Vec dv = cc.new_xmm("t2_dtoi_d");
                asmjit::x86::Gp iv = cc.new_gp32("t2_dtoi_i");
                cc.movsd(dv, FpSlot(ReadBcSWordArg1(ip), 8));
                cc.cvttsd2si(iv, dv);
                StoreAny32(ReadBcSWordArg0(ip), iv);
                break;
            }
            case asBC_fTOd: {
                asmjit::x86::Vec fv = cc.new_xmm("t2_ftod_f");
                asmjit::x86::Vec dv = cc.new_xmm("t2_ftod_d");
                LoadFloatVal(fv, ReadBcSWordArg1(ip));
                cc.cvtss2sd(dv, fv);
                cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), dv);
                break;
            }
            case asBC_dTOf: {
                asmjit::x86::Vec dv = cc.new_xmm("t2_dtof_d");
                asmjit::x86::Vec fv = cc.new_xmm("t2_dtof_f");
                cc.movsd(dv, FpSlot(ReadBcSWordArg1(ip), 8));
                cc.cvtsd2ss(fv, dv);
                StoreFloatVal(ReadBcSWordArg0(ip), fv);
                break;
            }
            case asBC_uTOf: {
                const short s = ReadBcSWordArg0(ip);
                bbConstInt32.erase(s);
                InvalidateEvGuardForSlot(s, 1);
#if defined(__x86_64__) || defined(_M_X64)
                asmjit::x86::Gp u = cc.new_gp64("t2_utof_u");
                asmjit::x86::Vec fv = cc.new_xmm("t2_utof_f");
                LoadAny32(u.r32(), s);
                cc.xorps(fv, fv);
                cc.cvtsi2ss(fv, u);
                StoreAny32FromXmm(s, fv);
#else
                asmjit::x86::Gp u = cc.new_gp32("t2_utof_u");
                asmjit::x86::Vec dv = cc.new_xmm("t2_utof_d");
                asmjit::x86::Vec fv = cc.new_xmm("t2_utof_f");
                asmjit::Label ok = cc.new_label();
                LoadAny32(u, s);
                cc.xorps(dv, dv);
                cc.cvtsi2sd(dv, u);
                cc.test(u, u);
                cc.jns(ok);
                {
                    asmjit::x86::Gp hi = cc.new_gp32("t2_utof_hi");
                    asmjit::x86::Vec bias = cc.new_xmm("t2_utof_bias");
                    cc.mov(hi, asmjit::imm(0x41F00000u));
                    cc.movd(bias, hi);
                    cc.psllq(bias, asmjit::imm(32));
                    cc.addsd(dv, bias);
                }
                cc.bind(ok);
                cc.xorps(fv, fv);
                cc.cvtsd2ss(fv, dv);
                StoreAny32FromXmm(s, fv);
#endif
                break;
            }
            case asBC_fTOu: {
                const short s = ReadBcSWordArg0(ip);
                bbConstInt32.erase(s);
                InvalidateEvGuardForSlot(s, 1);
#if defined(__x86_64__) || defined(_M_X64)
                asmjit::x86::Vec fv = cc.new_xmm("t2_ftou_f");
                asmjit::x86::Gp r = cc.new_gp64("t2_ftou_r");
                LoadFloatVal(fv, s);
                cc.cvttss2si(r, fv);
                StoreAny32(s, r.r32());
#else
                asmjit::x86::Vec fv = cc.new_xmm("t2_ftou_f");
                asmjit::x86::Vec thr = cc.new_xmm("t2_ftou_t");
                asmjit::x86::Gp tb = cc.new_gp32("t2_ftou_tb");
                asmjit::x86::Gp r = cc.new_gp32("t2_ftou_r");
                asmjit::Label low = cc.new_label();
                asmjit::Label done = cc.new_label();
                LoadFloatVal(fv, s);
                cc.mov(tb, asmjit::imm(0x4F000000u));
                cc.movd(thr, tb);
                cc.ucomiss(fv, thr);
                cc.jb(low);
                cc.subss(fv, thr);
                cc.cvttss2si(r, fv);
                cc.xor_(r, asmjit::imm(0x80000000u));
                cc.jmp(done);
                cc.bind(low);
                cc.cvttss2si(r, fv);
                cc.bind(done);
                StoreAny32(s, r);
#endif
                break;
            }
            case asBC_uTOd: {
                const short dst = ReadBcSWordArg0(ip);
                const short src = ReadBcSWordArg1(ip);
                bbConstInt32.erase(dst);
                bbConstInt32.erase(static_cast<short>(dst - 1));
                InvalidateEvGuardForSlot(dst, 2);
#if defined(__x86_64__) || defined(_M_X64)
                asmjit::x86::Gp u = cc.new_gp64("t2_utod_u");
                asmjit::x86::Vec dv = cc.new_xmm("t2_utod_d");
                LoadAny32(u.r32(), src);
                cc.xorps(dv, dv);
                cc.cvtsi2sd(dv, u);
                cc.movsd(FpSlot(dst, 8), dv);
#else
                asmjit::x86::Gp u = cc.new_gp32("t2_utod_u");
                asmjit::x86::Vec dv = cc.new_xmm("t2_utod_d");
                asmjit::Label ok = cc.new_label();
                LoadAny32(u, src);
                cc.xorps(dv, dv);
                cc.cvtsi2sd(dv, u);
                cc.test(u, u);
                cc.jns(ok);
                {
                    asmjit::x86::Gp hi = cc.new_gp32("t2_utod_hi");
                    asmjit::x86::Vec bias = cc.new_xmm("t2_utod_bias");
                    cc.mov(hi, asmjit::imm(0x41F00000u));
                    cc.movd(bias, hi);
                    cc.psllq(bias, asmjit::imm(32));
                    cc.addsd(dv, bias);
                }
                cc.bind(ok);
                cc.movsd(FpSlot(dst, 8), dv);
#endif
                break;
            }
            case asBC_dTOu: {
                const short dst = ReadBcSWordArg0(ip);
                const short src = ReadBcSWordArg1(ip);
                bbConstInt32.erase(dst);
                InvalidateEvGuardForSlot(dst, 1);
#if defined(__x86_64__) || defined(_M_X64)
                asmjit::x86::Vec dv = cc.new_xmm("t2_dtou_d");
                asmjit::x86::Gp r = cc.new_gp64("t2_dtou_r");
                cc.movsd(dv, FpSlot(src, 8));
                cc.cvttsd2si(r, dv);
                StoreAny32(dst, r.r32());
#else
                asmjit::x86::Vec dv = cc.new_xmm("t2_dtou_d");
                asmjit::x86::Vec thr = cc.new_xmm("t2_dtou_t");
                asmjit::x86::Gp hi = cc.new_gp32("t2_dtou_hi");
                asmjit::x86::Gp r = cc.new_gp32("t2_dtou_r");
                asmjit::Label low = cc.new_label();
                asmjit::Label done = cc.new_label();
                cc.movsd(dv, FpSlot(src, 8));
                cc.mov(hi, asmjit::imm(0x41E00000u));
                cc.movd(thr, hi);
                cc.psllq(thr, asmjit::imm(32));
                cc.ucomisd(dv, thr);
                cc.jb(low);
                cc.subsd(dv, thr);
                cc.cvttsd2si(r, dv);
                cc.xor_(r, asmjit::imm(0x80000000u));
                cc.jmp(done);
                cc.bind(low);
                cc.cvttsd2si(r, dv);
                cc.bind(done);
                StoreAny32(dst, r);
#endif
                break;
            }
#if defined(__x86_64__) || defined(_M_X64)
            case asBC_i64TOi: {
                const short dst = ReadBcSWordArg0(ip);
                const short src = ReadBcSWordArg1(ip);
                asmjit::x86::Gp v = cc.new_gp32("t2_i64toi");
                cc.mov(v, FpSlot(src, 4));
                StoreAny32(dst, v);
                break;
            }
            case asBC_uTOi64: {
                const short dst = ReadBcSWordArg0(ip);
                const short src = ReadBcSWordArg1(ip);
                bbConstInt32.erase(dst);
                bbConstInt32.erase(static_cast<short>(dst - 1));
                InvalidateEvGuardForSlot(dst, 2);
                asmjit::x86::Gp v = cc.new_gp64("t2_utoi64");
                LoadAny32(v.r32(), src);
                cc.mov(FpSlot(dst, 8), v);
                break;
            }
            case asBC_iTOi64: {
                const short dst = ReadBcSWordArg0(ip);
                const short src = ReadBcSWordArg1(ip);
                bbConstInt32.erase(dst);
                bbConstInt32.erase(static_cast<short>(dst - 1));
                InvalidateEvGuardForSlot(dst, 2);
                asmjit::x86::Gp tmp = cc.new_gp32("t2_itoi64_s");
                asmjit::x86::Gp v = cc.new_gp64("t2_itoi64_d");
                LoadAny32(tmp, src);
                cc.movsxd(v, tmp);
                cc.mov(FpSlot(dst, 8), v);
                break;
            }
            case asBC_NEGi64: {
                const short s = ReadBcSWordArg0(ip);
                bbConstInt32.erase(s);
                bbConstInt32.erase(static_cast<short>(s - 1));
                InvalidateEvGuardForSlot(s, 2);
                asmjit::x86::Gp v = cc.new_gp64("t2_negi64");
                cc.mov(v, FpSlot(s, 8));
                cc.neg(v);
                cc.mov(FpSlot(s, 8), v);
                break;
            }
            case asBC_BNOT64: {
                const short s = ReadBcSWordArg0(ip);
                bbConstInt32.erase(s);
                bbConstInt32.erase(static_cast<short>(s - 1));
                InvalidateEvGuardForSlot(s, 2);
                asmjit::x86::Gp v = cc.new_gp64("t2_bnot64");
                cc.mov(v, FpSlot(s, 8));
                cc.not_(v);
                cc.mov(FpSlot(s, 8), v);
                break;
            }
            case asBC_ADDi64:
            case asBC_SUBi64:
            case asBC_MULi64:
            case asBC_BAND64:
            case asBC_BOR64:
            case asBC_BXOR64: {
                const short dst = ReadBcSWordArg0(ip);
                const short lhs = ReadBcSWordArg1(ip);
                const short rhs = ReadBcSWordArg2(ip);
                bbConstInt32.erase(dst);
                bbConstInt32.erase(static_cast<short>(dst - 1));
                InvalidateEvGuardForSlot(dst, 2);
                asmjit::x86::Gp a = cc.new_gp64("t2_alu64_a");
                cc.mov(a, FpSlot(lhs, 8));
                if (inst.opcode == asBC_ADDi64)
                    cc.add(a, FpSlot(rhs, 8));
                else if (inst.opcode == asBC_SUBi64)
                    cc.sub(a, FpSlot(rhs, 8));
                else if (inst.opcode == asBC_MULi64)
                    cc.imul(a, FpSlot(rhs, 8));
                else if (inst.opcode == asBC_BAND64)
                    cc.and_(a, FpSlot(rhs, 8));
                else if (inst.opcode == asBC_BOR64)
                    cc.or_(a, FpSlot(rhs, 8));
                else
                    cc.xor_(a, FpSlot(rhs, 8));
                cc.mov(FpSlot(dst, 8), a);
                break;
            }
            case asBC_BSLL64:
            case asBC_BSRL64:
            case asBC_BSRA64: {
                const short dst = ReadBcSWordArg0(ip);
                const short lhs = ReadBcSWordArg1(ip);
                const short cnt = ReadBcSWordArg2(ip);
                bbConstInt32.erase(dst);
                bbConstInt32.erase(static_cast<short>(dst - 1));
                InvalidateEvGuardForSlot(dst, 2);
                asmjit::x86::Gp a = cc.new_gp64("t2_sh64_a");
                asmjit::x86::Gp c = cc.new_gp32("t2_sh64_c");
                cc.mov(a, FpSlot(lhs, 8));
                LoadAny32(c, cnt);
                if (inst.opcode == asBC_BSLL64)
                    cc.shl(a, c);
                else if (inst.opcode == asBC_BSRL64)
                    cc.shr(a, c);
                else
                    cc.sar(a, c);
                cc.mov(FpSlot(dst, 8), a);
                break;
            }
            case asBC_DIVi64:
            case asBC_MODi64: {
                const short dst = ReadBcSWordArg0(ip);
                const short lhsSlot = ReadBcSWordArg1(ip);
                const short rhsSlot = ReadBcSWordArg2(ip);
                bbConstInt32.erase(dst);
                bbConstInt32.erase(static_cast<short>(dst - 1));
                InvalidateEvGuardForSlot(dst, 2);
                asmjit::x86::Gp rhs = cc.new_gp64("t2_d64_r");
                asmjit::x86::Gp lhs = cc.new_gp64("t2_d64_l");
                asmjit::x86::Gp rem = cc.new_gp64("t2_d64_m");
                asmjit::x86::Gp minV = cc.new_gp64("t2_d64_min");
                asmjit::Label okZero = cc.new_label();
                asmjit::Label doDiv = cc.new_label();
                asmjit::Label dzStub = AddColdStub([this, ip]() {
                    FlushVmStateForThrow();
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivZero),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                    cc.jmp(exitLabel);
                });
                asmjit::Label ovStub = AddColdStub([this, ip]() {
                    FlushVmStateForThrow();
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivOverflow),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                    cc.jmp(exitLabel);
                });
                cc.mov(rhs, FpSlot(rhsSlot, 8));
                cc.test(rhs, rhs);
                cc.jnz(okZero);
                cc.jmp(dzStub);
                cc.bind(okZero);
                cc.mov(lhs, FpSlot(lhsSlot, 8));
                cc.cmp(rhs, asmjit::imm(-1));
                cc.jne(doDiv);
                cc.mov(minV, asmjit::imm(INT64_MIN));
                cc.cmp(lhs, minV);
                cc.jne(doDiv);
                cc.jmp(ovStub);
                cc.bind(doDiv);
                cc.cqo(rem, lhs);
                cc.idiv(rem, lhs, rhs);
                cc.mov(FpSlot(dst, 8), inst.opcode == asBC_DIVi64 ? lhs : rem);
                break;
            }
            case asBC_DIVu64:
            case asBC_MODu64: {
                const short dst = ReadBcSWordArg0(ip);
                const short lhsSlot = ReadBcSWordArg1(ip);
                const short rhsSlot = ReadBcSWordArg2(ip);
                bbConstInt32.erase(dst);
                bbConstInt32.erase(static_cast<short>(dst - 1));
                InvalidateEvGuardForSlot(dst, 2);
                asmjit::x86::Gp rhs = cc.new_gp64("t2_du64_r");
                asmjit::x86::Gp lhs = cc.new_gp64("t2_du64_l");
                asmjit::x86::Gp rem = cc.new_gp64("t2_du64_m");
                asmjit::Label okZero = cc.new_label();
                asmjit::Label dzStub = AddColdStub([this, ip]() {
                    FlushVmStateForThrow();
                    asmjit::InvokeNode* call = nullptr;
                    cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivZero),
                              asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    call->set_arg(0, regsPtr);
                    call->set_arg(1, asmjit::imm(ip));
                    cc.jmp(exitLabel);
                });
                cc.mov(rhs, FpSlot(rhsSlot, 8));
                cc.test(rhs, rhs);
                cc.jnz(okZero);
                cc.jmp(dzStub);
                cc.bind(okZero);
                cc.mov(lhs, FpSlot(lhsSlot, 8));
                cc.xor_(rem, rem);
                cc.div(rem, lhs, rhs);
                cc.mov(FpSlot(dst, 8), inst.opcode == asBC_DIVu64 ? lhs : rem);
                break;
            }
            case asBC_CMPi64:
            case asBC_CMPu64: {
                asmjit::x86::Gp a = cc.new_gp64("t2_cmp64_a");
                asmjit::x86::Gp res = cc.new_gp32("t2_cmp64_r");
                asmjit::x86::Gp tmp = cc.new_gp32("t2_cmp64_t");
                cc.xor_(res, res);
                cc.mov(a, FpSlot(ReadBcSWordArg0(ip), 8));
                cc.cmp(a, FpSlot(ReadBcSWordArg1(ip), 8));
                cc.mov(tmp, asmjit::imm(-1));
                if (inst.opcode == asBC_CMPi64) {
                    cc.cmovl(res, tmp);
                    cc.mov(tmp, asmjit::imm(1));
                    cc.cmovg(res, tmp);
                } else {
                    cc.cmovb(res, tmp);
                    cc.mov(tmp, asmjit::imm(1));
                    cc.cmova(res, tmp);
                }
                cc.mov(RegPtr(kRegValueRegister, 4), res);
                ClearVReg();
                break;
            }
#endif
            case asBC_ALLOC:
            case asBC_AllocMem:
            case asBC_SetListSize:
            case asBC_PshListElmnt:
            case asBC_SetListType:
            case asBC_Cast:
            case asBC_CallPtr:
            case asBC_INCf:
            case asBC_DECf:
            case asBC_INCd:
            case asBC_DECd:
#if !defined(__x86_64__) && !defined(_M_X64)
            case asBC_i64TOi:
            case asBC_uTOi64:
            case asBC_iTOi64:
            case asBC_NEGi64:
            case asBC_BNOT64:
            case asBC_ADDi64:
            case asBC_SUBi64:
            case asBC_MULi64:
            case asBC_DIVi64:
            case asBC_MODi64:
            case asBC_DIVu64:
            case asBC_MODu64:
            case asBC_BAND64:
            case asBC_BOR64:
            case asBC_BXOR64:
            case asBC_BSLL64:
            case asBC_BSRL64:
            case asBC_BSRA64:
            case asBC_CMPi64:
            case asBC_CMPu64:
#endif
            case asBC_fTOi64:
            case asBC_dTOi64:
            case asBC_fTOu64:
            case asBC_dTOu64:
            case asBC_i64TOf:
            case asBC_u64TOf:
            case asBC_i64TOd:
            case asBC_u64TOd:
            case asBC_INCi64:
            case asBC_DECi64:
            case asBC_POWi:
            case asBC_POWu:
            case asBC_POWf:
            case asBC_POWd:
            case asBC_POWdi:
            case asBC_POWi64:
            case asBC_POWu64: {
                // Rare/complex opcodes bail to VM for this single instruction while keeping the function in Tier 2.
                EmitObsEvent(JitExecEventKind::FallbackBail, static_cast<std::uint32_t>(i),
                             static_cast<std::uint16_t>(inst.opcode), JitFallbackReason::RareOpcodeVmBail);
                FlushVmState();
                asmjit::x86::Gp ipReg = cc.new_gp_ptr("t2_bail_ip");
                cc.mov(ipReg, asmjit::imm(ip));
                cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), ipReg);
                cc.jmp(exitLabel);
                lastWasExit = true;
                break;
            }
            default:
                // Fall back to Tier 1 for unsupported opcodes.
                return false;
            }
            if (lastWasExit) {
                unreachable = true;
            }
        }

        EmitColdStubs();
        cc.bind(exitLabel);
        EmitObsEvent(JitExecEventKind::Tier2Exit, 0u, 0u, JitFallbackReason::None, JitExecRoute::LegacyTier2,
                     caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar);
        cc.end_func();
        return true;
    }
};

} // namespace tier2_detail

bool EmitTier2Function(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                       const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                       JitCompilerStats& stats, const Tier2CompileHooks* hooks) {
    if (func == nullptr || bc == nullptr) {
        return false;
    }
    tier2_detail::Tier2Context ctx{
        cc, static_cast<asCScriptEngine*>(func->GetEngine()), func, bc, analysis, config, caps, stats, hooks};
    ctx.useAvx = config.allowAvx2 && caps.hasAvx2;
    ctx.useSse41 = caps.hasSse41;
    ctx.useFma = ctx.useAvx && caps.hasFma;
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

namespace thin_detail {

enum class ThinValKind : std::uint8_t { I32 = 0, F32, ThisPtr, GlobalPtr };

struct ThinItem {
    ThinValKind kind = ThinValKind::I32;
    asmjit::x86::Gp gp;
    asmjit::x86::Vec xm;
    std::int32_t thisOff = 0;
    asPWORD globalAddr = 0;
    bool isConst = false;
    std::uint32_t constBits = 0;
};

bool IsThinScalarSysCall(asCScriptFunction* cf, const JitConfig& config, asmjit::CallConvId& outCc, bool& outHasRet,
                         bool& outRetFloat, std::vector<bool>& outArgFloat) {
    if (cf == nullptr || cf->funcType != asFUNC_SYSTEM || cf->sysFuncIntf == nullptr) {
        return false;
    }
    const auto effIt = config.nativeEffectFlags.find(cf->id);
    if (effIt == config.nativeEffectFlags.end() ||
        (effIt->second & NativeEffectFlags::kThinCallSafe) != NativeEffectFlags::kThinCallSafe) {
        return false;
    }
    const asSSystemFunctionInterface& sys = *cf->sysFuncIntf;
    if (sys.func == nullptr || sys.takesObjByVal || sys.hostReturnInMemory || cf->DoesReturnOnStack() ||
        sys.returnAutoHandle || sys.cleanArgs.GetLength() != 0 || sys.baseOffset != 0 || sys.compositeOffset != 0 ||
        sys.auxiliary != nullptr) {
        return false;
    }
    if (sys.callConv == ICC_CDECL) {
        outCc = asmjit::CallConvId::kCDecl;
#if defined(_WIN32) && AS_PTR_SIZE == 1
    } else if (sys.callConv == ICC_STDCALL) {
        outCc = asmjit::CallConvId::kStdCall;
#endif
    } else {
        return false;
    }
    const asCDataType& rt = cf->returnType;
    if (rt.IsReference() || rt.IsObject() || rt.IsObjectHandle() || rt.IsFuncdef() || rt.IsDoubleType()) {
        return false;
    }
    if (rt.GetTokenType() == ttVoid) {
        outHasRet = false;
        outRetFloat = false;
    } else if (rt.IsFloatType()) {
        outHasRet = true;
        outRetFloat = true;
    } else if (rt.IsBooleanType()) {
        outHasRet = true;
        outRetFloat = false;
    } else if ((rt.IsIntegerType() || rt.IsUnsignedType() || rt.IsEnumType()) && rt.GetSizeInMemoryBytes() == 4) {
        outHasRet = true;
        outRetFloat = false;
    } else {
        return false;
    }
    const asUINT pc = cf->parameterTypes.GetLength();
    if (pc > 6) {
        return false;
    }
    outArgFloat.clear();
    outArgFloat.reserve(pc);
    for (asUINT i = 0; i < pc; ++i) {
        const asCDataType& pt = cf->parameterTypes[i];
        if (pt.IsReference() || pt.IsObject() || pt.IsObjectHandle() || pt.IsFuncdef() || pt.IsDoubleType()) {
            return false;
        }
        if (pt.IsFloatType()) {
            outArgFloat.push_back(true);
        } else if (pt.IsBooleanType() ||
                   ((pt.IsIntegerType() || pt.IsUnsignedType() || pt.IsEnumType()) && pt.GetSizeInMemoryBytes() == 4)) {
            outArgFloat.push_back(false);
        } else {
            return false;
        }
    }
    return true;
}

} // namespace thin_detail

bool EmitThinVoidFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc, asUINT bcLen,
                          const JitConfig& config, JitCompilerStats& stats) {
    (void)stats;
    if (!config.enableThinEntry || func == nullptr || bc == nullptr || bcLen == 0) {
        return false;
    }
    auto* impl = static_cast<asCScriptFunction*>(func);
    if (impl->funcType != asFUNC_SCRIPT || impl->scriptData == nullptr) {
        return false;
    }
    if (impl->parameterTypes.GetLength() != 0 || impl->returnType.GetTokenType() != ttVoid ||
        impl->DoesReturnOnStack() || impl->scriptData->tryCatchInfo.GetLength() != 0) {
        return false;
    }
    for (asUINT i = 0; i < impl->scriptData->objVariableInfo.GetLength(); ++i) {
        const asEObjVarInfoOption opt = impl->scriptData->objVariableInfo[i].option;
        if (opt == asOBJ_INIT || opt == asOBJ_UNINIT) {
            return false;
        }
    }
    for (asUINT i = 0; i < impl->scriptData->variables.GetLength(); ++i) {
        const asSScriptVariable* v = impl->scriptData->variables[i];
        if (v == nullptr) {
            continue;
        }
        if (v->type.IsObject() || v->type.IsObjectHandle() || v->type.IsFuncdef()) {
            return false;
        }
    }
    if (impl->scriptData->variableSpace > 32) {
        return false;
    }
    const bool hasObj = (impl->objectType != nullptr);
    const std::int32_t objSize = hasObj ? static_cast<std::int32_t>(impl->objectType->GetSize()) : 0;
    auto* engine = static_cast<asCScriptEngine*>(impl->GetEngine());

    // Reject loops and JMPP while collecting jump targets.
    std::vector<asUINT> instOffs;
    std::vector<asEBCInstr> instOps;
    std::unordered_map<asUINT, std::size_t> offToIdx;
    asUINT pos = 0;
    while (pos < bcLen) {
        const asEBCInstr op = static_cast<asEBCInstr>(*reinterpret_cast<const asBYTE*>(bc + pos));
        const int sz = asBCTypeSize[asBCInfo[op].type];
        if (sz <= 0 || pos + static_cast<asUINT>(sz) > bcLen || op == asBC_JMPP) {
            return false;
        }
        offToIdx[pos] = instOffs.size();
        instOffs.push_back(pos);
        instOps.push_back(op);
        pos += static_cast<asUINT>(sz);
    }
    if (instOffs.empty()) {
        return false;
    }
    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        const asEBCInstr op = instOps[i];
        if (op == asBC_JMP || op == asBC_JZ || op == asBC_JNZ || op == asBC_JS || op == asBC_JNS || op == asBC_JP ||
            op == asBC_JNP) {
            const int sz = asBCTypeSize[asBCInfo[op].type];
            const int rel = ReadBcIntArg(bc + instOffs[i], 1);
            if (rel <= 0) {
                return false;
            }
            const asUINT dstOff = instOffs[i] + static_cast<asUINT>(sz) + static_cast<asUINT>(rel);
            if (offToIdx.find(dstOff) == offToIdx.end()) {
                return false;
            }
            // Reject control flow joins in thin emitter for guaranteed single-path SSA safety.
            return false;
        }
    }

    asmjit::FuncNode* fnNode = cc.add_func(asmjit::FuncSignature::build<void, void*>());
    if (fnNode == nullptr) {
        return false;
    }
    asmjit::x86::Gp objReg = cc.new_gp_ptr("thin_obj");
    fnNode->set_arg(0, objReg);

    std::vector<thin_detail::ThinItem> stack;
    std::unordered_map<short, std::uint32_t> localConst;
    std::unordered_map<short, thin_detail::ThinItem> locals;
    bool vRegValid = false;
    thin_detail::ThinItem vReg;
    (void)localConst;

    auto readLocal32 = [&](short slot, bool wantFloat, asmjit::x86::Gp& outGp, asmjit::x86::Vec& outXm) -> bool {
        auto it = locals.find(slot);
        if (it == locals.end()) {
            return false;
        }
        if (wantFloat) {
            if (it->second.kind == thin_detail::ThinValKind::F32) {
                outXm = it->second.xm;
                return true;
            }
            outXm = cc.new_xmm_ss("thin_lf");
            if (it->second.isConst) {
                float fv = 0.0f;
                std::memcpy(&fv, &it->second.constBits, sizeof(fv));
                asmjit::x86::Mem m = cc.new_float_const(asmjit::ConstPoolScope::kLocal, fv);
                cc.movss(outXm, m);
            } else {
                cc.movd(outXm, it->second.gp);
            }
            return true;
        }
        if (it->second.kind == thin_detail::ThinValKind::I32) {
            outGp = it->second.gp;
            return true;
        }
        outGp = cc.new_gp32("thin_li");
        cc.movd(outGp, it->second.xm);
        return true;
    };

    auto storeLocalF = [&](short slot, const asmjit::x86::Vec& xm) {
        thin_detail::ThinItem it;
        it.kind = thin_detail::ThinValKind::F32;
        it.xm = xm;
        locals[slot] = it;
    };
    auto storeLocalI = [&](short slot, const asmjit::x86::Gp& gp, bool isC = false, std::uint32_t cb = 0) {
        thin_detail::ThinItem it;
        it.kind = thin_detail::ThinValKind::I32;
        it.gp = gp;
        it.isConst = isC;
        it.constBits = cb;
        locals[slot] = it;
    };

    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        const asDWORD* ip = bc + instOffs[i];
        const asEBCInstr op = instOps[i];
        switch (op) {
        case asBC_JitEntry:
        case asBC_SUSPEND:
        case asBC_ClrHi:
            break;
        case asBC_RET:
            cc.ret();
            cc.end_func();
            return true;
        case asBC_LoadThisR: {
            if (!hasObj) {
                return false;
            }
            const short off = ReadBcSWordArg0(ip);
            if (off < 0 || off + 4 > objSize) {
                return false;
            }
            vReg = thin_detail::ThinItem{};
            vReg.kind = thin_detail::ThinValKind::ThisPtr;
            vReg.thisOff = off;
            vRegValid = true;
            break;
        }
        case asBC_RDR4: {
            if (!vRegValid || vReg.kind != thin_detail::ThinValKind::ThisPtr) {
                return false;
            }
            const short dst = ReadBcSWordArg0(ip);
            asmjit::x86::Vec xm = cc.new_xmm_ss("thin_rf");
            cc.movss(xm, asmjit::x86::dword_ptr(objReg, vReg.thisOff));
            storeLocalF(dst, xm);
            break;
        }
        case asBC_WRTV4: {
            if (!vRegValid || vReg.kind != thin_detail::ThinValKind::ThisPtr) {
                return false;
            }
            const short src = ReadBcSWordArg0(ip);
            auto it = locals.find(src);
            if (it == locals.end()) {
                return false;
            }
            if (it->second.kind == thin_detail::ThinValKind::F32) {
                cc.movss(asmjit::x86::dword_ptr(objReg, vReg.thisOff), it->second.xm);
            } else if (it->second.kind == thin_detail::ThinValKind::I32) {
                cc.mov(asmjit::x86::dword_ptr(objReg, vReg.thisOff), it->second.gp);
            } else {
                return false;
            }
            break;
        }
        case asBC_PshC4: {
            const std::uint32_t bits = ReadBcDWordArg(ip, 1);
            thin_detail::ThinItem it;
            it.kind = thin_detail::ThinValKind::I32;
            it.isConst = true;
            it.constBits = bits;
            stack.push_back(it);
            break;
        }
        case asBC_PshV4: {
            const short slot = ReadBcSWordArg0(ip);
            auto it = locals.find(slot);
            if (it == locals.end()) {
                return false;
            }
            stack.push_back(it->second);
            break;
        }
        case asBC_CpyVtoR4: {
            const short slot = ReadBcSWordArg0(ip);
            auto it = locals.find(slot);
            if (it == locals.end()) {
                return false;
            }
            vReg = it->second;
            vRegValid = true;
            break;
        }
        case asBC_CpyRtoV4: {
            if (!vRegValid ||
                (vReg.kind != thin_detail::ThinValKind::I32 && vReg.kind != thin_detail::ThinValKind::F32)) {
                return false;
            }
            locals[ReadBcSWordArg0(ip)] = vReg;
            break;
        }
        case asBC_SetV4: {
            const short dst = ReadBcSWordArg0(ip);
            const std::uint32_t bits = ReadBcDWordArg(ip, 1);
            asmjit::x86::Gp g = cc.new_gp32("thin_sv4");
            cc.mov(g, asmjit::imm(bits));
            storeLocalI(dst, g, true, bits);
            break;
        }
        case asBC_CpyVtoV4: {
            auto it = locals.find(ReadBcSWordArg1(ip));
            if (it == locals.end()) {
                return false;
            }
            locals[ReadBcSWordArg0(ip)] = it->second;
            break;
        }
        case asBC_ADDIf:
        case asBC_SUBIf:
        case asBC_MULIf: {
            const short dst = ReadBcSWordArg0(ip);
            const short src = ReadBcSWordArg1(ip);
            const float immF = ReadBcFloatArg(ip, 2);
            asmjit::x86::Gp dg;
            asmjit::x86::Vec sx;
            if (!readLocal32(src, true, dg, sx)) {
                return false;
            }
            asmjit::x86::Vec out = cc.new_xmm_ss("thin_fop");
            cc.movss(out, sx);
            asmjit::x86::Mem c = cc.new_float_const(asmjit::ConstPoolScope::kLocal, immF);
            if (op == asBC_ADDIf) {
                cc.addss(out, c);
            } else if (op == asBC_SUBIf) {
                cc.subss(out, c);
            } else {
                cc.mulss(out, c);
            }
            storeLocalF(dst, out);
            break;
        }
        case asBC_ADDf:
        case asBC_SUBf:
        case asBC_MULf: {
            const short dst = ReadBcSWordArg0(ip);
            const short s1 = ReadBcSWordArg1(ip);
            const short s2 = ReadBcSWordArg2(ip);
            asmjit::x86::Gp dg;
            asmjit::x86::Vec x1, x2;
            if (!readLocal32(s1, true, dg, x1) || !readLocal32(s2, true, dg, x2)) {
                return false;
            }
            asmjit::x86::Vec out = cc.new_xmm_ss("thin_fb");
            cc.movss(out, x1);
            if (op == asBC_ADDf) {
                cc.addss(out, x2);
            } else if (op == asBC_SUBf) {
                cc.subss(out, x2);
            } else {
                cc.mulss(out, x2);
            }
            storeLocalF(dst, out);
            break;
        }
        case asBC_ADDIi:
        case asBC_SUBIi:
        case asBC_MULIi: {
            const short dst = ReadBcSWordArg0(ip);
            const short src = ReadBcSWordArg1(ip);
            const int immI = ReadBcIntArg(ip, 2);
            asmjit::x86::Gp sg;
            asmjit::x86::Vec dx;
            if (!readLocal32(src, false, sg, dx)) {
                return false;
            }
            asmjit::x86::Gp out = cc.new_gp32("thin_iop");
            cc.mov(out, sg);
            if (op == asBC_ADDIi) {
                cc.add(out, asmjit::imm(immI));
            } else if (op == asBC_SUBIi) {
                cc.sub(out, asmjit::imm(immI));
            } else {
                cc.imul(out, asmjit::imm(immI));
            }
            storeLocalI(dst, out);
            break;
        }
        case asBC_BAND: {
            const short dst = ReadBcSWordArg0(ip);
            const short s1 = ReadBcSWordArg1(ip);
            const short s2 = ReadBcSWordArg2(ip);
            asmjit::x86::Gp g1, g2;
            asmjit::x86::Vec dx;
            if (!readLocal32(s1, false, g1, dx) || !readLocal32(s2, false, g2, dx)) {
                return false;
            }
            asmjit::x86::Gp out = cc.new_gp32("thin_and");
            cc.mov(out, g1);
            cc.and_(out, g2);
            storeLocalI(dst, out);
            break;
        }
        case asBC_IncVi:
        case asBC_DecVi: {
            const short slot = ReadBcSWordArg0(ip);
            asmjit::x86::Gp g;
            asmjit::x86::Vec dx;
            if (!readLocal32(slot, false, g, dx)) {
                return false;
            }
            asmjit::x86::Gp out = cc.new_gp32("thin_id");
            cc.mov(out, g);
            if (op == asBC_IncVi) {
                cc.add(out, asmjit::imm(1));
            } else {
                cc.sub(out, asmjit::imm(1));
            }
            storeLocalI(slot, out);
            break;
        }
        case asBC_iTOf: {
            const short slot = ReadBcSWordArg0(ip);
            asmjit::x86::Gp sg;
            asmjit::x86::Vec dx;
            if (!readLocal32(slot, false, sg, dx)) {
                return false;
            }
            asmjit::x86::Vec out = cc.new_xmm_ss("thin_i2f");
            cc.xorps(out, out);
            cc.cvtsi2ss(out, sg);
            storeLocalF(slot, out);
            break;
        }
        case asBC_CALLSYS: {
            if (!config.thinAllowCalls || engine == nullptr) {
                return false;
            }
            const int fid = ReadBcIntArg(ip, 1);
            if (fid < 0 || static_cast<asUINT>(fid) >= engine->scriptFunctions.GetLength()) {
                return false;
            }
            asCScriptFunction* cf = engine->scriptFunctions[fid];
            asmjit::CallConvId ccId = asmjit::CallConvId::kCDecl;
            bool hasRet = false;
            bool retFloat = false;
            std::vector<bool> argFloat;
            if (!thin_detail::IsThinScalarSysCall(cf, config, ccId, hasRet, retFloat, argFloat)) {
                return false;
            }
            if (stack.size() < argFloat.size()) {
                return false;
            }
            for (std::size_t a = 0; a < argFloat.size(); ++a) {
                const auto kind = stack[stack.size() - 1 - a].kind;
                if (kind != thin_detail::ThinValKind::I32 && kind != thin_detail::ThinValKind::F32) {
                    return false;
                }
            }
            asPWORD fnAddr = 0;
            std::memcpy(&fnAddr, &cf->sysFuncIntf->func, sizeof(fnAddr));
            if (fnAddr == 0) {
                return false;
            }
            asmjit::FuncSignature sig(ccId);
            if (!hasRet) {
                sig.set_ret(asmjit::TypeId::kVoid);
            } else {
                sig.set_ret(retFloat ? asmjit::TypeId::kFloat32 : asmjit::TypeId::kInt32);
            }
            for (bool isF : argFloat) {
                sig.add_arg(isF ? asmjit::TypeId::kFloat32 : asmjit::TypeId::kInt32);
            }
            std::vector<asmjit::Reg> argRegs;
            argRegs.reserve(argFloat.size());
            for (std::size_t a = 0; a < argFloat.size(); ++a) {
                const thin_detail::ThinItem item = stack.back();
                stack.pop_back();
                if (argFloat[a]) {
                    asmjit::x86::Vec av = cc.new_xmm_ss("thin_af");
                    if (item.isConst) {
                        float fv = 0.0f;
                        std::memcpy(&fv, &item.constBits, sizeof(fv));
                        cc.movss(av, cc.new_float_const(asmjit::ConstPoolScope::kLocal, fv));
                    } else if (item.kind == thin_detail::ThinValKind::F32) {
                        av = item.xm;
                    } else {
                        cc.movd(av, item.gp);
                    }
                    argRegs.push_back(av);
                } else {
                    asmjit::x86::Gp ag = cc.new_gp32("thin_ai");
                    if (item.isConst) {
                        cc.mov(ag, asmjit::imm(item.constBits));
                    } else if (item.kind == thin_detail::ThinValKind::I32) {
                        ag = item.gp;
                    } else {
                        cc.movd(ag, item.xm);
                    }
                    argRegs.push_back(ag);
                }
            }
            asmjit::InvokeNode* call = nullptr;
            cc.invoke(asmjit::Out(call), asmjit::imm(fnAddr), sig);
            for (std::size_t a = 0; a < argRegs.size(); ++a) {
                call->set_arg(static_cast<std::uint32_t>(a), argRegs[a]);
            }
            if (hasRet) {
                vReg = thin_detail::ThinItem{};
                if (retFloat) {
                    vReg.kind = thin_detail::ThinValKind::F32;
                    vReg.xm = cc.new_xmm_ss("thin_rf");
                    call->set_ret(0, vReg.xm);
                } else {
                    vReg.kind = thin_detail::ThinValKind::I32;
                    vReg.gp = cc.new_gp32("thin_ri");
                    call->set_ret(0, vReg.gp);
                }
                vRegValid = true;
            }
            break;
        }
        default:
            return false;
        }
    }
    return false;
}

bool EmitThinTypedFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc, asUINT bcLen,
                           const JitConfig& config, JitCompilerStats& stats) {
    (void)stats;
    if (!config.enableThinEntry || func == nullptr || bc == nullptr || bcLen == 0) {
        return false;
    }
    auto* impl = static_cast<asCScriptFunction*>(func);
    if (impl->funcType != asFUNC_SCRIPT || impl->scriptData == nullptr || impl->DoesReturnOnStack() ||
        impl->scriptData->tryCatchInfo.GetLength() != 0 || impl->scriptData->variableSpace > 32) {
        return false;
    }
    const asUINT paramCount = impl->parameterTypes.GetLength();
    if (paramCount > 2) {
        return false;
    }
    const asCDataType& rt = impl->returnType;
    if (rt.IsReference() || rt.IsObject() || rt.IsObjectHandle() || rt.IsFuncdef() || rt.IsDoubleType()) {
        return false;
    }
    const bool retIsVoid = (rt.GetTokenType() == ttVoid);
    const bool retIsBool = rt.IsBooleanType();
    const bool retIsFloat = rt.IsFloatType();
    const bool retIsI32 =
        (rt.IsIntegerType() || rt.IsUnsignedType() || rt.IsEnumType()) && !retIsBool && rt.GetSizeInMemoryBytes() == 4;
    if (!retIsVoid && !retIsBool && !retIsFloat && !retIsI32) {
        return false;
    }
    bool paramIsBool[2] = {false, false};
    for (asUINT i = 0; i < paramCount; ++i) {
        const asCDataType& pt = impl->parameterTypes[i];
        if (pt.IsReference() || pt.IsObject() || pt.IsObjectHandle() || pt.IsFuncdef() || pt.IsDoubleType()) {
            return false;
        }
        const bool okP =
            pt.IsBooleanType() || pt.IsFloatType() ||
            ((pt.IsIntegerType() || pt.IsUnsignedType() || pt.IsEnumType()) && pt.GetSizeInMemoryBytes() == 4);
        if (!okP) {
            return false;
        }
        paramIsBool[i] = pt.IsBooleanType();
    }
    for (asUINT i = 0; i < impl->scriptData->objVariableInfo.GetLength(); ++i) {
        const asEObjVarInfoOption opt = impl->scriptData->objVariableInfo[i].option;
        if (opt == asOBJ_INIT || opt == asOBJ_UNINIT) {
            return false;
        }
    }
    for (asUINT i = 0; i < impl->scriptData->variables.GetLength(); ++i) {
        const asSScriptVariable* v = impl->scriptData->variables[i];
        if (v == nullptr) {
            continue;
        }
        if (v->type.IsObject() || v->type.IsObjectHandle() || v->type.IsFuncdef()) {
            return false;
        }
    }
    const bool hasObj = (impl->objectType != nullptr);
    const std::int32_t objSize = hasObj ? static_cast<std::int32_t>(impl->objectType->GetSize()) : 0;
    auto* engine = static_cast<asCScriptEngine*>(impl->GetEngine());

    std::vector<asUINT> instOffs;
    std::vector<asEBCInstr> instOps;
    std::unordered_map<asUINT, std::size_t> offToIdx;
    asUINT pos = 0;
    while (pos < bcLen) {
        const asEBCInstr op = static_cast<asEBCInstr>(*reinterpret_cast<const asBYTE*>(bc + pos));
        const int sz = asBCTypeSize[asBCInfo[op].type];
        if (sz <= 0 || pos + static_cast<asUINT>(sz) > bcLen || op == asBC_JMPP) {
            return false;
        }
        offToIdx[pos] = instOffs.size();
        instOffs.push_back(pos);
        instOps.push_back(op);
        pos += static_cast<asUINT>(sz);
    }
    if (instOffs.empty()) {
        return false;
    }

    auto isFwdBranchOp = [](asEBCInstr op) noexcept {
        return op == asBC_JMP || op == asBC_JZ || op == asBC_JNZ || op == asBC_JS || op == asBC_JNS || op == asBC_JP ||
               op == asBC_JNP || op == asBC_JLowZ || op == asBC_JLowNZ;
    };

    std::unordered_map<std::size_t, asmjit::Label> targetLabels;
    std::vector<bool> isTarget(instOffs.size(), false);
    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        const asEBCInstr op = instOps[i];
        if (isFwdBranchOp(op)) {
            const int sz = asBCTypeSize[asBCInfo[op].type];
            const int rel = ReadBcIntArg(bc + instOffs[i], 1);
            if (rel <= 0) {
                return false;
            }
            const asUINT dstOff = instOffs[i] + static_cast<asUINT>(sz) + static_cast<asUINT>(rel);
            const auto tit = offToIdx.find(dstOff);
            if (tit == offToIdx.end() || tit->second <= i) {
                return false;
            }
            isTarget[tit->second] = true;
        }
    }

    asmjit::FuncNode* fnNode =
        cc.add_func(asmjit::FuncSignature::build<std::uint32_t, void*, std::uint32_t, std::uint32_t>());
    if (fnNode == nullptr) {
        return false;
    }
    asmjit::x86::Gp objReg = cc.new_gp_ptr("thint_obj");
    asmjit::x86::Gp arg0Reg = cc.new_gp32("thint_a0");
    asmjit::x86::Gp arg1Reg = cc.new_gp32("thint_a1");
    fnNode->set_arg(0, objReg);
    fnNode->set_arg(1, arg0Reg);
    fnNode->set_arg(2, arg1Reg);

    std::unordered_map<short, asmjit::x86::Gp> slotRegs;
    auto getSlot = [&](short slot) -> asmjit::x86::Gp {
        auto it = slotRegs.find(slot);
        if (it != slotRegs.end()) {
            return it->second;
        }
        asmjit::x86::Gp g = cc.new_gp32("thint_s");
        cc.xor_(g, g);
        slotRegs[slot] = g;
        return g;
    };

    if (paramCount >= 1) {
        const short s0 = hasObj ? static_cast<short>(-static_cast<int>(kPtrWords)) : static_cast<short>(0);
        asmjit::x86::Gp g0 = cc.new_gp32("thint_p0");
        cc.mov(g0, arg0Reg);
        if (paramIsBool[0]) {
            cc.and_(g0, asmjit::imm(1u));
        }
        slotRegs[s0] = g0;
    }
    if (paramCount >= 2) {
        const short s1 = static_cast<short>(-static_cast<int>((hasObj ? kPtrWords : 0) + 1));
        asmjit::x86::Gp g1 = cc.new_gp32("thint_p1");
        cc.mov(g1, arg1Reg);
        if (paramIsBool[1]) {
            cc.and_(g1, asmjit::imm(1u));
        }
        slotRegs[s1] = g1;
    }

    asmjit::x86::Gp vReg = cc.new_gp32("thint_vr");
    cc.xor_(vReg, vReg);
    bool thisAddrValid = false;
    std::int32_t thisOff = 0;

    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        if (isTarget[i]) {
            targetLabels[i] = cc.new_label();
        }
    }

    struct StackElem {
        asmjit::x86::Gp gp;
        bool isConst = false;
        std::uint32_t constBits = 0;
    };
    std::vector<StackElem> stack;
    asmjit::x86::Gp retGp = cc.new_gp32("thint_ret");
    asmjit::Label epilogLabel = cc.new_label();
    bool sawRet = false;

    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        if (isTarget[i]) {
            if (!stack.empty()) {
                return false;
            }
            thisAddrValid = false;
            cc.bind(targetLabels[i]);
        }
        const asDWORD* ip = bc + instOffs[i];
        const asEBCInstr op = instOps[i];
        switch (op) {
        case asBC_JitEntry:
        case asBC_SUSPEND:
        case asBC_ClrHi:
        case asBC_LABEL:
        case asBC_Block:
        case asBC_ObjInfo:
        case asBC_VarDecl:
        case asBC_LINE:
            break;
        case asBC_RET:
            if (retIsVoid) {
                cc.xor_(retGp, retGp);
            } else if (retIsBool) {
                cc.mov(retGp, vReg);
                cc.and_(retGp, asmjit::imm(1u));
            } else {
                cc.mov(retGp, vReg);
            }
            cc.jmp(epilogLabel);
            sawRet = true;
            thisAddrValid = false;
            stack.clear();
            break;
        case asBC_LoadThisR: {
            if (!hasObj) {
                return false;
            }
            const short off = ReadBcSWordArg0(ip);
            if (off < 0 || off + 4 > objSize) {
                return false;
            }
            thisOff = off;
            thisAddrValid = true;
            break;
        }
        case asBC_RDR1:
        case asBC_RDR2:
        case asBC_RDR4: {
            if (!thisAddrValid) {
                return false;
            }
            const int need = (op == asBC_RDR1) ? 1 : (op == asBC_RDR2 ? 2 : 4);
            if (thisOff < 0 || thisOff + need > objSize) {
                return false;
            }
            asmjit::x86::Gp dst = getSlot(ReadBcSWordArg0(ip));
            if (op == asBC_RDR1) {
                cc.movzx(dst, asmjit::x86::byte_ptr(objReg, thisOff));
            } else if (op == asBC_RDR2) {
                cc.movzx(dst, asmjit::x86::word_ptr(objReg, thisOff));
            } else {
                cc.mov(dst, asmjit::x86::dword_ptr(objReg, thisOff));
            }
            break;
        }
        case asBC_WRTV1:
        case asBC_WRTV2:
        case asBC_WRTV4: {
            if (!thisAddrValid) {
                return false;
            }
            const int need = (op == asBC_WRTV1) ? 1 : (op == asBC_WRTV2 ? 2 : 4);
            if (thisOff < 0 || thisOff + need > objSize) {
                return false;
            }
            asmjit::x86::Gp src = getSlot(ReadBcSWordArg0(ip));
            if (op == asBC_WRTV1) {
                cc.mov(asmjit::x86::byte_ptr(objReg, thisOff), src.r8());
            } else if (op == asBC_WRTV2) {
                cc.mov(asmjit::x86::word_ptr(objReg, thisOff), src.r16());
            } else {
                cc.mov(asmjit::x86::dword_ptr(objReg, thisOff), src);
            }
            break;
        }
        case asBC_PshC4: {
            StackElem el;
            el.isConst = true;
            el.constBits = ReadBcDWordArg(ip, 1);
            stack.push_back(el);
            break;
        }
        case asBC_PshV4: {
            StackElem el;
            el.gp = getSlot(ReadBcSWordArg0(ip));
            stack.push_back(el);
            break;
        }
        case asBC_PshG4: {
            const asPWORD gaddr = ReadBcPtrArg(ip, 1);
            if (gaddr == 0) {
                return false;
            }
            asmjit::x86::Gp gp = cc.new_gp_ptr("thint_gp");
            asmjit::x86::Gp val = cc.new_gp32("thint_gv");
            cc.mov(gp, asmjit::imm(gaddr));
            cc.mov(val, asmjit::x86::dword_ptr(gp));
            StackElem el;
            el.gp = val;
            stack.push_back(el);
            break;
        }
        case asBC_CpyGtoV4: {
            const asPWORD gaddr = ReadBcPtrArg(ip, 1);
            if (gaddr == 0) {
                return false;
            }
            asmjit::x86::Gp gp = cc.new_gp_ptr("thint_gp2");
            cc.mov(gp, asmjit::imm(gaddr));
            cc.mov(getSlot(ReadBcSWordArg0(ip)), asmjit::x86::dword_ptr(gp));
            break;
        }
        case asBC_SetV1:
            cc.mov(getSlot(ReadBcSWordArg0(ip)), asmjit::imm(ReadBcDWordArg(ip, 1) & 0xFFu));
            break;
        case asBC_SetV2:
            cc.mov(getSlot(ReadBcSWordArg0(ip)), asmjit::imm(static_cast<std::uint32_t>(ReadBcWordArg1(ip))));
            break;
        case asBC_SetV4:
            cc.mov(getSlot(ReadBcSWordArg0(ip)), asmjit::imm(ReadBcDWordArg(ip, 1)));
            break;
        case asBC_CpyVtoV4:
            cc.mov(getSlot(ReadBcSWordArg0(ip)), getSlot(ReadBcSWordArg1(ip)));
            break;
        case asBC_CpyVtoR4:
            cc.mov(vReg, getSlot(ReadBcSWordArg0(ip)));
            thisAddrValid = false;
            break;
        case asBC_CpyRtoV4:
            cc.mov(getSlot(ReadBcSWordArg0(ip)), vReg);
            break;
        case asBC_ADDi:
        case asBC_SUBi:
        case asBC_MULi:
        case asBC_BAND:
        case asBC_BOR:
        case asBC_BXOR:
        case asBC_BSLL:
        case asBC_BSRL:
        case asBC_BSRA: {
            asmjit::x86::Gp dst = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Gp s1 = getSlot(ReadBcSWordArg1(ip));
            asmjit::x86::Gp s2 = getSlot(ReadBcSWordArg2(ip));
            asmjit::x86::Gp tmp = cc.new_gp32("thint_ib");
            cc.mov(tmp, s1);
            if (op == asBC_ADDi) {
                cc.add(tmp, s2);
            } else if (op == asBC_SUBi) {
                cc.sub(tmp, s2);
            } else if (op == asBC_MULi) {
                cc.imul(tmp, s2);
            } else if (op == asBC_BAND) {
                cc.and_(tmp, s2);
            } else if (op == asBC_BOR) {
                cc.or_(tmp, s2);
            } else if (op == asBC_BXOR) {
                cc.xor_(tmp, s2);
            } else {
                asmjit::x86::Gp sh = cc.new_gp32("thint_sh");
                cc.mov(sh, s2);
                if (op == asBC_BSLL) {
                    cc.shl(tmp, sh.r8());
                } else if (op == asBC_BSRL) {
                    cc.shr(tmp, sh.r8());
                } else {
                    cc.sar(tmp, sh.r8());
                }
            }
            cc.mov(dst, tmp);
            break;
        }
        case asBC_ADDIi:
        case asBC_SUBIi:
        case asBC_MULIi: {
            asmjit::x86::Gp dst = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Gp s1 = getSlot(ReadBcSWordArg1(ip));
            const int immI = ReadBcIntArg(ip, 2);
            asmjit::x86::Gp tmp = cc.new_gp32("thint_ii");
            cc.mov(tmp, s1);
            if (op == asBC_ADDIi) {
                cc.add(tmp, asmjit::imm(immI));
            } else if (op == asBC_SUBIi) {
                cc.sub(tmp, asmjit::imm(immI));
            } else {
                cc.imul(tmp, asmjit::imm(immI));
            }
            cc.mov(dst, tmp);
            break;
        }
        case asBC_IncVi:
            cc.add(getSlot(ReadBcSWordArg0(ip)), asmjit::imm(1));
            break;
        case asBC_DecVi:
            cc.sub(getSlot(ReadBcSWordArg0(ip)), asmjit::imm(1));
            break;
        case asBC_NEGi:
            cc.neg(getSlot(ReadBcSWordArg0(ip)));
            break;
        case asBC_BNOT:
            cc.not_(getSlot(ReadBcSWordArg0(ip)));
            break;
        case asBC_NOT: {
            asmjit::x86::Gp s = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Gp r = cc.new_gp32("thint_not");
            cc.xor_(r, r);
            cc.test(s, s);
            cc.sete(r.r8());
            cc.mov(s, r);
            break;
        }
        case asBC_ADDf:
        case asBC_SUBf:
        case asBC_MULf: {
            asmjit::x86::Gp dst = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Vec a = cc.new_xmm_ss("thint_fa");
            asmjit::x86::Vec b = cc.new_xmm_ss("thint_fb");
            cc.movd(a, getSlot(ReadBcSWordArg1(ip)));
            cc.movd(b, getSlot(ReadBcSWordArg2(ip)));
            if (op == asBC_ADDf) {
                cc.addss(a, b);
            } else if (op == asBC_SUBf) {
                cc.subss(a, b);
            } else {
                cc.mulss(a, b);
            }
            cc.movd(dst, a);
            break;
        }
        case asBC_ADDIf:
        case asBC_SUBIf:
        case asBC_MULIf: {
            asmjit::x86::Gp dst = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Vec a = cc.new_xmm_ss("thint_fia");
            cc.movd(a, getSlot(ReadBcSWordArg1(ip)));
            asmjit::x86::Mem c = cc.new_float_const(asmjit::ConstPoolScope::kLocal, ReadBcFloatArg(ip, 2));
            if (op == asBC_ADDIf) {
                cc.addss(a, c);
            } else if (op == asBC_SUBIf) {
                cc.subss(a, c);
            } else {
                cc.mulss(a, c);
            }
            cc.movd(dst, a);
            break;
        }
        case asBC_NEGf:
            cc.xor_(getSlot(ReadBcSWordArg0(ip)), asmjit::imm(0x80000000u));
            break;
        case asBC_iTOf: {
            asmjit::x86::Gp s = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Vec f = cc.new_xmm_ss("thint_i2f");
            cc.xorps(f, f);
            cc.cvtsi2ss(f, s);
            cc.movd(s, f);
            break;
        }
        case asBC_fTOi: {
            asmjit::x86::Gp s = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Vec f = cc.new_xmm_ss("thint_f2i");
            cc.movd(f, s);
            cc.cvttss2si(s, f);
            break;
        }
        case asBC_CMPi:
        case asBC_CMPIi:
        case asBC_CMPu:
        case asBC_CMPIu: {
            const bool isSigned = (op == asBC_CMPi || op == asBC_CMPIi);
            const bool isImm = (op == asBC_CMPIi || op == asBC_CMPIu);
            asmjit::x86::Gp a = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Gp tmp = cc.new_gp32("thint_ct");
            cc.xor_(vReg, vReg);
            if (isImm) {
                cc.cmp(a, asmjit::imm(ReadBcIntArg(ip, 1)));
            } else {
                cc.cmp(a, getSlot(ReadBcSWordArg1(ip)));
            }
            cc.mov(tmp, asmjit::imm(-1));
            if (isSigned) {
                cc.cmovl(vReg, tmp);
                cc.mov(tmp, asmjit::imm(1));
                cc.cmovg(vReg, tmp);
            } else {
                cc.cmovb(vReg, tmp);
                cc.mov(tmp, asmjit::imm(1));
                cc.cmova(vReg, tmp);
            }
            thisAddrValid = false;
            break;
        }
        case asBC_CMPf:
        case asBC_CMPIf: {
            asmjit::x86::Vec a = cc.new_xmm_ss("thint_cfa");
            asmjit::x86::Vec b = cc.new_xmm_ss("thint_cfb");
            asmjit::x86::Gp tmp = cc.new_gp32("thint_cft");
            asmjit::Label done = cc.new_label();
            cc.movd(a, getSlot(ReadBcSWordArg0(ip)));
            if (op == asBC_CMPIf) {
                cc.movss(b, cc.new_float_const(asmjit::ConstPoolScope::kLocal, ReadBcFloatArg(ip, 1)));
            } else {
                cc.movd(b, getSlot(ReadBcSWordArg1(ip)));
            }
            cc.mov(vReg, asmjit::imm(1));
            cc.ucomiss(a, b);
            cc.jp(done);
            cc.ja(done);
            cc.mov(tmp, asmjit::imm(0));
            cc.cmove(vReg, tmp);
            cc.mov(tmp, asmjit::imm(-1));
            cc.cmovb(vReg, tmp);
            cc.bind(done);
            thisAddrValid = false;
            break;
        }
        case asBC_TZ:
        case asBC_TNZ:
        case asBC_TS:
        case asBC_TNS:
        case asBC_TP:
        case asBC_TNP: {
            asmjit::x86::Gp r = cc.new_gp32("thint_tr");
            cc.xor_(r, r);
            cc.test(vReg, vReg);
            if (op == asBC_TZ) {
                cc.sete(r.r8());
            } else if (op == asBC_TNZ) {
                cc.setne(r.r8());
            } else if (op == asBC_TS) {
                cc.sets(r.r8());
            } else if (op == asBC_TNS) {
                cc.setns(r.r8());
            } else if (op == asBC_TP) {
                cc.setg(r.r8());
            } else {
                cc.setle(r.r8());
            }
            cc.mov(vReg, r);
            thisAddrValid = false;
            break;
        }
        case asBC_JMP:
        case asBC_JZ:
        case asBC_JNZ:
        case asBC_JS:
        case asBC_JNS:
        case asBC_JP:
        case asBC_JNP:
        case asBC_JLowZ:
        case asBC_JLowNZ: {
            if (!stack.empty()) {
                return false;
            }
            const int sz = asBCTypeSize[asBCInfo[op].type];
            const int rel = ReadBcIntArg(ip, 1);
            const asUINT dstOff = instOffs[i] + static_cast<asUINT>(sz) + static_cast<asUINT>(rel);
            const std::size_t dstIdx = offToIdx[dstOff];
            asmjit::Label dstLbl = targetLabels[dstIdx];
            if (op == asBC_JMP) {
                cc.jmp(dstLbl);
            } else if (op == asBC_JLowZ || op == asBC_JLowNZ) {
                cc.test(vReg.r8(), vReg.r8());
                if (op == asBC_JLowZ) {
                    cc.jz(dstLbl);
                } else {
                    cc.jnz(dstLbl);
                }
            } else {
                cc.test(vReg, vReg);
                if (op == asBC_JZ) {
                    cc.jz(dstLbl);
                } else if (op == asBC_JNZ) {
                    cc.jnz(dstLbl);
                } else if (op == asBC_JS) {
                    cc.js(dstLbl);
                } else if (op == asBC_JNS) {
                    cc.jns(dstLbl);
                } else if (op == asBC_JP) {
                    cc.jg(dstLbl);
                } else {
                    cc.jle(dstLbl);
                }
            }
            break;
        }
        case asBC_CALLSYS: {
            if (!config.thinAllowCalls || engine == nullptr) {
                return false;
            }
            const int fid = ReadBcIntArg(ip, 1);
            if (fid < 0 || static_cast<asUINT>(fid) >= engine->scriptFunctions.GetLength()) {
                return false;
            }
            asCScriptFunction* cf = engine->scriptFunctions[fid];
            asmjit::CallConvId ccId = asmjit::CallConvId::kCDecl;
            bool hasRet = false;
            bool retFloat = false;
            std::vector<bool> argFloat;
            if (!thin_detail::IsThinScalarSysCall(cf, config, ccId, hasRet, retFloat, argFloat)) {
                return false;
            }
            if (stack.size() < argFloat.size()) {
                return false;
            }
            asPWORD fnAddr = 0;
            std::memcpy(&fnAddr, &cf->sysFuncIntf->func, sizeof(fnAddr));
            if (fnAddr == 0) {
                return false;
            }
            asmjit::FuncSignature sig(ccId);
            sig.set_ret(!hasRet ? asmjit::TypeId::kVoid
                                : (retFloat ? asmjit::TypeId::kFloat32 : asmjit::TypeId::kInt32));
            for (bool isF : argFloat) {
                sig.add_arg(isF ? asmjit::TypeId::kFloat32 : asmjit::TypeId::kInt32);
            }
            std::vector<asmjit::Reg> argRegs;
            argRegs.reserve(argFloat.size());
            for (std::size_t a = 0; a < argFloat.size(); ++a) {
                const StackElem el = stack.back();
                stack.pop_back();
                if (argFloat[a]) {
                    asmjit::x86::Vec av = cc.new_xmm_ss("thint_af");
                    if (el.isConst) {
                        float fv = 0.0f;
                        std::memcpy(&fv, &el.constBits, sizeof(fv));
                        cc.movss(av, cc.new_float_const(asmjit::ConstPoolScope::kLocal, fv));
                    } else {
                        cc.movd(av, el.gp);
                    }
                    argRegs.push_back(av);
                } else {
                    asmjit::x86::Gp ag = cc.new_gp32("thint_ai");
                    if (el.isConst) {
                        cc.mov(ag, asmjit::imm(el.constBits));
                    } else {
                        ag = el.gp;
                    }
                    argRegs.push_back(ag);
                }
            }
            asmjit::InvokeNode* call = nullptr;
            cc.invoke(asmjit::Out(call), asmjit::imm(fnAddr), sig);
            for (std::size_t a = 0; a < argRegs.size(); ++a) {
                call->set_arg(static_cast<std::uint32_t>(a), argRegs[a]);
            }
            if (hasRet) {
                if (retFloat) {
                    asmjit::x86::Vec rx = cc.new_xmm_ss("thint_rf");
                    call->set_ret(0, rx);
                    cc.movd(vReg, rx);
                } else {
                    call->set_ret(0, vReg);
                }
                thisAddrValid = false;
            }
            break;
        }
        default:
            return false;
        }
    }
    if (!sawRet) {
        return false;
    }
    cc.bind(epilogLabel);
    cc.ret(retGp);
    cc.end_func();
    return true;
}

bool EmitThinGuardedFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc, asUINT bcLen,
                             const JitConfig& config, JitCompilerStats& stats) {
    (void)stats;
    if (!config.enableThinEntry || !config.entVars.IsValid() || func == nullptr || bc == nullptr || bcLen == 0) {
        return false;
    }
    auto* impl = static_cast<asCScriptFunction*>(func);
    if (impl->funcType != asFUNC_SCRIPT || impl->scriptData == nullptr || impl->DoesReturnOnStack() ||
        impl->scriptData->tryCatchInfo.GetLength() != 0 || impl->scriptData->variableSpace > 64) {
        return false;
    }
    if (impl->objectType == nullptr) {
        return false;
    }
    const asUINT paramCount = impl->parameterTypes.GetLength();
    if (paramCount > 2) {
        return false;
    }
    const asCDataType& rt = impl->returnType;
    if (rt.IsReference() || rt.IsObject() || rt.IsObjectHandle() || rt.IsFuncdef() || rt.IsDoubleType()) {
        return false;
    }
    const bool retIsVoid = (rt.GetTokenType() == ttVoid);
    const bool retIsBool = rt.IsBooleanType();
    const bool retIsFloat = rt.IsFloatType();
    const bool retIsI32 =
        (rt.IsIntegerType() || rt.IsUnsignedType() || rt.IsEnumType()) && !retIsBool && rt.GetSizeInMemoryBytes() == 4;
    if (!retIsVoid && !retIsBool && !retIsFloat && !retIsI32) {
        return false;
    }
    bool paramIsBool[2] = {false, false};
    for (asUINT i = 0; i < paramCount; ++i) {
        const asCDataType& pt = impl->parameterTypes[i];
        if (pt.IsReference() || pt.IsObject() || pt.IsObjectHandle() || pt.IsFuncdef() || pt.IsDoubleType()) {
            return false;
        }
        const bool okP =
            pt.IsBooleanType() || pt.IsFloatType() ||
            ((pt.IsIntegerType() || pt.IsUnsignedType() || pt.IsEnumType()) && pt.GetSizeInMemoryBytes() == 4);
        if (!okP) {
            return false;
        }
        paramIsBool[i] = pt.IsBooleanType();
    }

    auto isVec3TypeInfo = [&](const asITypeInfo* ti) noexcept -> bool {
        if (!config.vec3.IsValid() || ti == nullptr || ti->GetName() == nullptr) {
            return false;
        }
        const char* ns = ti->GetNamespace();
        return (ns == nullptr || ns[0] == '\0') && config.vec3.typeName == ti->GetName();
    };
    auto isEntVarsTypeInfo = [&](const asITypeInfo* ti) noexcept -> bool {
        if (!config.entVars.IsValid() || ti == nullptr || ti->GetName() == nullptr) {
            return false;
        }
        return config.entVars.typeName == ti->GetName();
    };

    for (asUINT i = 0; i < impl->scriptData->variables.GetLength(); ++i) {
        const asSScriptVariable* v = impl->scriptData->variables[i];
        if (v == nullptr) {
            continue;
        }
        if (v->type.IsFuncdef() || v->type.IsDoubleType()) {
            return false;
        }
        if (v->type.IsObjectHandle()) {
            if (!isEntVarsTypeInfo(v->type.GetTypeInfo())) {
                return false;
            }
        } else if (v->type.IsObject()) {
            if (!isVec3TypeInfo(v->type.GetTypeInfo())) {
                return false;
            }
        } else if (v->type.GetSizeInMemoryBytes() > 4) {
            return false;
        }
    }

    for (asUINT i = 0; i < impl->scriptData->objVariableInfo.GetLength(); ++i) {
        const asSObjectVariableInfo& ovi = impl->scriptData->objVariableInfo[i];
        const asEObjVarInfoOption opt = ovi.option;
        if (opt == asOBJ_INIT || opt == asOBJ_UNINIT) {
            bool matched = false;
            for (asUINT vi = 0; vi < impl->scriptData->variables.GetLength(); ++vi) {
                const asSScriptVariable* v = impl->scriptData->variables[vi];
                if (v != nullptr && v->stackOffset == ovi.variableOffset) {
                    if (isVec3TypeInfo(v->type.GetTypeInfo()) || isEntVarsTypeInfo(v->type.GetTypeInfo())) {
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched) {
                return false;
            }
        }
    }

    const std::int32_t objSize = static_cast<std::int32_t>(impl->objectType->GetSize());
    auto* engine = static_cast<asCScriptEngine*>(impl->GetEngine());

    std::unordered_map<std::string, std::size_t> evFieldMap;
    for (std::size_t fi = 0; fi < config.entVars.fields.size(); ++fi) {
        evFieldMap[config.entVars.fields[fi].methodName] = fi;
    }

    using tier2_detail::EvCallInfo;
    using tier2_detail::EvOpKind;
    using tier2_detail::VecOpKind;

    auto classifyEv = [&](asCScriptFunction* cf) -> EvCallInfo {
        EvCallInfo out;
        if (cf == nullptr || cf->GetObjectType() == nullptr || !isEntVarsTypeInfo(cf->GetObjectType())) {
            return out;
        }
        const char* name = cf->GetName();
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
            if (cf->GetParamCount() == 0) {
                out.kind = EvOpKind::FloatGet;
            }
            break;
        case EntVarsFieldKind::FloatSet:
            if (cf->GetParamCount() == 1) {
                out.kind = EvOpKind::FloatSet;
            }
            break;
        case EntVarsFieldKind::IntGet:
            if (cf->GetParamCount() == 0) {
                out.kind = EvOpKind::IntGet;
            }
            break;
        case EntVarsFieldKind::IntSet:
            if (cf->GetParamCount() == 1) {
                out.kind = EvOpKind::IntSet;
            }
            break;
        case EntVarsFieldKind::VecGet:
            if (cf->GetParamCount() == 0 && cf->DoesReturnOnStack()) {
                out.kind = EvOpKind::VecGet;
            }
            break;
        case EntVarsFieldKind::VecSet:
            if (cf->GetParamCount() == 1) {
                out.kind = EvOpKind::VecSet;
            }
            break;
        }
        return out;
    };

    auto classifyVec = [&](asCScriptFunction* cf) -> VecOpKind {
        if (!config.vec3Intrinsic || !config.vec3.IsValid() || cf == nullptr || cf->GetObjectType() == nullptr) {
            return VecOpKind::None;
        }
        asITypeInfo* objType = cf->GetObjectType();
        if (!isVec3TypeInfo(objType)) {
            return VecOpKind::None;
        }
        auto* asObjType = static_cast<asCObjectType*>(objType);
        if (asObjType->beh.constructors.Exists(cf->id)) {
            if (cf->GetParamCount() == 0) {
                return VecOpKind::ZeroInit;
            }
            if (cf->GetParamCount() == 3) {
                int t0 = 0, t1 = 0, t2 = 0;
                cf->GetParam(0, &t0);
                cf->GetParam(1, &t1);
                cf->GetParam(2, &t2);
                if (t0 == asTYPEID_FLOAT && t1 == asTYPEID_FLOAT && t2 == asTYPEID_FLOAT) {
                    return VecOpKind::InitXYZ;
                }
            }
            return VecOpKind::None;
        }
        const char* name = cf->GetName();
        if (name == nullptr) {
            return VecOpKind::None;
        }
        const std::string_view fn(name);
        const int vecTypeId = objType->GetTypeId();
        const bool retOnStack = cf->DoesReturnOnStack();
        if ((fn == "opAdd" || fn == "opSub") && retOnStack && cf->GetReturnTypeId() == vecTypeId &&
            cf->GetParamCount() == 1) {
            int p = 0;
            asDWORD fl = 0;
            cf->GetParam(0, &p, &fl);
            if (p == vecTypeId && (fl & asTM_INREF) != 0) {
                return fn == "opAdd" ? VecOpKind::Add : VecOpKind::Sub;
            }
        }
        if ((fn == "opMul" || fn == "opMul_r" || fn == "opDiv") && retOnStack && cf->GetReturnTypeId() == vecTypeId &&
            cf->GetParamCount() == 1) {
            int p = 0;
            cf->GetParam(0, &p);
            if (p == asTYPEID_FLOAT) {
                return fn == "opDiv" ? VecOpKind::Div : (fn == "opMul_r" ? VecOpKind::MulR : VecOpKind::Mul);
            }
        }
        if (fn == "opNeg" && retOnStack && cf->GetParamCount() == 0 && cf->GetReturnTypeId() == vecTypeId) {
            return VecOpKind::Neg;
        }
        if (fn == "opEquals" && cf->GetReturnTypeId() == asTYPEID_BOOL && cf->GetParamCount() == 1) {
            int p = 0;
            asDWORD fl = 0;
            cf->GetParam(0, &p, &fl);
            if (p == vecTypeId && (fl & asTM_INREF) != 0) {
                return VecOpKind::Eq;
            }
        }
        if ((fn == "Length" || fn == "Length2D") && cf->GetParamCount() == 0 &&
            cf->GetReturnTypeId() == asTYPEID_FLOAT) {
            return fn == "Length" ? VecOpKind::Length : VecOpKind::Length2D;
        }
        if (fn == "DotProduct" && cf->GetReturnTypeId() == asTYPEID_FLOAT && cf->GetParamCount() == 1) {
            int p = 0;
            asDWORD fl = 0;
            cf->GetParam(0, &p, &fl);
            if (p == vecTypeId && (fl & asTM_INREF) != 0) {
                return VecOpKind::Dot;
            }
        }
        return VecOpKind::None;
    };

    std::vector<asUINT> instOffs;
    std::vector<asEBCInstr> instOps;
    std::unordered_map<asUINT, std::size_t> offToIdx;
    asUINT pos = 0;
    while (pos < bcLen) {
        const asEBCInstr op = static_cast<asEBCInstr>(*reinterpret_cast<const asBYTE*>(bc + pos));
        const int sz = asBCTypeSize[asBCInfo[op].type];
        if (sz <= 0 || pos + static_cast<asUINT>(sz) > bcLen || op == asBC_JMPP) {
            return false;
        }
        offToIdx[pos] = instOffs.size();
        instOffs.push_back(pos);
        instOps.push_back(op);
        pos += static_cast<asUINT>(sz);
    }
    if (instOffs.empty()) {
        return false;
    }

    auto isFwdBranchOp = [](asEBCInstr op) noexcept {
        return op == asBC_JMP || op == asBC_JZ || op == asBC_JNZ || op == asBC_JS || op == asBC_JNS || op == asBC_JP ||
               op == asBC_JNP || op == asBC_JLowZ || op == asBC_JLowNZ;
    };

    std::vector<bool> isTarget(instOffs.size(), false);
    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        const asEBCInstr op = instOps[i];
        if (isFwdBranchOp(op)) {
            const int sz = asBCTypeSize[asBCInfo[op].type];
            const int rel = ReadBcIntArg(bc + instOffs[i], 1);
            if (rel <= 0) {
                return false;
            }
            const asUINT dstOff = instOffs[i] + static_cast<asUINT>(sz) + static_cast<asUINT>(rel);
            const auto tit = offToIdx.find(dstOff);
            if (tit == offToIdx.end() || tit->second <= i) {
                return false;
            }
            isTarget[tit->second] = true;
        }
    }

    std::unordered_set<std::int32_t> evMemberOffSet;
    std::vector<std::int32_t> evMemberOffs;
    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        if (instOps[i] == asBC_PshVPtr && ReadBcSWordArg0(bc + instOffs[i]) == 0) {
            std::size_t scan = i + 1;
            std::int64_t totalOff = 0;
            std::size_t addCount = 0;
            while (scan < instOffs.size() && instOps[scan] == asBC_ADDSi && !isTarget[scan]) {
                const std::int32_t d = static_cast<std::int32_t>(ReadBcSWordArg0(bc + instOffs[scan]));
                if (d < 0 || totalOff + d > INT32_MAX) {
                    addCount = 0;
                    break;
                }
                totalOff += d;
                ++addCount;
                ++scan;
            }
            if (addCount >= 1 && scan < instOffs.size() && instOps[scan] == asBC_RDSPtr && !isTarget[scan]) {
                const std::int32_t mOff = static_cast<std::int32_t>(totalOff);
                if (mOff < 0 || mOff + static_cast<std::int32_t>(kPtrBytes) > objSize) {
                    return false;
                }
                if (evMemberOffSet.insert(mOff).second) {
                    evMemberOffs.push_back(mOff);
                }
            }
        }
        if (instOps[i] == asBC_REFCPY) {
            return false;
        }
        if (instOps[i] == asBC_RefCpyV) {
            const auto* oti = reinterpret_cast<const asITypeInfo*>(ReadBcPtrArg(bc + instOffs[i], 1));
            if (!isEntVarsTypeInfo(oti)) {
                return false;
            }
        }
        if (instOps[i] == asBC_FREE) {
            const auto* oti = reinterpret_cast<const asITypeInfo*>(ReadBcPtrArg(bc + instOffs[i], 1));
            if (!isEntVarsTypeInfo(oti)) {
                return false;
            }
        }
    }

    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        if (instOps[i] == asBC_LoadThisR) {
            const std::int32_t off = static_cast<std::int32_t>(ReadBcSWordArg0(bc + instOffs[i]));
            for (const std::int32_t evOff : evMemberOffs) {
                if (off < evOff + static_cast<std::int32_t>(kPtrBytes) && off + 4 > evOff) {
                    return false;
                }
            }
        }
    }

    asmjit::FuncNode* fnNode =
        cc.add_func(asmjit::FuncSignature::build<std::uint32_t, void*, std::uint32_t, std::uint32_t, std::uint32_t*>());
    if (fnNode == nullptr) {
        return false;
    }
    asmjit::x86::Gp objReg = cc.new_gp_ptr("tg_obj");
    asmjit::x86::Gp arg0Reg = cc.new_gp32("tg_a0");
    asmjit::x86::Gp arg1Reg = cc.new_gp32("tg_a1");
    asmjit::x86::Gp outRetPtr = cc.new_gp_ptr("tg_out");
    fnNode->set_arg(0, objReg);
    fnNode->set_arg(1, arg0Reg);
    fnNode->set_arg(2, arg1Reg);
    fnNode->set_arg(3, outRetPtr);

    asmjit::Label bailLabel = cc.new_label();
    asmjit::Label epilogLabel = cc.new_label();
    cc.test(objReg, objReg);
    cc.jz(bailLabel);

    struct EvMemberRegs {
        asmjit::x86::Gp wrapReg;
        asmjit::x86::Gp rawReg;
    };
    std::unordered_map<std::int32_t, EvMemberRegs> evRegs;
    for (const std::int32_t mOff : evMemberOffs) {
        EvMemberRegs mr;
        mr.wrapReg = cc.new_gp_ptr("tg_evw");
        mr.rawReg = cc.new_gp_ptr("tg_evr");
        cc.mov(mr.wrapReg, asmjit::x86::ptr(objReg, mOff, static_cast<std::uint32_t>(kPtrBytes)));
        cc.xor_(mr.rawReg, mr.rawReg);
        asmjit::Label skipVal = cc.new_label();
        cc.test(mr.wrapReg, mr.wrapReg);
        cc.jz(skipVal);
        cc.mov(mr.rawReg, asmjit::x86::ptr(mr.wrapReg, static_cast<std::int32_t>(config.entVars.rawPtrOffset),
                                           static_cast<std::uint32_t>(kPtrBytes)));
        cc.test(mr.rawReg, mr.rawReg);
        cc.jz(bailLabel);
        if (!config.entVars.unchecked) {
            // Issue independent wrapper pointer loads upfront before serializing null/value checks.
            asmjit::x86::Gp epPtr = cc.new_gp_ptr("tg_epp");
            asmjit::x86::Gp freePtr = cc.new_gp_ptr("tg_frp");
            asmjit::x86::Gp serPtr = cc.new_gp_ptr("tg_srp");
            asmjit::x86::Gp ldPtr = cc.new_gp_ptr("tg_ldp");
            cc.mov(epPtr, asmjit::x86::ptr(mr.wrapReg, static_cast<std::int32_t>(config.entVars.liveEpochPtrOffset),
                                           static_cast<std::uint32_t>(kPtrBytes)));
            cc.mov(freePtr, asmjit::x86::ptr(mr.wrapReg, static_cast<std::int32_t>(config.entVars.liveFreePtrOffset),
                                             static_cast<std::uint32_t>(kPtrBytes)));
            cc.mov(serPtr, asmjit::x86::ptr(mr.wrapReg, static_cast<std::int32_t>(config.entVars.liveSerialPtrOffset),
                                            static_cast<std::uint32_t>(kPtrBytes)));
            cc.mov(ldPtr, asmjit::x86::ptr(mr.wrapReg, static_cast<std::int32_t>(config.entVars.isLoadingPtrOffset),
                                           static_cast<std::uint32_t>(kPtrBytes)));
            cc.test(epPtr, epPtr);
            cc.jz(bailLabel);
            if constexpr (kPtrBytes == 8) {
                asmjit::x86::Gp epVal = cc.new_gp64("tg_epv");
                cc.mov(epVal, asmjit::x86::qword_ptr(epPtr));
                cc.cmp(epVal,
                       asmjit::x86::qword_ptr(mr.wrapReg, static_cast<std::int32_t>(config.entVars.cachedEpochOffset)));
                cc.jne(bailLabel);
            } else {
                asmjit::x86::Gp lo = cc.new_gp32("tg_eplo");
                asmjit::x86::Gp hi = cc.new_gp32("tg_ephi");
                cc.mov(lo, asmjit::x86::dword_ptr(epPtr, 0));
                cc.cmp(lo,
                       asmjit::x86::dword_ptr(mr.wrapReg, static_cast<std::int32_t>(config.entVars.cachedEpochOffset)));
                cc.jne(bailLabel);
                cc.mov(hi, asmjit::x86::dword_ptr(epPtr, 4));
                cc.cmp(hi, asmjit::x86::dword_ptr(mr.wrapReg,
                                                  static_cast<std::int32_t>(config.entVars.cachedEpochOffset) + 4));
                cc.jne(bailLabel);
            }
            cc.test(freePtr, freePtr);
            cc.jz(bailLabel);
            cc.cmp(asmjit::x86::dword_ptr(freePtr), asmjit::imm(0));
            cc.jne(bailLabel);
            cc.test(serPtr, serPtr);
            cc.jz(bailLabel);
            asmjit::x86::Gp serVal = cc.new_gp32("tg_srv");
            cc.mov(serVal, asmjit::x86::dword_ptr(serPtr));
            cc.cmp(serVal,
                   asmjit::x86::dword_ptr(mr.wrapReg, static_cast<std::int32_t>(config.entVars.cachedSerialOffset)));
            cc.jne(bailLabel);
            asmjit::Label ldOk = cc.new_label();
            cc.test(ldPtr, ldPtr);
            cc.jz(ldOk);
            cc.cmp(asmjit::x86::byte_ptr(ldPtr), asmjit::imm(0));
            cc.jne(bailLabel);
            cc.bind(ldOk);
        }
        cc.bind(skipVal);
        evRegs[mOff] = mr;
    }

    // Collect slots unconditionally written or unused before first branch so we skip dead prologue zeros.
    std::unordered_set<short> skipPreZeroSlots;
    std::unordered_set<short> skipPreZeroVecs;
    {
        std::unordered_set<short> touchedScalars;
        std::unordered_set<short> touchedVecs;
        for (std::size_t i = 0; i < instOffs.size(); ++i) {
            if (isTarget[i]) {
                break;
            }
            const asDWORD* ip = bc + instOffs[i];
            const asEBCInstr op = instOps[i];
            if (op == asBC_JMP || op == asBC_JZ || op == asBC_JNZ || op == asBC_JS || op == asBC_JNS || op == asBC_JP ||
                op == asBC_JNP || op == asBC_JLowZ || op == asBC_JLowNZ || op == asBC_RET) {
                break;
            }
            if (op == asBC_SetV1 || op == asBC_SetV2 || op == asBC_SetV4 || op == asBC_CpyGtoV4 ||
                op == asBC_CpyRtoV4 || op == asBC_RDR1 || op == asBC_RDR2 || op == asBC_RDR4) {
                const short s = ReadBcSWordArg0(ip);
                if (touchedScalars.insert(s).second) {
                    skipPreZeroSlots.insert(s);
                }
            } else if (op == asBC_CpyVtoV4) {
                touchedScalars.insert(ReadBcSWordArg1(ip));
                const short d = ReadBcSWordArg0(ip);
                if (touchedScalars.insert(d).second) {
                    skipPreZeroSlots.insert(d);
                }
            } else if (op == asBC_CpyVtoR4 || op == asBC_PshV4 || op == asBC_IncVi || op == asBC_DecVi ||
                       op == asBC_NEGi || op == asBC_BNOT || op == asBC_NOT || op == asBC_NEGf || op == asBC_iTOf ||
                       op == asBC_fTOi || op == asBC_WRTV1 || op == asBC_WRTV2 || op == asBC_WRTV4) {
                touchedScalars.insert(ReadBcSWordArg0(ip));
            } else if (op == asBC_ADDi || op == asBC_SUBi || op == asBC_MULi || op == asBC_BAND || op == asBC_BOR ||
                       op == asBC_BXOR || op == asBC_BSLL || op == asBC_BSRL || op == asBC_BSRA || op == asBC_ADDf ||
                       op == asBC_SUBf || op == asBC_MULf || op == asBC_DIVf) {
                touchedScalars.insert(ReadBcSWordArg1(ip));
                touchedScalars.insert(ReadBcSWordArg2(ip));
                const short d = ReadBcSWordArg0(ip);
                if (touchedScalars.insert(d).second) {
                    skipPreZeroSlots.insert(d);
                }
            } else if (op == asBC_ADDIi || op == asBC_SUBIi || op == asBC_MULIi || op == asBC_ADDIf ||
                       op == asBC_SUBIf || op == asBC_MULIf) {
                touchedScalars.insert(ReadBcSWordArg1(ip));
                const short d = ReadBcSWordArg0(ip);
                if (touchedScalars.insert(d).second) {
                    skipPreZeroSlots.insert(d);
                }
            } else if (op == asBC_CMPi || op == asBC_CMPu || op == asBC_CMPf) {
                touchedScalars.insert(ReadBcSWordArg0(ip));
                touchedScalars.insert(ReadBcSWordArg1(ip));
            } else if (op == asBC_CMPIi || op == asBC_CMPIu || op == asBC_CMPIf) {
                touchedScalars.insert(ReadBcSWordArg0(ip));
            } else if (op == asBC_CALLSYS && engine != nullptr) {
                const int fid = ReadBcIntArg(ip, 1);
                if (fid >= 0 && static_cast<asUINT>(fid) < engine->scriptFunctions.GetLength()) {
                    const VecOpKind vk = classifyVec(engine->scriptFunctions[fid]);
                    if (vk == VecOpKind::ZeroInit && i > 0 && instOps[i - 1] == asBC_PSF) {
                        const short vs = ReadBcSWordArg0(bc + instOffs[i - 1]);
                        if (touchedVecs.insert(vs).second) {
                            skipPreZeroVecs.insert(vs);
                        }
                    }
                }
            }
        }
        if (paramCount >= 1) {
            skipPreZeroSlots.insert(static_cast<short>(-static_cast<int>(kPtrWords)));
        }
        if (paramCount >= 2) {
            skipPreZeroSlots.insert(static_cast<short>(-static_cast<int>(kPtrWords + 1)));
        }
    }

    std::unordered_map<short, asmjit::x86::Gp> slotRegs;
    auto getSlot = [&](short slot) -> asmjit::x86::Gp {
        auto it = slotRegs.find(slot);
        if (it != slotRegs.end()) {
            return it->second;
        }
        asmjit::x86::Gp g = cc.new_gp32("tg_s");
        if (skipPreZeroSlots.count(slot) == 0) {
            cc.xor_(g, g);
        }
        slotRegs[slot] = g;
        return g;
    };

    struct VecSroa {
        asmjit::x86::Vec x;
        asmjit::x86::Vec y;
        asmjit::x86::Vec z;
    };
    std::unordered_map<short, VecSroa> vecSlots;
    std::unordered_set<short> zeroedVecs;
    auto getVec = [&](short slot) -> VecSroa& {
        auto it = vecSlots.find(slot);
        if (it != vecSlots.end()) {
            return it->second;
        }
        VecSroa vs;
        vs.x = cc.new_xmm_ss("tg_vx");
        vs.y = cc.new_xmm_ss("tg_vy");
        vs.z = cc.new_xmm_ss("tg_vz");
        if (skipPreZeroVecs.count(slot) == 0) {
            cc.xorps(vs.x, vs.x);
            cc.xorps(vs.y, vs.y);
            cc.xorps(vs.z, vs.z);
            zeroedVecs.insert(slot);
        }
        return vecSlots.emplace(slot, vs).first->second;
    };

    // Pre-allocate local slots so values dominate across joins.
    for (asUINT i = 0; i < impl->scriptData->variables.GetLength(); ++i) {
        const asSScriptVariable* v = impl->scriptData->variables[i];
        if (v == nullptr) {
            continue;
        }
        if (v->type.IsObject() && !v->type.IsObjectHandle() && isVec3TypeInfo(v->type.GetTypeInfo())) {
            (void)getVec(static_cast<short>(v->stackOffset));
        } else if (!v->type.IsObjectHandle() && !v->type.IsObject()) {
            (void)getSlot(static_cast<short>(v->stackOffset));
        }
    }
    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        const asDWORD* ip = bc + instOffs[i];
        const asEBCInstr op = instOps[i];
        if (op == asBC_PSF) {
            const short s = ReadBcSWordArg0(ip);
            (void)getVec(s);
        }
    }

    if (paramCount >= 1) {
        const short s0 = static_cast<short>(-static_cast<int>(kPtrWords));
        asmjit::x86::Gp g0 = getSlot(s0);
        cc.mov(g0, arg0Reg);
        if (paramIsBool[0]) {
            cc.and_(g0, asmjit::imm(1u));
        }
    }
    if (paramCount >= 2) {
        const short s1 = static_cast<short>(-static_cast<int>(kPtrWords + 1));
        asmjit::x86::Gp g1 = getSlot(s1);
        cc.mov(g1, arg1Reg);
        if (paramIsBool[1]) {
            cc.and_(g1, asmjit::imm(1u));
        }
    }

    asmjit::x86::Gp vReg = cc.new_gp32("tg_vr");
    cc.xor_(vReg, vReg);
    asmjit::x86::Gp retGp = cc.new_gp32("tg_ret");
    cc.xor_(retGp, retGp);

    enum class PtrKind : std::uint8_t {
        None = 0,
        ThisPtr,
        ThisFieldPtr,
        EvHandle,
        NullPtr,
        LocalPtr,
        LocalVecFieldPtr,
        VarSlot
    };
    struct StackVal {
        PtrKind ptrKind = PtrKind::None;
        std::int32_t off = 0;
        short slot = 0;
        asmjit::x86::Gp gp;
        bool isConst = false;
        std::uint32_t constBits = 0;
    };

    struct FlowState {
        bool hasMutated = false;
        std::unordered_map<std::int32_t, bool> nullChecked;
        std::unordered_map<short, std::int32_t> evAlias;
        std::unordered_set<short> nullSlots;
        std::unordered_map<short, std::pair<std::int32_t, bool>> slotEvNullCmp;
    };

    FlowState cur;
    for (const std::int32_t mOff : evMemberOffs) {
        cur.nullChecked[mOff] = false;
    }

    std::unordered_map<std::size_t, FlowState> targetStates;
    std::unordered_map<std::size_t, asmjit::Label> targetLabels;
    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        if (isTarget[i]) {
            targetLabels[i] = cc.new_label();
        }
    }

    auto mergeEdgeState = [&](std::size_t dstIdx, const FlowState& st) {
        auto it = targetStates.find(dstIdx);
        if (it == targetStates.end()) {
            targetStates[dstIdx] = st;
            return;
        }
        FlowState& dst = it->second;
        dst.hasMutated = dst.hasMutated || st.hasMutated;
        for (auto& kv : dst.nullChecked) {
            auto sit = st.nullChecked.find(kv.first);
            kv.second = kv.second && (sit != st.nullChecked.end() && sit->second);
        }
        for (auto ait = dst.evAlias.begin(); ait != dst.evAlias.end();) {
            auto sit = st.evAlias.find(ait->first);
            if (sit == st.evAlias.end() || sit->second != ait->second) {
                ait = dst.evAlias.erase(ait);
            } else {
                ++ait;
            }
        }
        for (auto nit = dst.nullSlots.begin(); nit != dst.nullSlots.end();) {
            if (st.nullSlots.find(*nit) == st.nullSlots.end()) {
                nit = dst.nullSlots.erase(nit);
            } else {
                ++nit;
            }
        }
        for (auto cit = dst.slotEvNullCmp.begin(); cit != dst.slotEvNullCmp.end();) {
            auto sit = st.slotEvNullCmp.find(cit->first);
            if (sit == st.slotEvNullCmp.end() || sit->second != cit->second) {
                cit = dst.slotEvNullCmp.erase(cit);
            } else {
                ++cit;
            }
        }
    };

    auto ensureEvNonNull = [&](std::int32_t mOff) -> bool {
        auto regIt = evRegs.find(mOff);
        if (regIt == evRegs.end()) {
            return false;
        }
        if (cur.nullChecked[mOff]) {
            return true;
        }
        if (cur.hasMutated) {
            return false;
        }
        cc.test(regIt->second.wrapReg, regIt->second.wrapReg);
        cc.jz(bailLabel);
        cur.nullChecked[mOff] = true;
        return true;
    };

    bool reachable = true;
    bool thisAddrValid = false;
    std::int32_t thisOff = 0;
    bool vRegIsPtr = false;
    PtrKind vRegPtrKind = PtrKind::None;
    std::int32_t vRegOff = 0;
    short vRegSlot = 0;
    bool lastCmpEvNull = false;
    std::int32_t lastCmpEvOff = 0;
    bool lastCmpEvNullInverted = false;
    bool sawRet = false;
    std::vector<StackVal> stack;

    auto invalidateNullCmpSlot = [&](short s) { cur.slotEvNullCmp.erase(s); };

    auto findStackAtWordOff = [&](std::size_t targetWords) -> std::size_t {
        std::size_t acc = 0;
        for (std::size_t k = stack.size(); k > 0; --k) {
            if (acc == targetWords) {
                return k - 1;
            }
            const std::size_t w = (stack[k - 1].ptrKind == PtrKind::None) ? 1u : static_cast<std::size_t>(kPtrWords);
            acc += w;
        }
        return stack.size();
    };

    for (std::size_t i = 0; i < instOffs.size(); ++i) {
        if (isTarget[i]) {
            if (!stack.empty()) {
                return false;
            }
            auto tsIt = targetStates.find(i);
            if (reachable) {
                mergeEdgeState(i, cur);
                tsIt = targetStates.find(i);
            }
            if (tsIt == targetStates.end()) {
                reachable = false;
                continue;
            }
            cur = tsIt->second;
            reachable = true;
            thisAddrValid = false;
            vRegIsPtr = false;
            vRegPtrKind = PtrKind::None;
            lastCmpEvNull = false;
            zeroedVecs.clear();
            cc.bind(targetLabels[i]);
        }
        if (!reachable) {
            continue;
        }

        const asDWORD* ip = bc + instOffs[i];
        const asEBCInstr op = instOps[i];
        const bool wasCmpEvNull = lastCmpEvNull;
        const std::int32_t prevCmpEvOff = lastCmpEvOff;
        const bool prevCmpEvInv = lastCmpEvNullInverted;
        const bool keepCmpEvNull = (op == asBC_JitEntry || op == asBC_SUSPEND || op == asBC_ClrHi || op == asBC_LABEL ||
                                    op == asBC_Block || op == asBC_ObjInfo || op == asBC_VarDecl || op == asBC_LINE ||
                                    op == asBC_OBJTYPE || op == asBC_FREE || op == asBC_PopPtr || op == asBC_ClrVPtr);
        if (!keepCmpEvNull) {
            lastCmpEvNull = false;
        }

        switch (op) {
        case asBC_JitEntry:
        case asBC_SUSPEND:
        case asBC_ClrHi:
        case asBC_LABEL:
        case asBC_Block:
        case asBC_ObjInfo:
        case asBC_VarDecl:
        case asBC_LINE:
        case asBC_OBJTYPE:
            break;
        case asBC_RET:
            if (retIsVoid) {
                cc.xor_(retGp, retGp);
            } else if (retIsBool) {
                cc.mov(retGp, vReg);
                cc.and_(retGp, asmjit::imm(1u));
            } else {
                cc.mov(retGp, vReg);
            }
            cc.jmp(epilogLabel);
            sawRet = true;
            reachable = false;
            stack.clear();
            break;
        case asBC_LoadThisR: {
            const short off = ReadBcSWordArg0(ip);
            if (off < 0 || off + 4 > objSize) {
                return false;
            }
            thisOff = off;
            thisAddrValid = true;
            vRegIsPtr = true;
            vRegPtrKind = PtrKind::ThisFieldPtr;
            vRegOff = off;
            break;
        }
        case asBC_RDR1:
        case asBC_RDR2:
        case asBC_RDR4: {
            const short dst = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dst);
            asmjit::x86::Gp dstGp = getSlot(dst);
            if (thisAddrValid) {
                const int need = (op == asBC_RDR1) ? 1 : (op == asBC_RDR2 ? 2 : 4);
                if (thisOff < 0 || thisOff + need > objSize) {
                    return false;
                }
                if (op == asBC_RDR1) {
                    cc.movzx(dstGp, asmjit::x86::byte_ptr(objReg, thisOff));
                } else if (op == asBC_RDR2) {
                    cc.movzx(dstGp, asmjit::x86::word_ptr(objReg, thisOff));
                } else {
                    cc.mov(dstGp, asmjit::x86::dword_ptr(objReg, thisOff));
                }
            } else if (vRegIsPtr && vRegPtrKind == PtrKind::LocalVecFieldPtr && op == asBC_RDR4) {
                VecSroa& vs = getVec(vRegSlot);
                if (vRegOff == static_cast<std::int32_t>(config.vec3.xOffset)) {
                    cc.movd(dstGp, vs.x);
                } else if (vRegOff == static_cast<std::int32_t>(config.vec3.yOffset)) {
                    cc.movd(dstGp, vs.y);
                } else if (vRegOff == static_cast<std::int32_t>(config.vec3.zOffset)) {
                    cc.movd(dstGp, vs.z);
                } else {
                    return false;
                }
            } else {
                return false;
            }
            break;
        }
        case asBC_WRTV1:
        case asBC_WRTV2:
        case asBC_WRTV4: {
            const short src = ReadBcSWordArg0(ip);
            asmjit::x86::Gp srcGp = getSlot(src);
            if (thisAddrValid) {
                const int need = (op == asBC_WRTV1) ? 1 : (op == asBC_WRTV2 ? 2 : 4);
                if (thisOff < 0 || thisOff + need > objSize) {
                    return false;
                }
                if (op == asBC_WRTV1) {
                    cc.mov(asmjit::x86::byte_ptr(objReg, thisOff), srcGp.r8());
                } else if (op == asBC_WRTV2) {
                    cc.mov(asmjit::x86::word_ptr(objReg, thisOff), srcGp.r16());
                } else {
                    cc.mov(asmjit::x86::dword_ptr(objReg, thisOff), srcGp);
                }
                cur.hasMutated = true;
            } else if (vRegIsPtr && vRegPtrKind == PtrKind::LocalVecFieldPtr && op == asBC_WRTV4) {
                VecSroa& vs = getVec(vRegSlot);
                if (vRegOff == static_cast<std::int32_t>(config.vec3.xOffset)) {
                    cc.movd(vs.x, srcGp);
                } else if (vRegOff == static_cast<std::int32_t>(config.vec3.yOffset)) {
                    cc.movd(vs.y, srcGp);
                } else if (vRegOff == static_cast<std::int32_t>(config.vec3.zOffset)) {
                    cc.movd(vs.z, srcGp);
                } else {
                    return false;
                }
                zeroedVecs.erase(vRegSlot);
            } else {
                return false;
            }
            break;
        }
        case asBC_PshVPtr: {
            const short slot = ReadBcSWordArg0(ip);
            if (slot == 0) {
                StackVal sv;
                sv.ptrKind = PtrKind::ThisPtr;
                sv.slot = 0;
                stack.push_back(sv);
            } else if (auto ait = cur.evAlias.find(slot); ait != cur.evAlias.end()) {
                StackVal sv;
                sv.ptrKind = PtrKind::EvHandle;
                sv.off = ait->second;
                sv.slot = slot;
                stack.push_back(sv);
            } else if (cur.nullSlots.find(slot) != cur.nullSlots.end()) {
                StackVal sv;
                sv.ptrKind = PtrKind::NullPtr;
                sv.slot = slot;
                stack.push_back(sv);
            } else {
                return false;
            }
            break;
        }
        case asBC_ADDSi: {
            if (stack.empty()) {
                return false;
            }
            const std::int32_t d = static_cast<std::int32_t>(ReadBcSWordArg0(ip));
            StackVal& top = stack.back();
            if (top.ptrKind == PtrKind::ThisPtr) {
                top.ptrKind = PtrKind::ThisFieldPtr;
                top.off = d;
            } else if (top.ptrKind == PtrKind::ThisFieldPtr) {
                top.off += d;
            } else if (top.ptrKind == PtrKind::LocalPtr) {
                top.ptrKind = PtrKind::LocalVecFieldPtr;
                top.off = d;
            } else if (top.ptrKind == PtrKind::LocalVecFieldPtr) {
                top.off += d;
            } else {
                return false;
            }
            break;
        }
        case asBC_RDSPtr: {
            if (stack.empty()) {
                return false;
            }
            StackVal& top = stack.back();
            if (top.ptrKind == PtrKind::ThisFieldPtr && evRegs.find(top.off) != evRegs.end()) {
                top.ptrKind = PtrKind::EvHandle;
            } else {
                return false;
            }
            break;
        }
        case asBC_RefCpyV: {
            if (stack.empty()) {
                return false;
            }
            const short dst = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dst);
            const auto* oti = reinterpret_cast<const asITypeInfo*>(ReadBcPtrArg(ip, 1));
            if (!isEntVarsTypeInfo(oti)) {
                return false;
            }
            const StackVal& top = stack.back();
            if (top.ptrKind == PtrKind::EvHandle) {
                cur.evAlias[dst] = top.off;
                cur.nullSlots.erase(dst);
            } else if (top.ptrKind == PtrKind::NullPtr) {
                cur.evAlias.erase(dst);
                cur.nullSlots.insert(dst);
            } else {
                return false;
            }
            break;
        }
        case asBC_FREE: {
            const short slot = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(slot);
            const auto* oti = reinterpret_cast<const asITypeInfo*>(ReadBcPtrArg(ip, 1));
            if (!isEntVarsTypeInfo(oti)) {
                return false;
            }
            cur.evAlias.erase(slot);
            cur.nullSlots.erase(slot);
            break;
        }
        case asBC_ClrVPtr: {
            const short dst = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dst);
            cur.evAlias.erase(dst);
            cur.nullSlots.insert(dst);
            break;
        }
        case asBC_PshNull: {
            StackVal sv;
            sv.ptrKind = PtrKind::NullPtr;
            stack.push_back(sv);
            break;
        }
        case asBC_PopPtr:
            if (stack.empty()) {
                return false;
            }
            stack.pop_back();
            break;
        case asBC_PopRPtr: {
            if (stack.empty()) {
                return false;
            }
            const StackVal top = stack.back();
            stack.pop_back();
            thisAddrValid = (top.ptrKind == PtrKind::ThisFieldPtr);
            thisOff = top.off;
            vRegIsPtr = (top.ptrKind != PtrKind::None);
            vRegPtrKind = top.ptrKind;
            vRegOff = top.off;
            vRegSlot = top.slot;
            break;
        }
        case asBC_PshRPtr: {
            if (!vRegIsPtr) {
                return false;
            }
            StackVal sv;
            sv.ptrKind = vRegPtrKind;
            sv.off = vRegOff;
            sv.slot = vRegSlot;
            stack.push_back(sv);
            break;
        }
        case asBC_ChkNullV: {
            const short s = ReadBcSWordArg0(ip);
            if (auto ait = cur.evAlias.find(s); ait != cur.evAlias.end()) {
                if (!ensureEvNonNull(ait->second)) {
                    return false;
                }
            } else if (cur.nullSlots.find(s) != cur.nullSlots.end()) {
                if (cur.hasMutated) {
                    return false;
                }
                cc.jmp(bailLabel);
            } else {
                return false;
            }
            break;
        }
        case asBC_CHKREF:
        case asBC_ChkNullS: {
            const std::size_t idxFromTop = (op == asBC_CHKREF) ? 0u : static_cast<std::size_t>(ReadBcWordArg0(ip));
            if (idxFromTop >= stack.size()) {
                return false;
            }
            const StackVal& sv = stack[stack.size() - 1 - idxFromTop];
            if (sv.ptrKind == PtrKind::ThisPtr || sv.ptrKind == PtrKind::ThisFieldPtr ||
                sv.ptrKind == PtrKind::LocalPtr || sv.ptrKind == PtrKind::LocalVecFieldPtr) {
                break;
            }
            if (sv.ptrKind == PtrKind::EvHandle) {
                if (!ensureEvNonNull(sv.off)) {
                    return false;
                }
                break;
            }
            if (sv.ptrKind == PtrKind::NullPtr) {
                if (cur.hasMutated) {
                    return false;
                }
                cc.jmp(bailLabel);
                break;
            }
            return false;
        }
        case asBC_CmpPtr: {
            const short a = ReadBcSWordArg0(ip);
            const short b = ReadBcSWordArg1(ip);
            const auto ait = cur.evAlias.find(a);
            const auto bit = cur.evAlias.find(b);
            const bool aNull = (cur.nullSlots.find(a) != cur.nullSlots.end());
            const bool bNull = (cur.nullSlots.find(b) != cur.nullSlots.end());
            if ((ait != cur.evAlias.end() && bNull) || (bit != cur.evAlias.end() && aNull)) {
                const std::int32_t mOff = (ait != cur.evAlias.end()) ? ait->second : bit->second;
                asmjit::x86::Gp wReg = evRegs[mOff].wrapReg;
                // Fuse CmpPtr(ev, null) -> optional TZ/TNZ -> JZ/JNZ/JLowZ/JLowNZ directly into test+jcc.
                if (i + 1 < instOffs.size() && !isTarget[i + 1]) {
                    const asEBCInstr nOp = instOps[i + 1];
                    const bool isT = (nOp == asBC_TZ || nOp == asBC_TNZ);
                    const std::size_t jIdx = isT ? (i + 2) : (i + 1);
                    if ((!isT || (jIdx < instOffs.size() && !isTarget[jIdx])) && jIdx < instOffs.size()) {
                        const asEBCInstr jOp = instOps[jIdx];
                        if (jOp == asBC_JZ || jOp == asBC_JNZ || jOp == asBC_JLowZ || jOp == asBC_JLowNZ) {
                            const bool inv = isT && (nOp == asBC_TZ);
                            const bool isEqJump = (jOp == asBC_JZ || jOp == asBC_JLowZ);
                            const bool jumpWhenNull = inv ? !isEqJump : isEqJump;
                            const asDWORD* jIp = bc + instOffs[jIdx];
                            const int jSz = asBCTypeSize[asBCInfo[jOp].type];
                            const asUINT dstOff =
                                instOffs[jIdx] + static_cast<asUINT>(jSz) + static_cast<asUINT>(ReadBcIntArg(jIp, 1));
                            const std::size_t dstIdx = offToIdx[dstOff];
                            FlowState takenSt = cur;
                            FlowState fallSt = cur;
                            if (jumpWhenNull) {
                                fallSt.nullChecked[mOff] = true;
                            } else {
                                takenSt.nullChecked[mOff] = true;
                            }
                            mergeEdgeState(dstIdx, takenSt);
                            cur = std::move(fallSt);
                            cc.test(wReg, wReg);
                            if (jumpWhenNull) {
                                cc.jz(targetLabels[dstIdx]);
                            } else {
                                cc.jnz(targetLabels[dstIdx]);
                            }
                            thisAddrValid = false;
                            vRegIsPtr = false;
                            i = jIdx;
                            break;
                        }
                    }
                }
                asmjit::x86::Gp tmp = cc.new_gp32("tg_cpn");
                cc.xor_(vReg, vReg);
                cc.test(wReg, wReg);
                cc.mov(tmp, asmjit::imm(aNull ? -1 : 1));
                cc.cmovne(vReg, tmp);
                lastCmpEvNull = true;
                lastCmpEvOff = mOff;
                lastCmpEvNullInverted = false;
            } else if (aNull && bNull) {
                cc.xor_(vReg, vReg);
            } else if (ait != cur.evAlias.end() && bit != cur.evAlias.end()) {
                asmjit::x86::Gp wa = evRegs[ait->second].wrapReg;
                asmjit::x86::Gp wb = evRegs[bit->second].wrapReg;
                asmjit::x86::Gp tmp = cc.new_gp32("tg_cpp");
                cc.xor_(vReg, vReg);
                cc.cmp(wa, wb);
                cc.mov(tmp, asmjit::imm(-1));
                cc.cmovb(vReg, tmp);
                cc.mov(tmp, asmjit::imm(1));
                cc.cmova(vReg, tmp);
            } else {
                return false;
            }
            thisAddrValid = false;
            vRegIsPtr = false;
            break;
        }
        case asBC_PSF:
        case asBC_LDV: {
            const short s = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(s);
            if (op == asBC_PSF) {
                StackVal sv;
                sv.ptrKind = PtrKind::LocalPtr;
                sv.slot = s;
                stack.push_back(sv);
            } else {
                thisAddrValid = false;
                vRegIsPtr = true;
                vRegPtrKind = PtrKind::LocalPtr;
                vRegSlot = s;
                vRegOff = 0;
            }
            break;
        }
        case asBC_VAR: {
            const short s = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(s);
            StackVal sv;
            sv.ptrKind = PtrKind::VarSlot;
            sv.slot = s;
            stack.push_back(sv);
            break;
        }
        case asBC_GETREF: {
            const std::size_t idx = findStackAtWordOff(static_cast<std::size_t>(ReadBcWordArg0(ip)));
            if (idx >= stack.size() || stack[idx].ptrKind != PtrKind::VarSlot) {
                return false;
            }
            stack[idx].ptrKind = PtrKind::LocalPtr;
            stack[idx].off = 0;
            break;
        }
        case asBC_GETOBJREF: {
            const std::size_t idx = findStackAtWordOff(static_cast<std::size_t>(ReadBcWordArg0(ip)));
            if (idx >= stack.size() || stack[idx].ptrKind != PtrKind::VarSlot) {
                return false;
            }
            const short s = stack[idx].slot;
            if (auto ait = cur.evAlias.find(s); ait != cur.evAlias.end()) {
                stack[idx].ptrKind = PtrKind::EvHandle;
                stack[idx].off = ait->second;
            } else if (cur.nullSlots.find(s) != cur.nullSlots.end()) {
                stack[idx].ptrKind = PtrKind::NullPtr;
                stack[idx].off = 0;
            } else {
                return false;
            }
            break;
        }
        case asBC_COPY: {
            const asWORD dwords = ReadBcWordArg0(ip);
            if (stack.size() < 2) {
                return false;
            }
            const StackVal dst = stack.back();
            stack.pop_back();
            const StackVal& src = stack.back();
            if (dwords == 3 && config.vec3.IsValid()) {
                VecSroa tmp;
                if (src.ptrKind == PtrKind::LocalPtr) {
                    tmp = getVec(src.slot);
                } else if (src.ptrKind == PtrKind::ThisFieldPtr) {
                    if (src.off < 0 || src.off + 12 > objSize) {
                        return false;
                    }
                    tmp.x = cc.new_xmm_ss("tg_cx");
                    tmp.y = cc.new_xmm_ss("tg_cy");
                    tmp.z = cc.new_xmm_ss("tg_cz");
                    cc.movss(tmp.x,
                             asmjit::x86::dword_ptr(objReg, src.off + static_cast<std::int32_t>(config.vec3.xOffset)));
                    cc.movss(tmp.y,
                             asmjit::x86::dword_ptr(objReg, src.off + static_cast<std::int32_t>(config.vec3.yOffset)));
                    cc.movss(tmp.z,
                             asmjit::x86::dword_ptr(objReg, src.off + static_cast<std::int32_t>(config.vec3.zOffset)));
                } else {
                    return false;
                }
                if (dst.ptrKind == PtrKind::LocalPtr) {
                    invalidateNullCmpSlot(dst.slot);
                    zeroedVecs.erase(dst.slot);
                    VecSroa& dv = getVec(dst.slot);
                    cc.movss(dv.x, tmp.x);
                    cc.movss(dv.y, tmp.y);
                    cc.movss(dv.z, tmp.z);
                } else if (dst.ptrKind == PtrKind::ThisFieldPtr) {
                    if (dst.off < 0 || dst.off + 12 > objSize) {
                        return false;
                    }
                    cc.movss(asmjit::x86::dword_ptr(objReg, dst.off + static_cast<std::int32_t>(config.vec3.xOffset)),
                             tmp.x);
                    cc.movss(asmjit::x86::dword_ptr(objReg, dst.off + static_cast<std::int32_t>(config.vec3.yOffset)),
                             tmp.y);
                    cc.movss(asmjit::x86::dword_ptr(objReg, dst.off + static_cast<std::int32_t>(config.vec3.zOffset)),
                             tmp.z);
                    cur.hasMutated = true;
                } else {
                    return false;
                }
                break;
            }
            return false;
        }
        case asBC_PshC4: {
            StackVal sv;
            sv.isConst = true;
            sv.constBits = ReadBcDWordArg(ip, 1);
            stack.push_back(sv);
            break;
        }
        case asBC_PshV4: {
            StackVal sv;
            sv.gp = getSlot(ReadBcSWordArg0(ip));
            stack.push_back(sv);
            break;
        }
        case asBC_PshG4: {
            const asPWORD gaddr = ReadBcPtrArg(ip, 1);
            if (gaddr == 0) {
                return false;
            }
            asmjit::x86::Gp gp = cc.new_gp_ptr("tg_gp");
            asmjit::x86::Gp val = cc.new_gp32("tg_gv");
            cc.mov(gp, asmjit::imm(gaddr));
            cc.mov(val, asmjit::x86::dword_ptr(gp));
            StackVal sv;
            sv.gp = val;
            stack.push_back(sv);
            break;
        }
        case asBC_CpyGtoV4: {
            const short dst = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dst);
            const asPWORD gaddr = ReadBcPtrArg(ip, 1);
            if (gaddr == 0) {
                return false;
            }
            asmjit::x86::Gp gp = cc.new_gp_ptr("tg_gp2");
            cc.mov(gp, asmjit::imm(gaddr));
            cc.mov(getSlot(dst), asmjit::x86::dword_ptr(gp));
            break;
        }
        case asBC_SetV1: {
            const short dst = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dst);
            cc.mov(getSlot(dst), asmjit::imm(ReadBcDWordArg(ip, 1) & 0xFFu));
            break;
        }
        case asBC_SetV2: {
            const short dst = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dst);
            cc.mov(getSlot(dst), asmjit::imm(static_cast<std::uint32_t>(ReadBcWordArg1(ip))));
            break;
        }
        case asBC_SetV4: {
            const short dst = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dst);
            cc.mov(getSlot(dst), asmjit::imm(ReadBcDWordArg(ip, 1)));
            break;
        }
        case asBC_CpyVtoV4: {
            const short dst = ReadBcSWordArg0(ip);
            const short src = ReadBcSWordArg1(ip);
            cc.mov(getSlot(dst), getSlot(src));
            if (dst != src) {
                auto cit = cur.slotEvNullCmp.find(src);
                if (cit != cur.slotEvNullCmp.end()) {
                    cur.slotEvNullCmp[dst] = cit->second;
                } else {
                    invalidateNullCmpSlot(dst);
                }
            }
            break;
        }
        case asBC_CpyVtoR4: {
            const short src = ReadBcSWordArg0(ip);
            cc.mov(vReg, getSlot(src));
            thisAddrValid = false;
            vRegIsPtr = false;
            auto cit = cur.slotEvNullCmp.find(src);
            if (cit != cur.slotEvNullCmp.end()) {
                lastCmpEvNull = true;
                lastCmpEvOff = cit->second.first;
                lastCmpEvNullInverted = cit->second.second;
            }
            break;
        }
        case asBC_CpyRtoV4: {
            const short dst = ReadBcSWordArg0(ip);
            cc.mov(getSlot(dst), vReg);
            if (wasCmpEvNull) {
                cur.slotEvNullCmp[dst] = {prevCmpEvOff, prevCmpEvInv};
            } else {
                invalidateNullCmpSlot(dst);
            }
            break;
        }
        case asBC_ADDi:
        case asBC_SUBi:
        case asBC_MULi:
        case asBC_BAND:
        case asBC_BOR:
        case asBC_BXOR:
        case asBC_BSLL:
        case asBC_BSRL:
        case asBC_BSRA: {
            const short dstSlot = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dstSlot);
            asmjit::x86::Gp dst = getSlot(dstSlot);
            asmjit::x86::Gp s1 = getSlot(ReadBcSWordArg1(ip));
            asmjit::x86::Gp s2 = getSlot(ReadBcSWordArg2(ip));
            asmjit::x86::Gp tmp = cc.new_gp32("tg_ib");
            cc.mov(tmp, s1);
            if (op == asBC_ADDi) {
                cc.add(tmp, s2);
            } else if (op == asBC_SUBi) {
                cc.sub(tmp, s2);
            } else if (op == asBC_MULi) {
                cc.imul(tmp, s2);
            } else if (op == asBC_BAND) {
                cc.and_(tmp, s2);
            } else if (op == asBC_BOR) {
                cc.or_(tmp, s2);
            } else if (op == asBC_BXOR) {
                cc.xor_(tmp, s2);
            } else {
                asmjit::x86::Gp sh = cc.new_gp32("tg_sh");
                cc.mov(sh, s2);
                if (op == asBC_BSLL) {
                    cc.shl(tmp, sh.r8());
                } else if (op == asBC_BSRL) {
                    cc.shr(tmp, sh.r8());
                } else {
                    cc.sar(tmp, sh.r8());
                }
            }
            cc.mov(dst, tmp);
            break;
        }
        case asBC_ADDIi:
        case asBC_SUBIi:
        case asBC_MULIi: {
            const short dstSlot = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dstSlot);
            asmjit::x86::Gp dst = getSlot(dstSlot);
            asmjit::x86::Gp s1 = getSlot(ReadBcSWordArg1(ip));
            const int immI = ReadBcIntArg(ip, 2);
            asmjit::x86::Gp tmp = cc.new_gp32("tg_ii");
            cc.mov(tmp, s1);
            if (op == asBC_ADDIi) {
                cc.add(tmp, asmjit::imm(immI));
            } else if (op == asBC_SUBIi) {
                cc.sub(tmp, asmjit::imm(immI));
            } else {
                cc.imul(tmp, asmjit::imm(immI));
            }
            cc.mov(dst, tmp);
            break;
        }
        case asBC_IncVi: {
            const short s = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(s);
            cc.add(getSlot(s), asmjit::imm(1));
            break;
        }
        case asBC_DecVi: {
            const short s = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(s);
            cc.sub(getSlot(s), asmjit::imm(1));
            break;
        }
        case asBC_NEGi: {
            const short s = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(s);
            cc.neg(getSlot(s));
            break;
        }
        case asBC_BNOT: {
            const short s = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(s);
            cc.not_(getSlot(s));
            break;
        }
        case asBC_NOT: {
            const short slot = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(slot);
            asmjit::x86::Gp s = getSlot(slot);
            asmjit::x86::Gp r = cc.new_gp32("tg_not");
            cc.xor_(r, r);
            cc.test(s, s);
            cc.sete(r.r8());
            cc.mov(s, r);
            break;
        }
        case asBC_ADDf:
        case asBC_SUBf:
        case asBC_MULf:
        case asBC_DIVf: {
            const short dstSlot = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dstSlot);
            asmjit::x86::Gp dst = getSlot(dstSlot);
            asmjit::x86::Vec a = cc.new_xmm_ss("tg_fa");
            asmjit::x86::Vec b = cc.new_xmm_ss("tg_fb");
            cc.movd(a, getSlot(ReadBcSWordArg1(ip)));
            cc.movd(b, getSlot(ReadBcSWordArg2(ip)));
            if (op == asBC_ADDf) {
                cc.addss(a, b);
            } else if (op == asBC_SUBf) {
                cc.subss(a, b);
            } else if (op == asBC_MULf) {
                cc.mulss(a, b);
            } else {
                cc.divss(a, b);
            }
            cc.movd(dst, a);
            break;
        }
        case asBC_ADDIf:
        case asBC_SUBIf:
        case asBC_MULIf: {
            const short dstSlot = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(dstSlot);
            asmjit::x86::Gp dst = getSlot(dstSlot);
            asmjit::x86::Vec a = cc.new_xmm_ss("tg_fia");
            cc.movd(a, getSlot(ReadBcSWordArg1(ip)));
            asmjit::x86::Mem c = cc.new_float_const(asmjit::ConstPoolScope::kLocal, ReadBcFloatArg(ip, 2));
            if (op == asBC_ADDIf) {
                cc.addss(a, c);
            } else if (op == asBC_SUBIf) {
                cc.subss(a, c);
            } else {
                cc.mulss(a, c);
            }
            cc.movd(dst, a);
            break;
        }
        case asBC_NEGf: {
            const short s = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(s);
            cc.xor_(getSlot(s), asmjit::imm(0x80000000u));
            break;
        }
        case asBC_iTOf: {
            const short slot = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(slot);
            asmjit::x86::Gp s = getSlot(slot);
            asmjit::x86::Vec f = cc.new_xmm_ss("tg_i2f");
            cc.xorps(f, f);
            cc.cvtsi2ss(f, s);
            cc.movd(s, f);
            break;
        }
        case asBC_fTOi: {
            const short slot = ReadBcSWordArg0(ip);
            invalidateNullCmpSlot(slot);
            asmjit::x86::Gp s = getSlot(slot);
            asmjit::x86::Vec f = cc.new_xmm_ss("tg_f2i");
            cc.movd(f, s);
            cc.cvttss2si(s, f);
            break;
        }
        case asBC_CMPi:
        case asBC_CMPIi:
        case asBC_CMPu:
        case asBC_CMPIu: {
            const bool isSigned = (op == asBC_CMPi || op == asBC_CMPIi);
            const bool isImm = (op == asBC_CMPIi || op == asBC_CMPIu);
            asmjit::x86::Gp a = getSlot(ReadBcSWordArg0(ip));
            asmjit::x86::Gp tmp = cc.new_gp32("tg_ct");
            cc.xor_(vReg, vReg);
            if (isImm) {
                cc.cmp(a, asmjit::imm(ReadBcIntArg(ip, 1)));
            } else {
                cc.cmp(a, getSlot(ReadBcSWordArg1(ip)));
            }
            cc.mov(tmp, asmjit::imm(-1));
            if (isSigned) {
                cc.cmovl(vReg, tmp);
                cc.mov(tmp, asmjit::imm(1));
                cc.cmovg(vReg, tmp);
            } else {
                cc.cmovb(vReg, tmp);
                cc.mov(tmp, asmjit::imm(1));
                cc.cmova(vReg, tmp);
            }
            thisAddrValid = false;
            vRegIsPtr = false;
            break;
        }
        case asBC_CMPf:
        case asBC_CMPIf: {
            asmjit::x86::Vec a = cc.new_xmm_ss("tg_cfa");
            asmjit::x86::Vec b = cc.new_xmm_ss("tg_cfb");
            cc.movd(a, getSlot(ReadBcSWordArg0(ip)));
            if (op == asBC_CMPIf) {
                cc.movss(b, cc.new_float_const(asmjit::ConstPoolScope::kLocal, ReadBcFloatArg(ip, 1)));
            } else {
                cc.movd(b, getSlot(ReadBcSWordArg1(ip)));
            }
            // Fuse single-use float compare + branch directly while preserving NaN ordering (NaN -> vReg=1).
            if (i + 1 < instOffs.size() && !isTarget[i + 1]) {
                const asEBCInstr jOp = instOps[i + 1];
                if (jOp == asBC_JP || jOp == asBC_JNP || jOp == asBC_JS || jOp == asBC_JNS || jOp == asBC_JZ ||
                    jOp == asBC_JNZ) {
                    const asDWORD* jIp = bc + instOffs[i + 1];
                    const int jSz = asBCTypeSize[asBCInfo[jOp].type];
                    const asUINT dstOff =
                        instOffs[i + 1] + static_cast<asUINT>(jSz) + static_cast<asUINT>(ReadBcIntArg(jIp, 1));
                    const std::size_t dstIdx = offToIdx[dstOff];
                    asmjit::Label dstLbl = targetLabels[dstIdx];
                    mergeEdgeState(dstIdx, cur);
                    cc.ucomiss(a, b);
                    if (jOp == asBC_JP) {
                        cc.jp(dstLbl);
                        cc.ja(dstLbl);
                    } else if (jOp == asBC_JNP) {
                        asmjit::Label fallLbl = cc.new_label();
                        cc.jp(fallLbl);
                        cc.jbe(dstLbl);
                        cc.bind(fallLbl);
                    } else if (jOp == asBC_JS) {
                        asmjit::Label fallLbl = cc.new_label();
                        cc.jp(fallLbl);
                        cc.jb(dstLbl);
                        cc.bind(fallLbl);
                    } else if (jOp == asBC_JNS) {
                        cc.jp(dstLbl);
                        cc.jae(dstLbl);
                    } else if (jOp == asBC_JZ) {
                        asmjit::Label fallLbl = cc.new_label();
                        cc.jp(fallLbl);
                        cc.je(dstLbl);
                        cc.bind(fallLbl);
                    } else {
                        cc.jp(dstLbl);
                        cc.jne(dstLbl);
                    }
                    thisAddrValid = false;
                    vRegIsPtr = false;
                    ++i;
                    break;
                }
            }
            asmjit::x86::Gp tmp = cc.new_gp32("tg_cft");
            asmjit::Label done = cc.new_label();
            cc.mov(vReg, asmjit::imm(1));
            cc.ucomiss(a, b);
            cc.jp(done);
            cc.ja(done);
            cc.mov(tmp, asmjit::imm(0));
            cc.cmove(vReg, tmp);
            cc.mov(tmp, asmjit::imm(-1));
            cc.cmovb(vReg, tmp);
            cc.bind(done);
            thisAddrValid = false;
            vRegIsPtr = false;
            break;
        }
        case asBC_TZ:
        case asBC_TNZ:
        case asBC_TS:
        case asBC_TNS:
        case asBC_TP:
        case asBC_TNP: {
            asmjit::x86::Gp r = cc.new_gp32("tg_tr");
            cc.xor_(r, r);
            cc.test(vReg, vReg);
            if (op == asBC_TZ) {
                cc.sete(r.r8());
            } else if (op == asBC_TNZ) {
                cc.setne(r.r8());
            } else if (op == asBC_TS) {
                cc.sets(r.r8());
            } else if (op == asBC_TNS) {
                cc.setns(r.r8());
            } else if (op == asBC_TP) {
                cc.setg(r.r8());
            } else {
                cc.setle(r.r8());
            }
            cc.mov(vReg, r);
            thisAddrValid = false;
            vRegIsPtr = false;
            if (wasCmpEvNull && (op == asBC_TZ || op == asBC_TNZ)) {
                lastCmpEvNull = true;
                lastCmpEvOff = prevCmpEvOff;
                lastCmpEvNullInverted = (op == asBC_TZ) ? !prevCmpEvInv : prevCmpEvInv;
            }
            break;
        }
        case asBC_JMP:
        case asBC_JZ:
        case asBC_JNZ:
        case asBC_JS:
        case asBC_JNS:
        case asBC_JP:
        case asBC_JNP:
        case asBC_JLowZ:
        case asBC_JLowNZ: {
            if (!stack.empty()) {
                return false;
            }
            const int sz = asBCTypeSize[asBCInfo[op].type];
            const int rel = ReadBcIntArg(ip, 1);
            const asUINT dstOff = instOffs[i] + static_cast<asUINT>(sz) + static_cast<asUINT>(rel);
            const std::size_t dstIdx = offToIdx[dstOff];
            asmjit::Label dstLbl = targetLabels[dstIdx];
            if (op == asBC_JMP) {
                mergeEdgeState(dstIdx, cur);
                cc.jmp(dstLbl);
                reachable = false;
            } else {
                FlowState takenSt = cur;
                FlowState fallSt = cur;
                if (wasCmpEvNull && (op == asBC_JZ || op == asBC_JNZ || op == asBC_JLowZ || op == asBC_JLowNZ)) {
                    const bool isEqJump = (op == asBC_JZ || op == asBC_JLowZ);
                    const bool jumpWhenNull = prevCmpEvInv ? !isEqJump : isEqJump;
                    if (jumpWhenNull) {
                        fallSt.nullChecked[prevCmpEvOff] = true;
                    } else {
                        takenSt.nullChecked[prevCmpEvOff] = true;
                    }
                }
                mergeEdgeState(dstIdx, takenSt);
                cur = std::move(fallSt);
                if (op == asBC_JLowZ || op == asBC_JLowNZ) {
                    cc.test(vReg.r8(), vReg.r8());
                    if (op == asBC_JLowZ) {
                        cc.jz(dstLbl);
                    } else {
                        cc.jnz(dstLbl);
                    }
                } else {
                    cc.test(vReg, vReg);
                    if (op == asBC_JZ) {
                        cc.jz(dstLbl);
                    } else if (op == asBC_JNZ) {
                        cc.jnz(dstLbl);
                    } else if (op == asBC_JS) {
                        cc.js(dstLbl);
                    } else if (op == asBC_JNS) {
                        cc.jns(dstLbl);
                    } else if (op == asBC_JP) {
                        cc.jg(dstLbl);
                    } else {
                        cc.jle(dstLbl);
                    }
                }
            }
            break;
        }
        case asBC_CALLSYS: {
            if (engine == nullptr) {
                return false;
            }
            const int fid = ReadBcIntArg(ip, 1);
            if (fid < 0 || static_cast<asUINT>(fid) >= engine->scriptFunctions.GetLength()) {
                return false;
            }
            asCScriptFunction* cf = engine->scriptFunctions[fid];
            const EvCallInfo ev = classifyEv(cf);
            if (ev.kind != EvOpKind::None) {
                if (ev.kind == EvOpKind::VecGet && stack.size() >= 2) {
                    const StackVal wrap = stack.back();
                    stack.pop_back();
                    const StackVal ret = stack.back();
                    stack.pop_back();
                    if (wrap.ptrKind != PtrKind::EvHandle || ret.ptrKind != PtrKind::LocalPtr) {
                        return false;
                    }
                    if (!ensureEvNonNull(wrap.off)) {
                        return false;
                    }
                    zeroedVecs.erase(ret.slot);
                    asmjit::x86::Gp raw = evRegs[wrap.off].rawReg;
                    VecSroa& dv = getVec(ret.slot);
                    const std::int32_t baseOff = static_cast<std::int32_t>(ev.rawOffset);
                    cc.movss(dv.x,
                             asmjit::x86::dword_ptr(raw, baseOff + static_cast<std::int32_t>(config.vec3.xOffset)));
                    cc.movss(dv.y,
                             asmjit::x86::dword_ptr(raw, baseOff + static_cast<std::int32_t>(config.vec3.yOffset)));
                    cc.movss(dv.z,
                             asmjit::x86::dword_ptr(raw, baseOff + static_cast<std::int32_t>(config.vec3.zOffset)));
                    break;
                }
                if (ev.kind == EvOpKind::VecSet && stack.size() >= 2) {
                    const StackVal wrap = stack.back();
                    stack.pop_back();
                    const StackVal src = stack.back();
                    stack.pop_back();
                    if (wrap.ptrKind != PtrKind::EvHandle || src.ptrKind != PtrKind::LocalPtr) {
                        return false;
                    }
                    if (!ensureEvNonNull(wrap.off)) {
                        return false;
                    }
                    asmjit::x86::Gp raw = evRegs[wrap.off].rawReg;
                    VecSroa& sv = getVec(src.slot);
                    const std::int32_t baseOff = static_cast<std::int32_t>(ev.rawOffset);
                    cc.movss(asmjit::x86::dword_ptr(raw, baseOff + static_cast<std::int32_t>(config.vec3.xOffset)),
                             sv.x);
                    cc.movss(asmjit::x86::dword_ptr(raw, baseOff + static_cast<std::int32_t>(config.vec3.yOffset)),
                             sv.y);
                    cc.movss(asmjit::x86::dword_ptr(raw, baseOff + static_cast<std::int32_t>(config.vec3.zOffset)),
                             sv.z);
                    cur.hasMutated = true;
                    break;
                }
                if ((ev.kind == EvOpKind::FloatGet || ev.kind == EvOpKind::IntGet) && !stack.empty()) {
                    const StackVal wrap = stack.back();
                    stack.pop_back();
                    if (wrap.ptrKind != PtrKind::EvHandle) {
                        return false;
                    }
                    if (!ensureEvNonNull(wrap.off)) {
                        return false;
                    }
                    asmjit::x86::Gp raw = evRegs[wrap.off].rawReg;
                    cc.mov(vReg, asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)));
                    thisAddrValid = false;
                    vRegIsPtr = false;
                    break;
                }
                if ((ev.kind == EvOpKind::FloatSet || ev.kind == EvOpKind::IntSet) && stack.size() >= 2) {
                    const StackVal wrap = stack.back();
                    stack.pop_back();
                    const StackVal val = stack.back();
                    stack.pop_back();
                    if (wrap.ptrKind != PtrKind::EvHandle || val.ptrKind != PtrKind::None) {
                        return false;
                    }
                    if (!ensureEvNonNull(wrap.off)) {
                        return false;
                    }
                    asmjit::x86::Gp raw = evRegs[wrap.off].rawReg;
                    if (val.isConst) {
                        cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)),
                               asmjit::imm(val.constBits));
                    } else {
                        cc.mov(asmjit::x86::dword_ptr(raw, static_cast<std::int32_t>(ev.rawOffset)), val.gp);
                    }
                    cur.hasMutated = true;
                    break;
                }
                return false;
            }

            const VecOpKind vk = classifyVec(cf);
            if (vk != VecOpKind::None) {
                if (vk == VecOpKind::ZeroInit && !stack.empty()) {
                    const StackVal p = stack.back();
                    stack.pop_back();
                    if (p.ptrKind != PtrKind::LocalPtr) {
                        return false;
                    }
                    if (zeroedVecs.insert(p.slot).second) {
                        VecSroa& dv = getVec(p.slot);
                        cc.xorps(dv.x, dv.x);
                        cc.xorps(dv.y, dv.y);
                        cc.xorps(dv.z, dv.z);
                    }
                    break;
                }
                if (vk == VecOpKind::InitXYZ && stack.size() >= 4) {
                    const StackVal p = stack.back();
                    stack.pop_back();
                    const StackVal sx = stack.back();
                    stack.pop_back();
                    const StackVal sy = stack.back();
                    stack.pop_back();
                    const StackVal sz = stack.back();
                    stack.pop_back();
                    if (p.ptrKind != PtrKind::LocalPtr || sx.ptrKind != PtrKind::None || sy.ptrKind != PtrKind::None ||
                        sz.ptrKind != PtrKind::None) {
                        return false;
                    }
                    zeroedVecs.erase(p.slot);
                    VecSroa& dv = getVec(p.slot);
                    auto loadF = [&](asmjit::x86::Vec& dst, const StackVal& sv) {
                        if (sv.isConst) {
                            float fv = 0.0f;
                            std::memcpy(&fv, &sv.constBits, sizeof(fv));
                            cc.movss(dst, cc.new_float_const(asmjit::ConstPoolScope::kLocal, fv));
                        } else {
                            cc.movd(dst, sv.gp);
                        }
                    };
                    loadF(dv.x, sx);
                    loadF(dv.y, sy);
                    loadF(dv.z, sz);
                    break;
                }
                if ((vk == VecOpKind::Add || vk == VecOpKind::Sub) && stack.size() >= 3) {
                    const StackVal a = stack.back();
                    stack.pop_back();
                    const StackVal r = stack.back();
                    stack.pop_back();
                    const StackVal b = stack.back();
                    stack.pop_back();
                    if (a.ptrKind != PtrKind::LocalPtr || r.ptrKind != PtrKind::LocalPtr ||
                        b.ptrKind != PtrKind::LocalPtr) {
                        return false;
                    }
                    VecSroa& av = getVec(a.slot);
                    VecSroa& bv = getVec(b.slot);
                    zeroedVecs.erase(r.slot);
                    VecSroa& rv = getVec(r.slot);
                    asmjit::x86::Vec tx = cc.new_xmm_ss("tg_vax");
                    asmjit::x86::Vec ty = cc.new_xmm_ss("tg_vay");
                    asmjit::x86::Vec tz = cc.new_xmm_ss("tg_vaz");
                    cc.movss(tx, av.x);
                    cc.movss(ty, av.y);
                    cc.movss(tz, av.z);
                    if (vk == VecOpKind::Add) {
                        cc.addss(tx, bv.x);
                        cc.addss(ty, bv.y);
                        cc.addss(tz, bv.z);
                    } else {
                        cc.subss(tx, bv.x);
                        cc.subss(ty, bv.y);
                        cc.subss(tz, bv.z);
                    }
                    cc.movss(rv.x, tx);
                    cc.movss(rv.y, ty);
                    cc.movss(rv.z, tz);
                    break;
                }
                if ((vk == VecOpKind::Mul || vk == VecOpKind::MulR || vk == VecOpKind::Div) && stack.size() >= 3) {
                    const StackVal a = stack.back();
                    stack.pop_back();
                    const StackVal r = stack.back();
                    stack.pop_back();
                    const StackVal s = stack.back();
                    stack.pop_back();
                    if (a.ptrKind != PtrKind::LocalPtr || r.ptrKind != PtrKind::LocalPtr ||
                        s.ptrKind != PtrKind::None) {
                        return false;
                    }
                    VecSroa& av = getVec(a.slot);
                    zeroedVecs.erase(r.slot);
                    VecSroa& rv = getVec(r.slot);
                    asmjit::x86::Vec sc = cc.new_xmm_ss("tg_vsc");
                    if (s.isConst) {
                        float fv = 0.0f;
                        std::memcpy(&fv, &s.constBits, sizeof(fv));
                        cc.movss(sc, cc.new_float_const(asmjit::ConstPoolScope::kLocal, fv));
                    } else {
                        cc.movd(sc, s.gp);
                    }
                    asmjit::x86::Vec tx = cc.new_xmm_ss("tg_vmx");
                    asmjit::x86::Vec ty = cc.new_xmm_ss("tg_vmy");
                    asmjit::x86::Vec tz = cc.new_xmm_ss("tg_vmz");
                    cc.movss(tx, av.x);
                    cc.movss(ty, av.y);
                    cc.movss(tz, av.z);
                    if (vk == VecOpKind::Div) {
                        cc.divss(tx, sc);
                        cc.divss(ty, sc);
                        cc.divss(tz, sc);
                    } else {
                        cc.mulss(tx, sc);
                        cc.mulss(ty, sc);
                        cc.mulss(tz, sc);
                    }
                    cc.movss(rv.x, tx);
                    cc.movss(rv.y, ty);
                    cc.movss(rv.z, tz);
                    break;
                }
                if (vk == VecOpKind::Neg && stack.size() >= 2) {
                    const StackVal a = stack.back();
                    stack.pop_back();
                    const StackVal r = stack.back();
                    stack.pop_back();
                    if (a.ptrKind != PtrKind::LocalPtr || r.ptrKind != PtrKind::LocalPtr) {
                        return false;
                    }
                    VecSroa& av = getVec(a.slot);
                    zeroedVecs.erase(r.slot);
                    VecSroa& rv = getVec(r.slot);
                    asmjit::x86::Vec sgn = cc.new_xmm_ss("tg_nsgn");
                    asmjit::x86::Gp bits = cc.new_gp32("tg_nb");
                    cc.mov(bits, asmjit::imm(0x80000000u));
                    cc.movd(sgn, bits);
                    asmjit::x86::Vec tx = cc.new_xmm_ss("tg_nx");
                    asmjit::x86::Vec ty = cc.new_xmm_ss("tg_ny");
                    asmjit::x86::Vec tz = cc.new_xmm_ss("tg_nz");
                    cc.movss(tx, av.x);
                    cc.movss(ty, av.y);
                    cc.movss(tz, av.z);
                    cc.xorps(tx, sgn);
                    cc.xorps(ty, sgn);
                    cc.xorps(tz, sgn);
                    cc.movss(rv.x, tx);
                    cc.movss(rv.y, ty);
                    cc.movss(rv.z, tz);
                    break;
                }
                if ((vk == VecOpKind::Length || vk == VecOpKind::Length2D) && !stack.empty()) {
                    const StackVal a = stack.back();
                    stack.pop_back();
                    if (a.ptrKind != PtrKind::LocalPtr) {
                        return false;
                    }
                    VecSroa& av = getVec(a.slot);
                    asmjit::x86::Vec rx = cc.new_xmm_ss("tg_lx");
                    asmjit::x86::Vec ry = cc.new_xmm_ss("tg_ly");
                    cc.movss(rx, av.x);
                    cc.mulss(rx, rx);
                    cc.movss(ry, av.y);
                    cc.mulss(ry, ry);
                    cc.addss(rx, ry);
                    if (vk == VecOpKind::Length) {
                        asmjit::x86::Vec rz = cc.new_xmm_ss("tg_lz");
                        cc.movss(rz, av.z);
                        cc.mulss(rz, rz);
                        cc.addss(rx, rz);
                    }
                    cc.sqrtss(rx, rx);
                    cc.movd(vReg, rx);
                    thisAddrValid = false;
                    vRegIsPtr = false;
                    break;
                }
                if (vk == VecOpKind::Dot && stack.size() >= 2) {
                    const StackVal a = stack.back();
                    stack.pop_back();
                    const StackVal b = stack.back();
                    stack.pop_back();
                    if (a.ptrKind != PtrKind::LocalPtr || b.ptrKind != PtrKind::LocalPtr) {
                        return false;
                    }
                    VecSroa& av = getVec(a.slot);
                    VecSroa& bv = getVec(b.slot);
                    asmjit::x86::Vec rx = cc.new_xmm_ss("tg_dx");
                    asmjit::x86::Vec ry = cc.new_xmm_ss("tg_dy");
                    asmjit::x86::Vec rz = cc.new_xmm_ss("tg_dz");
                    cc.movss(rx, av.x);
                    cc.mulss(rx, bv.x);
                    cc.movss(ry, av.y);
                    cc.mulss(ry, bv.y);
                    cc.addss(rx, ry);
                    cc.movss(rz, av.z);
                    cc.mulss(rz, bv.z);
                    cc.addss(rx, rz);
                    cc.movd(vReg, rx);
                    thisAddrValid = false;
                    vRegIsPtr = false;
                    break;
                }
                if (vk == VecOpKind::Eq && stack.size() >= 2) {
                    const StackVal a = stack.back();
                    stack.pop_back();
                    const StackVal b = stack.back();
                    stack.pop_back();
                    if (a.ptrKind != PtrKind::LocalPtr || b.ptrKind != PtrKind::LocalPtr) {
                        return false;
                    }
                    VecSroa& av = getVec(a.slot);
                    VecSroa& bv = getVec(b.slot);
                    asmjit::x86::Gp eq = cc.new_gp32("tg_eq");
                    asmjit::x86::Gp t1 = cc.new_gp32("tg_eq1");
                    asmjit::x86::Gp t2 = cc.new_gp32("tg_eq2");
                    cc.ucomiss(av.x, bv.x);
                    cc.setnp(eq.r8());
                    cc.sete(t1.r8());
                    cc.and_(eq.r8(), t1.r8());
                    cc.ucomiss(av.y, bv.y);
                    cc.setnp(t1.r8());
                    cc.sete(t2.r8());
                    cc.and_(t1.r8(), t2.r8());
                    cc.and_(eq.r8(), t1.r8());
                    cc.ucomiss(av.z, bv.z);
                    cc.setnp(t1.r8());
                    cc.sete(t2.r8());
                    cc.and_(t1.r8(), t2.r8());
                    cc.and_(eq.r8(), t1.r8());
                    cc.movzx(vReg, eq.r8());
                    thisAddrValid = false;
                    vRegIsPtr = false;
                    break;
                }
                return false;
            }

            if (!config.thinAllowCalls) {
                return false;
            }
            asmjit::CallConvId ccId = asmjit::CallConvId::kCDecl;
            bool hasRet = false;
            bool retFloat = false;
            std::vector<bool> argFloat;
            if (!thin_detail::IsThinScalarSysCall(cf, config, ccId, hasRet, retFloat, argFloat)) {
                return false;
            }
            if (stack.size() < argFloat.size()) {
                return false;
            }
            for (std::size_t a = 0; a < argFloat.size(); ++a) {
                if (stack[stack.size() - 1 - a].ptrKind != PtrKind::None) {
                    return false;
                }
            }
            asPWORD fnAddr = 0;
            std::memcpy(&fnAddr, &cf->sysFuncIntf->func, sizeof(fnAddr));
            if (fnAddr == 0) {
                return false;
            }
            asmjit::FuncSignature sig(ccId);
            sig.set_ret(!hasRet ? asmjit::TypeId::kVoid
                                : (retFloat ? asmjit::TypeId::kFloat32 : asmjit::TypeId::kInt32));
            for (bool isF : argFloat) {
                sig.add_arg(isF ? asmjit::TypeId::kFloat32 : asmjit::TypeId::kInt32);
            }
            std::vector<asmjit::Reg> argRegs;
            argRegs.reserve(argFloat.size());
            for (std::size_t a = 0; a < argFloat.size(); ++a) {
                const StackVal sv = stack.back();
                stack.pop_back();
                if (argFloat[a]) {
                    asmjit::x86::Vec av = cc.new_xmm_ss("tg_af");
                    if (sv.isConst) {
                        float fv = 0.0f;
                        std::memcpy(&fv, &sv.constBits, sizeof(fv));
                        cc.movss(av, cc.new_float_const(asmjit::ConstPoolScope::kLocal, fv));
                    } else {
                        cc.movd(av, sv.gp);
                    }
                    argRegs.push_back(av);
                } else {
                    asmjit::x86::Gp ag = cc.new_gp32("tg_ai");
                    if (sv.isConst) {
                        cc.mov(ag, asmjit::imm(sv.constBits));
                    } else {
                        ag = sv.gp;
                    }
                    argRegs.push_back(ag);
                }
            }
            asmjit::InvokeNode* call = nullptr;
            cc.invoke(asmjit::Out(call), asmjit::imm(fnAddr), sig);
            for (std::size_t a = 0; a < argRegs.size(); ++a) {
                call->set_arg(static_cast<std::uint32_t>(a), argRegs[a]);
            }
            const auto effIt = config.nativeEffectFlags.find(cf->id);
            if (effIt == config.nativeEffectFlags.end() || (effIt->second & NativeEffectFlags::kNoMemoryWrites) == 0u) {
                cur.hasMutated = true;
            }
            if (hasRet) {
                if (retFloat) {
                    asmjit::x86::Vec rx = cc.new_xmm_ss("tg_rf");
                    call->set_ret(0, rx);
                    cc.movd(vReg, rx);
                } else {
                    call->set_ret(0, vReg);
                }
                thisAddrValid = false;
                vRegIsPtr = false;
            }
            break;
        }
        default:
            return false;
        }
    }
    if (!sawRet) {
        return false;
    }
    cc.bind(epilogLabel);
    if (!retIsVoid) {
        asmjit::Label skipStore = cc.new_label();
        cc.test(outRetPtr, outRetPtr);
        cc.jz(skipStore);
        cc.mov(asmjit::x86::dword_ptr(outRetPtr), retGp);
        cc.bind(skipStore);
    }
    asmjit::x86::Gp okRet = cc.new_gp32("tg_ok");
    cc.xor_(okRet, okRet);
    cc.ret(okRet);

    cc.bind(bailLabel);
    asmjit::x86::Gp bailRet = cc.new_gp32("tg_bail");
    cc.mov(bailRet, asmjit::imm(1u));
    cc.ret(bailRet);

    cc.end_func();
    return true;
}

} // namespace hl::scripting::jit
