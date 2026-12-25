#include "scripting/jit/AsmJitCompiler.h"

#include <asmjit/x86.h>

#include "scripting/jit/BytecodeAnalysis.h"
#include "scripting/jit/ContextLayout.h"
#include "scripting/jit/Emitter.h"

namespace hl::scripting::jit {

AsmJitCompiler::AsmJitCompiler(const JitConfig& config, asIScriptEngine& engine)
    : m_config(config), m_engine(engine), m_caps(DetectCpuCapabilities()) {}

AsmJitCompiler::~AsmJitCompiler() {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& kv : m_entries) {
        if (kv.second.code != nullptr && !kv.second.isLazyStub) {
            m_runtime.release(kv.second.code);
            ++m_stats.releasedFunctions;
        }
    }
    m_entries.clear();
    for (auto& kv : m_lazySlots) {
        delete kv.second;
    }
    m_lazySlots.clear();
    m_stats.activeCodeBytes = 0;
}

bool AsmJitCompiler::IsSupported() const noexcept {
    return m_caps.hasSse2;
}

JitCompilerStats AsmJitCompiler::GetStats() const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

const CpuCapabilities& AsmJitCompiler::GetCpuCapabilities() const noexcept {
    return m_caps;
}

std::string AsmJitCompiler::GetCpuSummary() const {
    return m_caps.Summary();
}

const JitConfig& AsmJitCompiler::GetConfig() const noexcept {
    return m_config;
}

asJITFunction AsmJitCompiler::CompileFunctionImpl(asIScriptFunction* scriptFunc, std::size_t& outCodeSize) {
    outCodeSize = 0;
    if (!m_caps.hasSse2 || scriptFunc == nullptr) {
        return nullptr;
    }

    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return nullptr;
    }

    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr || bcLen == 0) {
        return nullptr;
    }

    FunctionAnalysis analysis;
    if (!AnalyzeBytecode(scriptFunc, m_config, analysis) || analysis.jitEntries.empty()) {
        return nullptr;
    }

    asmjit::CodeHolder code;
    if (code.init(m_runtime.environment(), m_runtime.cpu_features()) != asmjit::Error::kOk) {
        return nullptr;
    }

    asmjit::x86::Compiler cc(&code);
    JitEmitter emitter(cc, scriptFunc, bc, analysis, m_config, m_caps, m_stats);
    if (!emitter.Emit()) {
        return nullptr;
    }
    if (cc.finalize() != asmjit::Error::kOk) {
        return nullptr;
    }

    asJITFunction nativeFn = nullptr;
    const asmjit::Error err = m_runtime.add(&nativeFn, &code);
    if (err != asmjit::Error::kOk || nativeFn == nullptr) {
        return nullptr;
    }

    for (const auto& entry : analysis.jitEntries) {
        WriteBcPtrArg(bc + entry.wordOffset, entry.jitArg, 1);
    }

    outCodeSize = code.code_size();
    return nativeFn;
}

void AsmJitCompiler::LazyCompileTrampoline(asSVMRegisters* regs, asPWORD jitArg) {
    auto* slot = reinterpret_cast<LazySlot*>(jitArg);
    if (slot == nullptr || slot->owner == nullptr || slot->func == nullptr) {
        regs->programPointer += (1 + kPtrWords);
        return;
    }

    if (!slot->resolved.load(std::memory_order_acquire)) {
        std::size_t rem = slot->countdown.load(std::memory_order_relaxed);
        while (rem > 0) {
            if (slot->countdown.compare_exchange_weak(rem, rem - 1, std::memory_order_relaxed)) {
                regs->programPointer += (1 + kPtrWords);
                return;
            }
        }
    }

    AsmJitCompiler* owner = slot->owner;
    asIScriptFunction* func = slot->func;
    asJITFunction compiled = nullptr;
    {
        std::lock_guard<std::mutex> lock(owner->m_mutex);
        auto it = owner->m_lazySlots.find(func);
        if (it == owner->m_lazySlots.end() || it->second != slot) {
            regs->programPointer += (1 + kPtrWords);
            return;
        }
        auto* impl = static_cast<asCScriptFunction*>(func);
        if (slot->resolved.load(std::memory_order_relaxed)) {
            asJITFunction existing = impl->scriptData != nullptr ? impl->scriptData->jitFunction : nullptr;
            compiled = (existing != &LazyCompileTrampoline) ? existing : nullptr;
        } else {
            std::size_t codeSize = 0;
            compiled = owner->CompileFunctionImpl(func, codeSize);
            if (compiled != nullptr) {
                owner->m_entries[compiled] = CompiledEntry{func, compiled, codeSize, false};
                ++owner->m_stats.compiledFunctions;
                owner->m_stats.totalCodeBytes += codeSize;
                owner->m_stats.activeCodeBytes += codeSize;
                impl->scriptData->jitFunction = compiled;
            } else {
                asUINT bcLen = 0;
                asDWORD* bc = impl->GetByteCode(&bcLen);
                if (bc != nullptr) {
                    for (const std::size_t off : slot->entryWordOffsets) {
                        if (off + 1 + static_cast<std::size_t>(kPtrWords) <= bcLen) {
                            WriteBcPtrArg(bc + off, 0, 1);
                        }
                    }
                }
                impl->scriptData->jitFunction = nullptr;
                ++owner->m_stats.fallbackFunctions;
            }
            slot->resolved.store(true, std::memory_order_release);
        }
    }

    if (compiled != nullptr) {
        compiled(regs, 1);
    } else {
        regs->programPointer += (1 + kPtrWords);
    }
}

