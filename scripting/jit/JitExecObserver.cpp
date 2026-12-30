#include "scripting/jit/JitExecObserver.h"

#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER

namespace hl::scripting::jit {

namespace observer_detail {

thread_local std::vector<JitExecEvent>* g_activeEvents = nullptr;

} // namespace observer_detail

void RecordExecEvent(JitExecEventKind kind, asIScriptFunction* func, std::uint32_t generation, std::uint32_t siteId,
                     std::uint16_t opcode, JitFallbackReason reason, JitExecRoute route, JitIsaKind isa) noexcept {
    if (observer_detail::g_activeEvents != nullptr) {
        observer_detail::g_activeEvents->push_back(
            JitExecEvent{kind, func, generation, siteId, opcode, reason, route, isa});
    }
}

void RecordExecEventThunk(std::uint32_t kind, asIScriptFunction* func, std::uint32_t generation, std::uint32_t siteId,
                          std::uint32_t detail) noexcept {
    const auto opcode = static_cast<std::uint16_t>((detail >> 8u) & 0xFFFFu);
    const auto reason = static_cast<JitFallbackReason>(detail & 0xFFu);
    const auto route = static_cast<JitExecRoute>((detail >> 24u) & 0x0Fu);
    const auto isa = static_cast<JitIsaKind>((detail >> 28u) & 0x0Fu);
    RecordExecEvent(static_cast<JitExecEventKind>(kind), func, generation, siteId, opcode, reason, route, isa);
}

ScopedExecObserver::ScopedExecObserver() noexcept : m_prev(observer_detail::g_activeEvents) {
    observer_detail::g_activeEvents = &m_events;
}

ScopedExecObserver::~ScopedExecObserver() noexcept {
    observer_detail::g_activeEvents = m_prev;
}

} // namespace hl::scripting::jit

#endif
