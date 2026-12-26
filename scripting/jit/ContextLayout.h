#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <angelscript.h>
#include <as_config.h>

#include <as_callfunc.h>
#include <as_context.h>
#include <as_module.h>
#include <as_scriptengine.h>
#include <as_scriptfunction.h>
#include <as_scriptobject.h>

namespace hl::scripting::jit {

inline constexpr std::size_t kRegProgramPointer = offsetof(asSVMRegisters, programPointer);
inline constexpr std::size_t kRegStackFramePointer = offsetof(asSVMRegisters, stackFramePointer);
inline constexpr std::size_t kRegStackPointer = offsetof(asSVMRegisters, stackPointer);
inline constexpr std::size_t kRegValueRegister = offsetof(asSVMRegisters, valueRegister);
inline constexpr std::size_t kRegObjectRegister = offsetof(asSVMRegisters, objectRegister);
inline constexpr std::size_t kRegObjectType = offsetof(asSVMRegisters, objectType);
inline constexpr std::size_t kRegDoProcessSuspend = offsetof(asSVMRegisters, doProcessSuspend);
inline constexpr std::size_t kRegCtx = offsetof(asSVMRegisters, ctx);

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif
inline constexpr std::size_t kCtxStatus = offsetof(asCContext, m_status);
inline constexpr std::size_t kCtxDoSuspend = offsetof(asCContext, m_doSuspend);
inline constexpr std::size_t kCtxCurrentFunction = offsetof(asCContext, m_currentFunction);
inline constexpr std::size_t kCtxCallingSysFunc = offsetof(asCContext, m_callingSystemFunction);
inline constexpr std::size_t kCtxEngine = offsetof(asCContext, m_engine);
inline constexpr std::size_t kCtxCallStackArray = offsetof(asCContext, m_callStack) + offsetof(asCArray<size_t>, array);
inline constexpr std::size_t kCtxCallStackLen = offsetof(asCContext, m_callStack) + offsetof(asCArray<size_t>, length);
inline constexpr std::size_t kCtxCallStackMaxLen =
    offsetof(asCContext, m_callStack) + offsetof(asCArray<size_t>, maxLength);
inline constexpr std::size_t kCtxStackBlocksArray =
    offsetof(asCContext, m_stackBlocks) + offsetof(asCArray<asDWORD*>, array);
inline constexpr std::size_t kCtxStackBlocksLen =
    offsetof(asCContext, m_stackBlocks) + offsetof(asCArray<asDWORD*>, length);
inline constexpr std::size_t kCtxStackIndex = offsetof(asCContext, m_stackIndex);
inline constexpr std::size_t kScriptObjObjType = offsetof(asCScriptObject, objType);
inline constexpr std::size_t kScriptDataJitFunction = offsetof(asCScriptFunction::ScriptFunctionData, jitFunction);
inline constexpr std::size_t kScriptDataVariableSpace = offsetof(asCScriptFunction::ScriptFunctionData, variableSpace);
inline constexpr std::size_t kScriptDataStackNeeded = offsetof(asCScriptFunction::ScriptFunctionData, stackNeeded);
inline constexpr std::size_t kScriptDataByteCodeArray =
    offsetof(asCScriptFunction::ScriptFunctionData, byteCode) + offsetof(asCArray<asDWORD>, array);
inline constexpr std::size_t kEngineImportedFuncsArray =
    offsetof(asCScriptEngine, importedFunctions) + offsetof(asCArray<sBindInfo*>, array);
inline constexpr std::size_t kEngineImportedFuncsLen =
    offsetof(asCScriptEngine, importedFunctions) + offsetof(asCArray<sBindInfo*>, length);
inline constexpr std::size_t kBindInfoBoundFuncId = offsetof(sBindInfo, boundFunctionId);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

inline constexpr int kReserveStackWords = RESERVE_STACK;

inline constexpr int kPtrWords = AS_PTR_SIZE;
inline constexpr std::size_t kWordBytes = sizeof(asDWORD);
inline constexpr std::size_t kPtrBytes = sizeof(asPWORD);
inline constexpr int kCallStackFrameWords = CALLSTACK_FRAME_SIZE;

static_assert(sizeof(asUINT) == 4, "Expected 32-bit asUINT");

static_assert(kPtrBytes == static_cast<std::size_t>(kPtrWords) * kWordBytes, "AS_PTR_SIZE mismatch");
static_assert(sizeof(asDWORD) == 4, "Expected 32-bit AngelScript bytecode word");
static_assert(sizeof(asQWORD) == 8, "Expected 64-bit AngelScript qword");

// Use memcpy for unaligned bytecode operand reads under strict UBSan.
inline asWORD ReadBcWordArg0(const asDWORD* ip) noexcept {
    asDWORD word = 0;
    std::memcpy(&word, ip, sizeof(word));
    return static_cast<asWORD>((word >> 16) & 0xFFFFu);
}

inline short ReadBcSWordArg0(const asDWORD* ip) noexcept {
    return static_cast<short>(ReadBcWordArg0(ip));
}

inline short ReadBcSWordArg1(const asDWORD* ip) noexcept {
    asDWORD word = 0;
    std::memcpy(&word, ip + 1, sizeof(word));
    return static_cast<short>(word & 0xFFFFu);
}

inline short ReadBcSWordArg2(const asDWORD* ip) noexcept {
    asDWORD word = 0;
    std::memcpy(&word, ip + 1, sizeof(word));
    return static_cast<short>((word >> 16) & 0xFFFFu);
}

inline asWORD ReadBcWordArg1(const asDWORD* ip) noexcept {
    asDWORD word = 0;
    std::memcpy(&word, ip + 1, sizeof(word));
    return static_cast<asWORD>(word & 0xFFFFu);
}

inline asDWORD ReadBcDWordArg(const asDWORD* ip, std::size_t wordOffset = 1) noexcept {
    asDWORD val = 0;
    std::memcpy(&val, ip + wordOffset, sizeof(val));
    return val;
}

inline int ReadBcIntArg(const asDWORD* ip, std::size_t wordOffset = 1) noexcept {
    int val = 0;
    std::memcpy(&val, ip + wordOffset, sizeof(val));
    return val;
}

inline asQWORD ReadBcQWordArg(const asDWORD* ip, std::size_t wordOffset = 1) noexcept {
    asQWORD val = 0;
    std::memcpy(&val, ip + wordOffset, sizeof(val));
    return val;
}

inline asPWORD ReadBcPtrArg(const asDWORD* ip, std::size_t wordOffset = 1) noexcept {
    asPWORD val = 0;
    std::memcpy(&val, ip + wordOffset, sizeof(val));
    return val;
}

inline void WriteBcPtrArg(asDWORD* ip, asPWORD val, std::size_t wordOffset = 1) noexcept {
    std::memcpy(ip + wordOffset, &val, sizeof(val));
}

inline float ReadBcFloatArg(const asDWORD* ip, std::size_t wordOffset = 1) noexcept {
    float val = 0.0f;
    std::memcpy(&val, ip + wordOffset, sizeof(val));
    return val;
}

inline double ReadBcDoubleArg(const asDWORD* ip, std::size_t wordOffset = 1) noexcept {
    double val = 0.0;
    std::memcpy(&val, ip + wordOffset, sizeof(val));
    return val;
}

} // namespace hl::scripting::jit
