#pragma once

#include <cstdint>

#include <angelscript.h>

#include "scripting/jit/JitConfig.h"

class asCScriptFunction;

namespace hl::scripting::jit {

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
asDWORD JitCallFuncPtr(asSVMRegisters* regs, asDWORD* curIp, asDWORD* nextIp);
asDWORD JitCallThiscall1(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId);
asDWORD JitResolvePicIntf(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId, asPWORD slotPtr);
asDWORD JitResolvePicBound(asSVMRegisters* regs, asDWORD* curIp, asDWORD funcId, asPWORD slotPtr);

asDWORD JitRet(asSVMRegisters* regs, asDWORD* curIp, asDWORD argWords);

asDWORD JitAlloc(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr, asDWORD ctorFuncId);
asDWORD JitFree(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr, short varOffset);
void JitReleaseObject(asSVMRegisters* regs, void* obj, asPWORD objTypePtr);
asDWORD JitExecRefCpy(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr);
asDWORD JitExecRefCpyV(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr, short varOffset);
asDWORD JitRefCpy(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr);
asDWORD JitRefCpyV(asSVMRegisters* regs, asDWORD* curIp, asPWORD objTypePtr, short varOffset);
asDWORD JitCast(asSVMRegisters* regs, asDWORD* curIp, asDWORD typeId);

asDWORD JitChkRef(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitChkNullV(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitChkNullS(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitDivZero(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitArrayOutOfBounds(asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitBadFuncPtr(asSVMRegisters* regs, asDWORD* curIp);

asDWORD JitGetObj(asSVMRegisters* regs, asDWORD* curIp, asDWORD stackOffset);
asDWORD JitGetObjRef(asSVMRegisters* regs, asDWORD* curIp, asDWORD stackOffset);
asDWORD JitGetRef(asSVMRegisters* regs, asDWORD* curIp, asDWORD stackOffset);
asDWORD JitStoreObj(asSVMRegisters* regs, asDWORD* curIp, short varOffset);
asDWORD JitLoadObj(asSVMRegisters* regs, asDWORD* curIp, short varOffset);
asDWORD JitLdGRdR4(asSVMRegisters* regs, asDWORD* curIp, asPWORD globalPtr);

asDWORD JitModF(float a, float b, float* out);
asDWORD JitModD(double a, double b, double* out);
asDWORD JitPowI(asDWORD a, asDWORD b, asSVMRegisters* regs, asDWORD* curIp);
asDWORD JitPowU(asDWORD a, asDWORD b, asSVMRegisters* regs, asDWORD* curIp);
asQWORD JitPowI64(asQWORD a, asQWORD b, asSVMRegisters* regs, asDWORD* curIp);
asQWORD JitPowU64(asQWORD a, asQWORD b, asSVMRegisters* regs, asDWORD* curIp);
float JitPowF(float a, float b);
double JitPowD(double a, double b);

asDWORD JitTriggerTier2Osr(asSVMRegisters* regs, asPWORD slotPtr, asPWORD targetJitArg);

// Safe C++ exception boundary wrappers for direct native calls.
asDWORD JitDirectCdecl0(asSVMRegisters* regs, asDWORD* curIp, asPWORD fnPtr);
asDWORD JitDirectCdecl1Int(asSVMRegisters* regs, asDWORD* curIp, asPWORD fnPtr, asDWORD a0);
asDWORD JitDirectCdecl2Int(asSVMRegisters* regs, asDWORD* curIp, asPWORD fnPtr, asDWORD a0, asDWORD a1);
asDWORD JitDirectCdecl1Float(asSVMRegisters* regs, asDWORD* curIp, asPWORD fnPtr, float a0);
asDWORD JitDirectCdecl2Float(asSVMRegisters* regs, asDWORD* curIp, asPWORD fnPtr, float a0, float a1);
asDWORD JitDirectCdecl1Ptr(asSVMRegisters* regs, asDWORD* curIp, asPWORD fnPtr, void* a0);
asDWORD JitDirectCdeclPtrInt(asSVMRegisters* regs, asDWORD* curIp, asPWORD fnPtr, void* a0, asDWORD a1);

} // extern "C"

} // namespace hl::scripting::jit
