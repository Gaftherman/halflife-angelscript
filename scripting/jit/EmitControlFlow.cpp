#include "scripting/jit/Emitter.h"

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

bool JitEmitter::EmitControlFlow(std::size_t index, const DecodedInst& inst, bool& consumedNext) {
    const asDWORD* ip = m_bc + inst.wordOffset;
    const asDWORD* nextIp = ip + inst.sizeWords;
    consumedNext = false;

    switch (inst.opcode) {
    case asBC_JMP: {
        const int rel = ReadBcIntArg(ip, 1);
        const std::int64_t targetWord = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
        if (inst.isBackedge) {
            asPWORD osrArg = 0;
            if (targetWord >= 0) {
                const auto tgtIt = m_analysis.wordOffsetToInst.find(static_cast<std::size_t>(targetWord));
                if (tgtIt != m_analysis.wordOffsetToInst.end()) {
                    osrArg = FindLoopHeaderJitArg(tgtIt->second);
                }
            }
            EmitBackedgePoll(ip, osrArg);
        }
        if (targetWord >= 0) {
            m_cc.jmp(LabelForWordOffset(static_cast<std::size_t>(targetWord)));
        } else {
            EmitBailToVm(ip);
        }
        m_lastWasExit = true;
        return true;
    }
    case asBC_JZ:
    case asBC_JNZ:
    case asBC_JS:
    case asBC_JNS:
    case asBC_JP:
    case asBC_JNP: {
        const int rel = ReadBcIntArg(ip, 1);
        const std::int64_t targetWord = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
        if (targetWord < 0) {
            EmitBailToVm(ip);
            return true;
        }
        asmjit::Label target = LabelForWordOffset(static_cast<std::size_t>(targetWord));
        asmjit::x86::Gp v = m_cc.new_gp32("vr_cmp");
        m_cc.mov(v, RegPtr(kRegValueRegister, 4));
        m_cc.test(v, v);
        if (inst.isBackedge && (!m_config.ignoreSuspend && m_config.backedgeSuspendPoll || m_osrSlot != nullptr)) {
            asPWORD osrArg = 0;
            const auto tgtIt = m_analysis.wordOffsetToInst.find(static_cast<std::size_t>(targetWord));
            if (tgtIt != m_analysis.wordOffsetToInst.end()) {
                osrArg = FindLoopHeaderJitArg(tgtIt->second);
            }
            asmjit::Label fallthrough = m_cc.new_label();
            switch (inst.opcode) {
            case asBC_JZ:
                m_cc.jnz(fallthrough);
                break;
            case asBC_JNZ:
                m_cc.jz(fallthrough);
                break;
            case asBC_JS:
                m_cc.jns(fallthrough);
                break;
            case asBC_JNS:
                m_cc.js(fallthrough);
                break;
            case asBC_JP:
                m_cc.jle(fallthrough);
                break;
            case asBC_JNP:
                m_cc.jg(fallthrough);
                break;
            default:
                break;
            }
            EmitBackedgePoll(ip, osrArg);
            m_cc.jmp(target);
            m_cc.bind(fallthrough);
        } else {
            switch (inst.opcode) {
            case asBC_JZ:
                m_cc.jz(target);
                break;
            case asBC_JNZ:
                m_cc.jnz(target);
                break;
            case asBC_JS:
                m_cc.js(target);
                break;
            case asBC_JNS:
                m_cc.jns(target);
                break;
            case asBC_JP:
                m_cc.jg(target);
                break;
            case asBC_JNP:
                m_cc.jle(target);
                break;
            default:
                break;
            }
        }
        return true;
    }
    case asBC_JLowZ:
    case asBC_JLowNZ: {
        const int rel = ReadBcIntArg(ip, 1);
        const std::int64_t targetWord = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
        if (targetWord < 0) {
            EmitBailToVm(ip);
            return true;
        }
        asmjit::Label target = LabelForWordOffset(static_cast<std::size_t>(targetWord));
        asmjit::x86::Gp v = m_cc.new_gp32("vr_low");
        m_cc.movzx(v, RegPtr(kRegValueRegister, 1));
        m_cc.test(v, v);
        if (inst.isBackedge && (!m_config.ignoreSuspend && m_config.backedgeSuspendPoll || m_osrSlot != nullptr)) {
            asPWORD osrArg = 0;
            const auto tgtIt = m_analysis.wordOffsetToInst.find(static_cast<std::size_t>(targetWord));
            if (tgtIt != m_analysis.wordOffsetToInst.end()) {
                osrArg = FindLoopHeaderJitArg(tgtIt->second);
            }
            asmjit::Label fallthrough = m_cc.new_label();
            if (inst.opcode == asBC_JLowZ) {
                m_cc.jnz(fallthrough);
            } else {
                m_cc.jz(fallthrough);
            }
            EmitBackedgePoll(ip, osrArg);
            m_cc.jmp(target);
            m_cc.bind(fallthrough);
        } else {
            if (inst.opcode == asBC_JLowZ) {
                m_cc.jz(target);
            } else {
                m_cc.jnz(target);
            }
        }
        return true;
    }
    case asBC_TZ:
    case asBC_TNZ:
    case asBC_TS:
    case asBC_TNS:
    case asBC_TP:
    case asBC_TNP: {
        asmjit::x86::Gp v = m_cc.new_gp32("vr_t");
        asmjit::x86::Gp res = m_cc.new_gp32("t_res");
        m_cc.mov(v, RegPtr(kRegValueRegister, 4));
        m_cc.xor_(res, res);
        m_cc.test(v, v);
        switch (inst.opcode) {
        case asBC_TZ:
            m_cc.sete(res.r8());
            break;
        case asBC_TNZ:
            m_cc.setne(res.r8());
            break;
        case asBC_TS:
            m_cc.sets(res.r8());
            break;
        case asBC_TNS:
            m_cc.setns(res.r8());
            break;
        case asBC_TP:
            m_cc.setg(res.r8());
            break;
        case asBC_TNP:
            m_cc.setle(res.r8());
            break;
        default:
            break;
        }
        m_cc.mov(RegPtr(kRegValueRegister, 4), res);
        m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
        return true;
    }
    case asBC_JMPP: {
        const short varOff = ReadBcSWordArg0(ip);
        asmjit::x86::Gp idx = m_cc.new_gp32("jmpp_idx");
        m_cc.mov(idx, FpSlot(varOff, 4));
        std::size_t caseIdx = 0;
        std::size_t scan = index + 1;
        while (scan < m_analysis.insts.size() && m_analysis.insts[scan].opcode == asBC_JMP && caseIdx < 64) {
            const asDWORD* jmpIp = m_bc + m_analysis.insts[scan].wordOffset;
            const int rel = ReadBcIntArg(jmpIp, 1);
            const std::int64_t targetWord =
                static_cast<std::int64_t>(m_analysis.insts[scan].wordOffset) + m_analysis.insts[scan].sizeWords + rel;
            if (targetWord >= 0) {
                m_cc.cmp(idx, asmjit::imm(static_cast<std::int32_t>(caseIdx)));
                m_cc.je(LabelForWordOffset(static_cast<std::size_t>(targetWord)));
            }
            ++caseIdx;
            ++scan;
        }
        EmitBailToVm(ip);
        return true;
    }
    case asBC_SUSPEND: {
        // SafeFast enforces step/deadline budgets via EmitBackedgePoll and EmitEntryPoll instead of per-line VM bails.
        if (m_config.ignoreSuspend || m_config.backedgeSuspendPoll) {
            return true;
        }
        // Skip redundant entry SUSPEND retained when asBC_JitEntry precedes it (as_bytecode.cpp:1505).
        bool isLeadingEntrySuspend = true;
        for (std::size_t k = 0; k <= index; ++k) {
            const auto& prev = m_analysis.insts[k];
            if (prev.isJumpTarget) {
                isLeadingEntrySuspend = false;
                break;
            }
            if (k < index && prev.opcode != asBC_JitEntry && prev.opcode != asBC_Block && prev.opcode != asBC_LABEL) {
                isLeadingEntrySuspend = false;
                break;
            }
        }
        if (isLeadingEntrySuspend) {
            return true;
        }
        asmjit::Label cont = m_cc.new_label();
        m_cc.cmp(RegPtr(kRegDoProcessSuspend, 1), asmjit::imm(0));
        m_cc.je(cont);
        EmitFlushSp();
        asmjit::x86::Gp ipReg = m_cc.new_gp_ptr("susp_ip");
        asmjit::x86::Gp nextIpReg = m_cc.new_gp_ptr("susp_next");
        m_cc.mov(ipReg, asmjit::imm(ip));
        m_cc.mov(nextIpReg, asmjit::imm(nextIp));
        asmjit::x86::Gp stop = m_cc.new_gp32("susp_stop");
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitHandleSuspend),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, ipReg);
        call->set_arg(2, nextIpReg);
        call->set_ret(0, stop);
        EmitReturnIfNonZero(stop);
        EmitReloadRegs();
        m_cc.bind(cont);
        return true;
    }
    case asBC_RET: {
        asmjit::Label slowRet = m_cc.new_label();
        asmjit::x86::Gp ctx = m_cc.new_gp_ptr("ret_ctx");
        m_cc.mov(ctx, RegPtr(kRegCtx, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.cmp(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxCallStackLen)), asmjit::imm(0));
        m_cc.jne(slowRet);
        m_cc.mov(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStatus)), asmjit::imm(asEXECUTION_FINISHED));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(slowRet);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitRet),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(static_cast<asDWORD>(ReadBcWordArg0(ip))));
        m_cc.jmp(m_exitLabel);
        m_lastWasExit = true;
        return true;
    }
    case asBC_LABEL:
    case asBC_Block:
        return true;
    default:
        return false;
    }
}

