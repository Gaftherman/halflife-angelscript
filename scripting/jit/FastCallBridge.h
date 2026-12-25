#pragma once

#include <cstdint>

#include <angelscript.h>

namespace hl::scripting::jit {

// Returns: 0 = Ok, 1 = Exception, 2 = Timeout/Aborted, -1 = Not eligible (use normal VM path).
int ExecuteFastVoidNoArgJit(asIScriptContext* rawCtx, asIScriptFunction* rawFn, asIScriptObject* obj,
                            bool allowSuspendPoll) noexcept;

std::uint64_t GetFastEntryCount() noexcept;
void ResetFastEntryCount() noexcept;

} // namespace hl::scripting::jit
