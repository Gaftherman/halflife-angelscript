#include "scripting/jit/Emitter.h"

#include <algorithm>
#include <cstddef>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

JitEmitter::JitEmitter(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                       const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                       JitCompilerStats& stats)
    : m_cc(cc), m_func(func), m_bc(bc), m_analysis(analysis), m_config(config), m_caps(caps), m_stats(stats),
      m_engine(static_cast<asCScriptEngine*>(func->GetEngine())), m_useAvx(config.allowAvx2 && caps.hasAvx2) {
    if (m_config.entVars.IsValid()) {
        m_entVarsFieldMap.reserve(m_config.entVars.fields.size());
        for (std::size_t i = 0; i < m_config.entVars.fields.size(); ++i) {
            m_entVarsFieldMap[m_config.entVars.fields[i].methodName] = i;
        }
    }
}

asmjit::x86::Mem JitEmitter::FpSlot(short offsetWords, std::uint32_t sizeBytes) const noexcept {
    const std::int32_t byteOff = -static_cast<std::int32_t>(offsetWords) * static_cast<std::int32_t>(kWordBytes);
    return asmjit::x86::ptr(m_fpPtr, byteOff, sizeBytes);
}

asmjit::x86::Mem JitEmitter::SpSlot(int byteOffset, std::uint32_t sizeBytes) const noexcept {
    return asmjit::x86::ptr(m_spPtr, byteOffset, sizeBytes);
}

asmjit::x86::Mem JitEmitter::RegPtr(std::size_t fieldOffset, std::uint32_t sizeBytes) const noexcept {
    return asmjit::x86::ptr(m_regsPtr, static_cast<std::int32_t>(fieldOffset), sizeBytes);
}

asmjit::Label JitEmitter::LabelForInst(std::size_t index) const noexcept {
    return m_instLabels[index];
}

asmjit::Label JitEmitter::LabelForWordOffset(std::size_t wordOffset) const {
    const auto it = m_analysis.wordOffsetToInst.find(wordOffset);
    if (it == m_analysis.wordOffsetToInst.end()) {
        return m_exitLabel;
    }
    return m_instLabels[it->second];
}

void JitEmitter::EmitFlushSp() {
    m_cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), m_spPtr);
    m_cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), m_fpPtr);
}

void JitEmitter::EmitReloadRegs() {
    m_cc.mov(m_spPtr, RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)));
    m_cc.mov(m_fpPtr, RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)));
}

void JitEmitter::EmitBailToVm(const asDWORD* ip) {
    EmitFlushSp();
    asmjit::x86::Gp ipReg = m_cc.new_gp_ptr("bail_ip");
    m_cc.mov(ipReg, asmjit::imm(ip));
    m_cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), ipReg);
    m_cc.jmp(m_exitLabel);
    m_lastWasExit = true;
}

void JitEmitter::EmitReturnIfNonZero(const asmjit::x86::Gp& flag) {
    m_cc.test(flag, flag);
    m_cc.jnz(m_exitLabel);
}

void JitEmitter::EmitBackedgePoll(const asDWORD* nextIp) {
    if (m_config.ignoreSuspend || !m_config.backedgeSuspendPoll) {
        return;
    }
    if (!m_hasPollCounter) {
        m_pollCounter = m_cc.new_gp32("poll_cnt");
        m_cc.mov(m_pollCounter, asmjit::imm(m_config.backedgePollStride));
        m_hasPollCounter = true;
    }
    asmjit::Label skip = m_cc.new_label();
    m_cc.dec(m_pollCounter);
    m_cc.jnz(skip);
    m_cc.mov(m_pollCounter, asmjit::imm(m_config.backedgePollStride));
    EmitFlushSp();
    asmjit::x86::Gp stop = m_cc.new_gp32("poll_stop");
    asmjit::InvokeNode* call = nullptr;
    m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitPollSuspendSteps),
                asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
    call->set_arg(0, m_regsPtr);
    call->set_arg(1, asmjit::imm(m_config.backedgePollStride));
    call->set_arg(2, asmjit::imm(nextIp));
    call->set_ret(0, stop);
    EmitReturnIfNonZero(stop);
    EmitReloadRegs();
    m_cc.bind(skip);
}