bool JitEmitter::TryEmitFusedCmpBranch(std::size_t cmpIndex, const DecodedInst& cmpInst, const DecodedInst& jmpInst) {
    (void)cmpIndex;
    if (jmpInst.isJumpTarget || jmpInst.hasJitEntry) {
        return false;
    }
    if (jmpInst.isBackedge && ((!m_config.ignoreSuspend && m_config.backedgeSuspendPoll) || m_osrSlot != nullptr)) {
        return false;
    }

    const asDWORD* cmpIp = m_bc + cmpInst.wordOffset;
    const asDWORD* jmpIp = m_bc + jmpInst.wordOffset;
    const int rel = ReadBcIntArg(jmpIp, 1);
    const std::int64_t targetWord = static_cast<std::int64_t>(jmpInst.wordOffset) + jmpInst.sizeWords + rel;
    if (targetWord < 0) {
        return false;
    }
    asmjit::Label target = LabelForWordOffset(static_cast<std::size_t>(targetWord));

    if (cmpInst.opcode == asBC_CMPi || cmpInst.opcode == asBC_CMPIi || cmpInst.opcode == asBC_CMPu ||
        cmpInst.opcode == asBC_CMPIu) {
        const bool isSigned = (cmpInst.opcode == asBC_CMPi || cmpInst.opcode == asBC_CMPIi);
        const bool isImm = (cmpInst.opcode == asBC_CMPIi || cmpInst.opcode == asBC_CMPIu);
        asmjit::x86::Gp a = m_cc.new_gp32("fcmp_a");
        m_cc.mov(a, FpSlot(ReadBcSWordArg0(cmpIp), 4));
        if (isImm) {
            m_cc.cmp(a, asmjit::imm(ReadBcIntArg(cmpIp, 1)));
        } else {
            m_cc.cmp(a, FpSlot(ReadBcSWordArg1(cmpIp), 4));
        }
        switch (jmpInst.opcode) {
        case asBC_JZ:
            m_cc.je(target);
            break;
        case asBC_JNZ:
            m_cc.jne(target);
            break;
        case asBC_JS:
            if (isSigned) {
                m_cc.jl(target);
            } else {
                m_cc.jb(target);
            }
            break;
        case asBC_JNS:
            if (isSigned) {
                m_cc.jge(target);
            } else {
                m_cc.jae(target);
            }
            break;
        case asBC_JP:
            if (isSigned) {
                m_cc.jg(target);
            } else {
                m_cc.ja(target);
            }
            break;
        case asBC_JNP:
            if (isSigned) {
                m_cc.jle(target);
            } else {
                m_cc.jbe(target);
            }
            break;
        default:
            return false;
        }
        return true;
    }

    if (cmpInst.opcode == asBC_CMPf || cmpInst.opcode == asBC_CMPd) {
        const bool isDouble = (cmpInst.opcode == asBC_CMPd);
        asmjit::x86::Vec a = m_cc.new_xmm("fcmp_fa");
        asmjit::x86::Vec b = m_cc.new_xmm("fcmp_fb");
        if (isDouble) {
            m_cc.movsd(a, FpSlot(ReadBcSWordArg0(cmpIp), 8));
            m_cc.movsd(b, FpSlot(ReadBcSWordArg1(cmpIp), 8));
            m_cc.ucomisd(a, b);
        } else {
            m_cc.movss(a, FpSlot(ReadBcSWordArg0(cmpIp), 4));
            m_cc.movss(b, FpSlot(ReadBcSWordArg1(cmpIp), 4));
            m_cc.ucomiss(a, b);
        }
        // Match AngelScript NaN result (1): unordered behaves as greater-than.
        switch (jmpInst.opcode) {
        case asBC_JZ: {
            asmjit::Label skip = m_cc.new_label();
            m_cc.jp(skip);
            m_cc.je(target);
            m_cc.bind(skip);
            break;
        }
        case asBC_JNZ:
            m_cc.jp(target);
            m_cc.jne(target);
            break;
        case asBC_JS: {
            asmjit::Label skip = m_cc.new_label();
            m_cc.jp(skip);
            m_cc.jb(target);
            m_cc.bind(skip);
            break;
        }
        case asBC_JNS:
            m_cc.jp(target);
            m_cc.jae(target);
            break;
        case asBC_JP:
            m_cc.jp(target);
            m_cc.ja(target);
            break;
        case asBC_JNP: {
            asmjit::Label skip = m_cc.new_label();
            m_cc.jp(skip);
            m_cc.jbe(target);
            m_cc.bind(skip);
            break;
        }
        default:
            return false;
        }
        return true;
    }

    return false;
}

} // namespace hl::scripting::jit