void AsmJitCompiler::NewFunction(asIScriptFunction* scriptFunc) {
    if (!m_caps.hasSse2 || scriptFunc == nullptr) {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_stats.fallbackFunctions;
        return;
    }

    auto* impl = static_cast<asCScriptFunction*>(scriptFunc);
    if (impl->scriptData == nullptr) {
        return;
    }

    if (m_config.eager || m_config.hitsBeforeCompile == 0) {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::size_t codeSize = 0;
        asJITFunction compiled = CompileFunctionImpl(scriptFunc, codeSize);
        if (compiled == nullptr) {
            ++m_stats.fallbackFunctions;
            return;
        }
        impl->scriptData->jitFunction = compiled;
        m_entries[compiled] = CompiledEntry{scriptFunc, compiled, codeSize, false};
        ++m_stats.compiledFunctions;
        m_stats.totalCodeBytes += codeSize;
        m_stats.activeCodeBytes += codeSize;
        return;
    }

    FunctionAnalysis analysis;
    if (!AnalyzeBytecode(scriptFunc, m_config, analysis) || analysis.jitEntries.empty()) {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_stats.fallbackFunctions;
        return;
    }

    asUINT bcLen = 0;
    asDWORD* bc = impl->GetByteCode(&bcLen);
    if (bc == nullptr) {
        return;
    }

    auto* slot = new LazySlot();
    slot->owner = this;
    slot->func = scriptFunc;
    slot->countdown.store(m_config.hitsBeforeCompile, std::memory_order_relaxed);
    slot->entryWordOffsets.reserve(analysis.jitEntries.size());
    for (const auto& entry : analysis.jitEntries) {
        slot->entryWordOffsets.push_back(entry.wordOffset);
        WriteBcPtrArg(bc + entry.wordOffset, 0, 1);
    }
    WriteBcPtrArg(bc + analysis.jitEntries[0].wordOffset, reinterpret_cast<asPWORD>(slot), 1);

    std::lock_guard<std::mutex> lock(m_mutex);
    m_lazySlots[scriptFunc] = slot;
    impl->scriptData->jitFunction = &LazyCompileTrampoline;
}

void AsmJitCompiler::ReleaseEntryLocked(asJITFunction jitFunc) noexcept {
    auto it = m_entries.find(jitFunc);
    if (it == m_entries.end()) {
        return;
    }
    if (!it->second.isLazyStub && it->second.code != nullptr) {
        if (m_stats.activeCodeBytes >= it->second.codeSize) {
            m_stats.activeCodeBytes -= it->second.codeSize;
        } else {
            m_stats.activeCodeBytes = 0;
        }
        m_runtime.release(it->second.code);
        ++m_stats.releasedFunctions;
    }
    m_entries.erase(it);
}

void AsmJitCompiler::CleanFunction(asIScriptFunction* scriptFunc, asJITFunction jitFunc) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto slotIt = m_lazySlots.find(scriptFunc);
    if (slotIt != m_lazySlots.end()) {
        delete slotIt->second;
        m_lazySlots.erase(slotIt);
    }
    if (jitFunc != nullptr && jitFunc != &LazyCompileTrampoline) {
        ReleaseEntryLocked(jitFunc);
    }
}

} // namespace hl::scripting::jit
