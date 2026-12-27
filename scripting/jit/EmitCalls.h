#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <angelscript.h>
#include <asmjit/x86.h>

#include "scripting/jit/JitConfig.h"

class asCScriptFunction;

namespace hl::scripting::jit {

enum class DirectArgKind : std::uint8_t { I32 = 0, U32, I64, U64, F32, F64, Ptr };

enum class DirectRetKind : std::uint8_t { Void = 0, Bool, I8, U8, I16, U16, I32, U32, I64, U64, F32, F64, Ref, Handle };

struct DirectNativePlan {
    asmjit::CallConvId ccId = asmjit::CallConvId::kCDecl;
    bool hasObj = false;
    bool objFirst = false;
    DirectRetKind retKind = DirectRetKind::Void;
    std::vector<DirectArgKind> argKinds;
    std::vector<int> argByteOffsets;
    int totalArgBytes = 0;
    asPWORD funcPtr = 0;
    void* retTypeInfo = nullptr;
    void* calleeFunc = nullptr;
};

struct DirectNativeLoadedArg {
    DirectArgKind kind = DirectArgKind::I32;
    asmjit::x86::Gp gp;
    asmjit::x86::Vec vec;
};

bool AnalyzeDirectNativeCall(asCScriptFunction* callee, const JitConfig& config, DirectNativePlan& outPlan);

bool CanOmitDirectNativeVmSync(const DirectNativePlan& plan, const JitConfig& config) noexcept;

bool EmitDirectNativeInvokeAndRet(asmjit::x86::Compiler& cc, const DirectNativePlan& plan,
                                  const asmjit::x86::Gp& regsPtr, const asmjit::x86::Gp& objReg,
                                  const std::vector<DirectNativeLoadedArg>& loaded, const asDWORD* ip,
                                  const asDWORD* nextIp, const JitConfig& config, const asmjit::Label& exitLabel,
                                  bool* outUsedExitLabel = nullptr, const asmjit::x86::Gp* spPtrOpt = nullptr,
                                  const asmjit::x86::Gp* fpPtrOpt = nullptr);

} // namespace hl::scripting::jit
