#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include <angelscript.h>
#include <asmjit/x86.h>

#include "scripting/jit/BytecodeAnalysis.h"
#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitCpuFeatures.h"

class asCScriptEngine;
class asCScriptFunction;

namespace hl::scripting::jit {

class JitEmitter {
public:
    JitEmitter(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc, const FunctionAnalysis& analysis,
               const JitConfig& config, const CpuCapabilities& caps, JitCompilerStats& stats);

    bool Emit();

private:
    bool EmitInstruction(std::size_t index, bool& consumedNext);
    bool EmitControlFlow(std::size_t index, const DecodedInst& inst, bool& consumedNext);
    bool EmitNumeric(std::size_t index, const DecodedInst& inst, bool& consumedNext);
    bool EmitStackMemory(std::size_t index, const DecodedInst& inst);
    bool EmitCalls(std::size_t index, const DecodedInst& inst);
    bool TryEmitHl1Intrinsic(std::size_t index, const DecodedInst& inst, asCScriptFunction* callee);

    void EmitBailToVm(const asDWORD* ip);
    void EmitReturnIfNonZero(const asmjit::x86::Gp& flag);
    void EmitFlushSp();
    void EmitReloadRegs();
    void EmitBackedgePoll(const asDWORD* nextIp);
    void EmitEntryPoll(const asDWORD* entryIp);
    void EmitFloatCmpToValueReg(bool isDouble, short var0, short var1);
    bool TryEmitFusedCmpBranch(std::size_t cmpIndex, const DecodedInst& cmpInst, const DecodedInst& jmpInst);

    asmjit::x86::Mem FpSlot(short offsetWords, std::uint32_t sizeBytes) const noexcept;
    asmjit::x86::Mem SpSlot(int byteOffset, std::uint32_t sizeBytes) const noexcept;
    asmjit::x86::Mem RegPtr(std::size_t fieldOffset, std::uint32_t sizeBytes) const noexcept;

    asmjit::Label LabelForInst(std::size_t index) const noexcept;
    asmjit::Label LabelForWordOffset(std::size_t wordOffset) const;

    asmjit::x86::Compiler& m_cc;
    asIScriptFunction* m_func = nullptr;
    const asDWORD* m_bc = nullptr;
    const FunctionAnalysis& m_analysis;
    const JitConfig& m_config;
    const CpuCapabilities& m_caps;
    JitCompilerStats& m_stats;

    asmjit::x86::Gp m_regsPtr;
    asmjit::x86::Gp m_jitArg;
    asmjit::x86::Gp m_fpPtr;
    asmjit::x86::Gp m_spPtr;
    asmjit::x86::Gp m_pollCounter;
    bool m_hasPollCounter = false;

    std::vector<asmjit::Label> m_instLabels;
    asmjit::Label m_exitLabel;
    bool m_lastWasExit = false;

    std::unordered_map<std::string, std::size_t> m_entVarsFieldMap;
    asCScriptEngine* m_engine = nullptr;
    bool m_useAvx = false;
};

} // namespace hl::scripting::jit
