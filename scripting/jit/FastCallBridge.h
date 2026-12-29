#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <angelscript.h>

namespace hl::scripting::jit {

enum class FastJitArgKind : std::uint8_t { I32 = 0, U32, F32, Ptr };

struct FastJitArg {
    FastJitArgKind kind = FastJitArgKind::I32;
    std::uint64_t raw = 0;

    static FastJitArg MakeI32(std::int32_t v) noexcept {
        FastJitArg a;
        a.kind = FastJitArgKind::I32;
        a.raw = static_cast<std::uint32_t>(v);
        return a;
    }
    static FastJitArg MakeU32(std::uint32_t v) noexcept {
        FastJitArg a;
        a.kind = FastJitArgKind::U32;
        a.raw = v;
        return a;
    }
    static FastJitArg MakeF32(float v) noexcept {
        FastJitArg a;
        a.kind = FastJitArgKind::F32;
        std::uint32_t bits = 0;
        const auto* src = reinterpret_cast<const unsigned char*>(&v);
        auto* dst = reinterpret_cast<unsigned char*>(&bits);
        for (std::size_t i = 0; i < sizeof(bits); ++i) {
            dst[i] = src[i];
        }
        a.raw = bits;
        return a;
    }
    static FastJitArg MakePtr(void* p) noexcept {
        FastJitArg a;
        a.kind = FastJitArgKind::Ptr;
        a.raw = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p));
        return a;
    }
};

enum class FastJitRetKind : std::uint8_t { Void = 0, I32, F32, Bool };

struct FastJitReturn {
    FastJitRetKind kind = FastJitRetKind::Void;
    std::uint64_t raw = 0;

    std::int32_t AsI32() const noexcept {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(raw));
    }
    bool AsBool() const noexcept {
        return (raw & 0xFFu) != 0;
    }
    float AsF32() const noexcept {
        float v = 0.0f;
        const std::uint32_t bits = static_cast<std::uint32_t>(raw);
        const auto* src = reinterpret_cast<const unsigned char*>(&bits);
        auto* dst = reinterpret_cast<unsigned char*>(&v);
        for (std::size_t i = 0; i < sizeof(v); ++i) {
            dst[i] = src[i];
        }
        return v;
    }
};

using FastThinVoidFn = void (*)(void* obj);
using FastThinCallFn = std::uint32_t (*)(void* obj, std::uint32_t a0, std::uint32_t a1);
using FastThinGuardedFn = std::uint32_t (*)(void* obj, std::uint32_t a0, std::uint32_t a1, std::uint32_t* outRet);
using FastThinArrayFn = std::uint32_t (*)(void* arrObj, std::uint32_t* outRet);

struct PreparedFastCall {
    static constexpr std::size_t kMaxFastZeroSlots = 16;

    asIScriptEngine* engine = nullptr;
    void* compilerOwner = nullptr;
    const std::atomic<std::uint64_t>* codeEpochPtr = nullptr;
    std::uint64_t codeEpoch = 0;
    asIScriptFunction* func = nullptr;
    asIScriptFunction* resolvedFunc = nullptr;
    int resolvedFuncId = -1;
    void* expectedObjType = nullptr;
    asJITFunction jitFn = nullptr;
    FastThinVoidFn thinVoidFn = nullptr;
    FastThinCallFn thinCallFn = nullptr;
    FastThinGuardedFn thinGuardedFn = nullptr;
    FastThinArrayFn thinArrayFn = nullptr;
    asDWORD* byteCode = nullptr;
    std::uint32_t variableSpace = 0;
    asUINT totalNeeded = 0;
    int offsetWords = 0;
    std::size_t argCount = 0;
    FastJitArgKind argKinds[4] = {FastJitArgKind::I32, FastJitArgKind::I32, FastJitArgKind::I32, FastJitArgKind::I32};
    bool argIsBool[4] = {false, false, false, false};
    int zeroSlotOffsets[kMaxFastZeroSlots] = {};
    std::uint8_t zeroSlotCount = 0;
    FastJitRetKind retKind = FastJitRetKind::Void;
    bool hasObj = false;
    bool isLeafPure = false;
    bool isLoopFree = false;
    bool valid = false;

    void Clear() noexcept {
        *this = PreparedFastCall{};
    }
};

bool PrepareFastJitCall(asIScriptFunction* rawFn, const FastJitArgKind* argKinds, std::size_t argCount,
                        FastJitRetKind retKind, PreparedFastCall& out, asIScriptObject* obj = nullptr) noexcept;

bool ResolveSystemFunctionAddress(asIScriptFunction* rawFn, asPWORD& outAddr) noexcept;

// Returns: 0 = Ok, 1 = Exception, 2 = Timeout/Aborted, -1 = Not eligible (use normal VM path).
int ExecutePreparedFastJitCall(asIScriptContext* rawCtx, const PreparedFastCall& prepared, asIScriptObject* obj,
                               const FastJitArg* args, FastJitReturn* outRet, bool allowSuspendPoll) noexcept;

bool ExecuteThinVoidCall(asIScriptEngine* engine, const PreparedFastCall& prepared, asIScriptObject* obj) noexcept;

bool ExecuteThinTypedCall(asIScriptEngine* engine, const PreparedFastCall& prepared, asIScriptObject* obj,
                          const FastJitArg* args, FastJitReturn* outRet) noexcept;

bool IsPreparedCallEpochStale(const PreparedFastCall& prepared) noexcept;

int ExecuteFastJitCall(asIScriptContext* rawCtx, asIScriptFunction* rawFn, asIScriptObject* obj, const FastJitArg* args,
                       std::size_t argCount, FastJitReturn* outRet, bool allowSuspendPoll) noexcept;

int ExecuteFastVoidNoArgJit(asIScriptContext* rawCtx, asIScriptFunction* rawFn, asIScriptObject* obj,
                            bool allowSuspendPoll) noexcept;

std::uint64_t GetFastEntryCount() noexcept;
void ResetFastEntryCount() noexcept;

} // namespace hl::scripting::jit
