#pragma once

#include <cstdint>

#include <angelscript.h>

#include "scripting/jit/JitConfig.h"

class asCScriptFunction;

namespace hl::scripting::jit {

constexpr bool IsTier2RareVmBailOpcode(asEBCInstr op) noexcept {
    switch (op) {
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
    case asBC_POWu64:
        return true;
    default:
        return false;
    }
}

void SetPollStepsCallback(PollStepsCallback cb) noexcept;
PollStepsCallback GetPollStepsCallback() noexcept;

struct JitInlineCacheSlot {
    static constexpr std::size_t kPicWays = 4;
    void* cachedType[kPicWays] = {};
    asCScriptFunction* cachedFunc[kPicWays] = {};
    asJITFunction cachedJit[kPicWays] = {};
    asDWORD cachedVarSpace[kPicWays] = {};
    asDWORD cachedStackNeed[kPicWays] = {};
    asDWORD* cachedBc[kPicWays] = {};
    std::uint32_t hitCount[kPicWays] = {};
    int cachedBoundId = -1;
    std::uint8_t nextVictim = 0;
};

extern "C" {

asDWORD JitPollSuspendSteps(asSVMRegisters* regs, asDWORD steps, asDWORD* nextIp);
asDWORD JitHandleSuspend(asSVMRegisters* regs, asDWORD* curIp, asDWORD* nextIp);

asDWORD JitCallSysFunc(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId);
asDWORD JitCallScriptFunc(asSVMRegisters* regs, asDWORD* nextIp, asDWORD funcId);
asDWORD JitCallIntfMethod(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId);
asDWORD JitCallBoundFunc(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId);
asDWORD JitCallThiscall1(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId);
asDWORD JitResolvePicIntf(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId, asPWORD slotPtr);
asDWORD JitResolvePicBound(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId, asPWORD slotPtr);

asDWORD JitRet(asSVMRegisters* regs, asDWORD* curIp, asDWORD argWords);

void JitReleaseObject(asSVMRegisters* regs, void* obj, asPWORD objTypePtr);
asDWORD JitExecRefCpy(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr);
asDWORD JitExecRefCpyV(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr, short varOffset);

asDWORD JitChkRef(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitChkNullV(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitChkNullS(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitDivZero(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitDivOverflow(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitArrayOutOfBounds(asSVMRegisters* regs, asDWORD* curIp);

asDWORD JitModF(float a, float b, float* out);
asDWORD JitModD(double a, double b, double* out);

asDWORD JitTriggerTier2Osr(asSVMRegisters* regs, asPWORD slotPtr, asPWORD targetJitArg);

} // extern "C"

} // namespace hl::scripting::jit
