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

struct JitExecEvent {
    JitExecEventKind kind = JitExecEventKind::Tier1Entry;
    asIScriptFunction* func = nullptr;
    std::uint32_t generation = 0;
    std::uint32_t siteId = 0;
};

struct FunctionJitStateSnapshot {
    int activeTier = 0;
    std::uint32_t codeGeneration = 0;
    bool promoted = false;
    bool osrFailed = false;
    bool hardCompileFailed = false;
    bool hasThinEntry = false;
    std::uint64_t cooldownUntilFrame = 0;
    std::uint32_t guardMissCount = 0;
    std::uint32_t instabilityCount = 0;
};

#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER

void RecordExecEvent(JitExecEventKind kind, asIScriptFunction* func, std::uint32_t generation,
                     std::uint32_t siteId) noexcept;
void RecordExecEventThunk(std::uint32_t kind, asIScriptFunction* func, std::uint32_t generation,
                          std::uint32_t siteId) noexcept;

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