void JitEmitter::EmitEntryPoll(const asDWORD* entryIp) {
    if (m_config.ignoreSuspend || !m_config.backedgeSuspendPoll) {
        return;
    }
    EmitFlushSp();
    asmjit::x86::Gp stop = m_cc.new_gp32("entry_stop");
    asmjit::InvokeNode* call = nullptr;
    m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitPollSuspendSteps),
                asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
    call->set_arg(0, m_regsPtr);
    call->set_arg(1, asmjit::imm(m_config.entryPollSteps));
    call->set_arg(2, asmjit::imm(entryIp));
    call->set_ret(0, stop);
    EmitReturnIfNonZero(stop);
    EmitReloadRegs();
}

bool JitEmitter::Emit() {
    if (m_analysis.jitEntries.empty() || m_analysis.insts.empty()) {
        return false;
    }

    asmjit::FuncNode* fn = m_cc.add_func(asmjit::FuncSignature::build<void, asSVMRegisters*, asPWORD>());
    if (fn == nullptr) {
        return false;
    }

    m_regsPtr = m_cc.new_gp_ptr("regs");
    m_jitArg = m_cc.new_gp_ptr("jit_arg");
    m_fpPtr = m_cc.new_gp_ptr("fp");
    m_spPtr = m_cc.new_gp_ptr("sp");
    fn->set_arg(0, m_regsPtr);
    fn->set_arg(1, m_jitArg);

    m_exitLabel = m_cc.new_label();
    m_instLabels.resize(m_analysis.insts.size());
    for (std::size_t i = 0; i < m_analysis.insts.size(); ++i) {
        m_instLabels[i] = m_cc.new_label();
    }

    m_cc.mov(m_fpPtr, RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)));
    m_cc.mov(m_spPtr, RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)));

    if (!m_config.ignoreSuspend && m_config.backedgeSuspendPoll && m_analysis.hasBackedges) {
        m_pollCounter = m_cc.new_gp32("poll_cnt");
        m_cc.mov(m_pollCounter, asmjit::imm(m_config.backedgePollStride));
        m_hasPollCounter = true;
    }

    if (m_analysis.jitEntries.size() == 1) {
        m_cc.jmp(m_instLabels[m_analysis.jitEntries[0].instIndex]);
    } else {
        for (const auto& entry : m_analysis.jitEntries) {
            m_cc.cmp(m_jitArg, asmjit::imm(entry.jitArg));
            m_cc.je(m_instLabels[entry.instIndex]);
        }
        m_cc.jmp(m_exitLabel);
    }

    bool unreachable = true;
    for (std::size_t i = 0; i < m_analysis.insts.size(); ++i) {
        const auto& inst = m_analysis.insts[i];
        const bool isBlockEntry = inst.isJumpTarget || inst.hasJitEntry;
        if (isBlockEntry) {
            m_cc.bind(m_instLabels[i]);
            unreachable = false;
        }
        if (unreachable) {
            continue;
        }
        m_lastWasExit = false;

        bool consumedNext = false;
        if (!EmitInstruction(i, consumedNext)) {
            return false;
        }
        if (consumedNext) {
            ++i;
            if (i < m_analysis.insts.size() && (m_analysis.insts[i].isJumpTarget || m_analysis.insts[i].hasJitEntry)) {
                m_cc.bind(m_instLabels[i]);
                unreachable = false;
            }
        }
        if (m_lastWasExit) {
            unreachable = true;
        }
    }

    m_cc.bind(m_exitLabel);
    m_cc.end_func();
    return true;
}

bool JitEmitter::EmitInstruction(std::size_t index, bool& consumedNext) {
    const auto& inst = m_analysis.insts[index];
    consumedNext = false;

    if (inst.opcode == asBC_JitEntry) {
        if (index == m_analysis.jitEntries[0].instIndex && m_analysis.hasCallsOrAllocs && !m_config.ignoreSuspend &&
            m_config.backedgeSuspendPoll) {
            EmitEntryPoll(m_bc + inst.wordOffset + inst.sizeWords);
        }
        return true;
    }

    if (EmitControlFlow(index, inst, consumedNext)) {
        return true;
    }
    if (EmitNumeric(index, inst, consumedNext)) {
        return true;
    }
    if (EmitStackMemory(index, inst)) {
        return true;
    }
    if (EmitCalls(index, inst)) {
        return true;
    }

    EmitBailToVm(m_bc + inst.wordOffset);
    return true;
}

} // namespace hl::scripting::jit
