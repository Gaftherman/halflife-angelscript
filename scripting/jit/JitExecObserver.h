#pragma once

#include <cstdint>
#include <vector>

class asIScriptFunction;

namespace hl::scripting::jit {

enum class JitExecEventKind : std::uint8_t {
    Tier1Entry = 1,
    Tier2Entry = 2,
    ThinEntry = 3,
    OsrUpgrade = 4,
    SpeculativeHit = 5,
    SpeculativeMiss = 6,
    FallbackBail = 7,
    Tier1Exit = 8,
    Tier2Exit = 9,
    Demotion = 10,
    InlineInvalidation = 11,
};

enum class JitFallbackReason : std::uint8_t {
    None = 0,
    RareOpcodeVmBail = 1,
    SpeculativeGuardColdBail = 2,
    AdaptiveDemotion = 3,
    Tier1CompileFallback = 4,
    UnexpectedBail = 5,
    ThinGuardedBail = 6,
    ThinArrayBail = 7,
};

enum class JitBackendKind : std::uint8_t {
    None = 0,
    Interpreter = 1,
    Tier1 = 2,
    LegacyTier2 = 3,
    SsaAlwaysTier2 = 4,
    SsaAutoTier2 = 5,
};

enum class JitIsaKind : std::uint8_t {
    None = 0,
    Scalar = 1,
    Sse2 = 2,
    Avx2 = 3,
};

enum class JitExecRoute : std::uint8_t {
    None = 0,
    Interpreter = 1,
    Tier1 = 2,
    LegacyTier2 = 3,
    SsaTier2 = 4,
    ThinVoid = 5,
    ThinCall = 6,
    ThinGuarded = 7,
    ThinArray = 8,
};

struct JitExecEvent {
    JitExecEventKind kind = JitExecEventKind::Tier1Entry;
    asIScriptFunction* func = nullptr;
    std::uint32_t generation = 0;
    std::uint32_t siteId = 0;
    std::uint16_t opcode = 0;
    JitFallbackReason reason = JitFallbackReason::None;
    JitExecRoute route = JitExecRoute::None;
    JitIsaKind isa = JitIsaKind::None;
};

constexpr std::uint32_t PackObserverDetail(std::uint16_t opcode, JitFallbackReason reason,
                                           JitExecRoute route = JitExecRoute::None,
                                           JitIsaKind isa = JitIsaKind::None) noexcept {
    return (static_cast<std::uint32_t>(isa) << 28u) | (static_cast<std::uint32_t>(route) << 24u) |
           (static_cast<std::uint32_t>(opcode) << 8u) | static_cast<std::uint32_t>(reason);
}

struct BoundPicCacheSnapshot {
    int cachedBoundId = -1;
    bool hasCachedFunc = false;
    bool hasCachedJit = false;
};

struct FunctionJitStateSnapshot {
    int activeTier = 0;
    std::uint32_t codeGeneration = 0;
    bool promoted = false;
    bool osrFailed = false;
    bool hardCompileFailed = false;
    bool hasThinEntry = false;
    bool hasThinVoid = false;
    bool hasThinCall = false;
    bool hasThinGuarded = false;
    bool hasThinArray = false;
    bool hasRawJitPtr = false;
    bool rawJitPtrRegistered = false;
    bool usedSsaTier2 = false;
    JitBackendKind requestedBackend = JitBackendKind::None;
    JitBackendKind selectedBackend = JitBackendKind::None;
    JitIsaKind allowedIsa = JitIsaKind::None;
    JitIsaKind emittedTier2Isa = JitIsaKind::None;
    JitIsaKind emittedThinArrayIsa = JitIsaKind::None;
    bool ssaProfitableDecision = false;
    std::uint32_t ssaReductionLoopCount = 0;
    std::uint32_t ssaAvx2LoopCount = 0;
    std::uint32_t ssaSse2LoopCount = 0;
    std::uint32_t ssaUnrolledScalarLoopCount = 0;
    std::uint32_t ssaBoundsChecksEliminated = 0;
    std::uint64_t cooldownUntilFrame = 0;
    std::uint32_t guardMissCount = 0;
    std::uint32_t instabilityCount = 0;
};

#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER

void RecordExecEvent(JitExecEventKind kind, asIScriptFunction* func, std::uint32_t generation, std::uint32_t siteId,
                     std::uint16_t opcode = 0u, JitFallbackReason reason = JitFallbackReason::None,
                     JitExecRoute route = JitExecRoute::None, JitIsaKind isa = JitIsaKind::None) noexcept;
void RecordExecEventThunk(std::uint32_t kind, asIScriptFunction* func, std::uint32_t generation, std::uint32_t siteId,
                          std::uint32_t detail) noexcept;

class ScopedExecObserver {
public:
    ScopedExecObserver() noexcept;
    ~ScopedExecObserver() noexcept;

    ScopedExecObserver(const ScopedExecObserver&) = delete;
    ScopedExecObserver& operator=(const ScopedExecObserver&) = delete;

    const std::vector<JitExecEvent>& Events() const noexcept {
        return m_events;
    }
    void Clear() noexcept {
        m_events.clear();
    }

private:
    std::vector<JitExecEvent> m_events;
    std::vector<JitExecEvent>* m_prev = nullptr;
};

#endif

} // namespace hl::scripting::jit
