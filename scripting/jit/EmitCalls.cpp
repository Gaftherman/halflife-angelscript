#include "scripting/jit/Emitter.h"

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

bool JitEmitter::EmitCalls(std::size_t index, const DecodedInst& inst) {
    const asDWORD* ip = m_bc + inst.wordOffset;
    const asDWORD* nextIp = ip + inst.sizeWords;

    switch (inst.opcode) {
    case asBC_CALLSYS: {
        const asDWORD funcId = ReadBcDWordArg(ip, 1);
        if (m_engine != nullptr && funcId < m_engine->scriptFunctions.GetLength()) {
            asCScriptFunction* callee = m_engine->scriptFunctions[funcId];
            if (callee != nullptr && TryEmitHl1Intrinsic(index, inst, callee)) {
                ++m_stats.intrinsicHits;
                return true;
            }
        }
        EmitFlushSp();
        asmjit::x86::Gp stop = m_cc.new_gp32("csys_stop");
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallSysFunc),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(funcId));
        call->set_ret(0, stop);
        EmitReturnIfNonZero(stop);
        EmitReloadRegs();
        return true;
    }
    case asBC_CALL: {
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallScriptFunc),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(nextIp));
        call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
        m_cc.jmp(m_exitLabel);
        m_lastWasExit = true;
        return true;
    }
    case asBC_CALLINTF: {
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallIntfMethod),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
        m_cc.jmp(m_exitLabel);
        m_lastWasExit = true;
        return true;
    }
    case asBC_CALLBND: {
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallBoundFunc),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(ReadBcDWordArg(ip, 1)));
        m_cc.jmp(m_exitLabel);
        m_lastWasExit = true;
        return true;
    }
    default:
        return false;
    }
}

} // namespace hl::scripting::jit
