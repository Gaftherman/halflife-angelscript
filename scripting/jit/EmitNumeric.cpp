#include "scripting/jit/Emitter.h"

#include <climits>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

void JitEmitter::EmitFloatCmpToValueReg(bool isDouble, short var0, short var1) {
    asmjit::x86::Vec a = m_cc.new_xmm("fc_a");
    asmjit::x86::Vec b = m_cc.new_xmm("fc_b");
    asmjit::x86::Gp res = m_cc.new_gp32("fc_res");
    asmjit::x86::Gp tmp = m_cc.new_gp32("fc_tmp");
    asmjit::Label done = m_cc.new_label();

    m_cc.mov(res, asmjit::imm(1));
    if (isDouble) {
        m_cc.movsd(a, FpSlot(var0, 8));
        m_cc.movsd(b, FpSlot(var1, 8));
        m_cc.ucomisd(a, b);
    } else {
        m_cc.movss(a, FpSlot(var0, 4));
        m_cc.movss(b, FpSlot(var1, 4));
        m_cc.ucomiss(a, b);
    }
    // NaN and greater-than both yield 1 in AngelScript VM.
    m_cc.jp(done);
    m_cc.ja(done);
    m_cc.mov(tmp, asmjit::imm(0));
    m_cc.cmove(res, tmp);
    m_cc.mov(tmp, asmjit::imm(-1));
    m_cc.cmovb(res, tmp);
    m_cc.bind(done);
    m_cc.mov(RegPtr(kRegValueRegister, 4), res);
}

bool JitEmitter::EmitNumeric(std::size_t index, const DecodedInst& inst, bool& consumedNext) {
    const asDWORD* ip = m_bc + inst.wordOffset;
    consumedNext = false;

    auto tryFuse = [&]() -> bool {
        if (index + 1 < m_analysis.insts.size()) {
            const auto& next = m_analysis.insts[index + 1];
            if (next.opcode == asBC_JZ || next.opcode == asBC_JNZ || next.opcode == asBC_JS ||
                next.opcode == asBC_JNS || next.opcode == asBC_JP || next.opcode == asBC_JNP) {
                if (TryEmitFusedCmpBranch(index, inst, next)) {
                    consumedNext = true;
                    return true;
                }
            }
        }
        return false;
    };

    switch (inst.opcode) {
    case asBC_ADDi: {
        asmjit::x86::Gp v = m_cc.new_gp32("addi");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.add(v, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_SUBi: {
        asmjit::x86::Gp v = m_cc.new_gp32("subi");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.sub(v, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_MULi: {
        asmjit::x86::Gp v = m_cc.new_gp32("muli");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.imul(v, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_ADDIi: {
        asmjit::x86::Gp v = m_cc.new_gp32("addii");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.add(v, asmjit::imm(ReadBcIntArg(ip, 2)));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_SUBIi: {
        asmjit::x86::Gp v = m_cc.new_gp32("subii");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.sub(v, asmjit::imm(ReadBcIntArg(ip, 2)));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_MULIi: {
        asmjit::x86::Gp v = m_cc.new_gp32("mulii");
        m_cc.imul(v, FpSlot(ReadBcSWordArg1(ip), 4), asmjit::imm(ReadBcIntArg(ip, 2)));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_DIVi:
    case asBC_MODi: {
        asmjit::x86::Gp divisor = m_cc.new_gp32("div_rhs");
        asmjit::x86::Gp dividend = m_cc.new_gp32("div_lhs");
        asmjit::x86::Gp rem = m_cc.new_gp32("div_rem");
        asmjit::Label ok = m_cc.new_label();
        asmjit::Label done = m_cc.new_label();
        m_cc.mov(divisor, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.test(divisor, divisor);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivZero),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        m_cc.mov(dividend, FpSlot(ReadBcSWordArg1(ip), 4));
        // Guard INT_MIN / -1 against hardware SIGFPE.
        asmjit::Label normal = m_cc.new_label();
        m_cc.cmp(divisor, asmjit::imm(-1));
        m_cc.jne(normal);
        m_cc.cmp(dividend, asmjit::imm(INT_MIN));
        m_cc.jne(normal);
        if (inst.opcode == asBC_DIVi) {
            m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), asmjit::imm(INT_MIN));
        } else {
            m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), asmjit::imm(0));
        }
        m_cc.jmp(done);
        m_cc.bind(normal);
        m_cc.cdq(rem, dividend);
        m_cc.idiv(rem, dividend, divisor);
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), inst.opcode == asBC_DIVi ? dividend : rem);
        m_cc.bind(done);
        return true;
    }
    case asBC_DIVu:
    case asBC_MODu: {
        asmjit::x86::Gp divisor = m_cc.new_gp32("udiv_rhs");
        asmjit::x86::Gp dividend = m_cc.new_gp32("udiv_lhs");
        asmjit::x86::Gp rem = m_cc.new_gp32("udiv_rem");
        asmjit::Label ok = m_cc.new_label();
        m_cc.mov(divisor, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.test(divisor, divisor);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitDivZero),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        m_cc.mov(dividend, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.xor_(rem, rem);
        m_cc.div(rem, dividend, divisor);
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), inst.opcode == asBC_DIVu ? dividend : rem);
        return true;
    }
    case asBC_NEGi:
        m_cc.neg(FpSlot(ReadBcSWordArg0(ip), 4));
        return true;
    case asBC_IncVi:
        m_cc.inc(FpSlot(ReadBcSWordArg0(ip), 4));
        return true;
    case asBC_DecVi:
        m_cc.dec(FpSlot(ReadBcSWordArg0(ip), 4));
        return true;
    case asBC_INCi: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("inc_p");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.inc(asmjit::x86::dword_ptr(p));
        return true;
    }
    case asBC_DECi: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("dec_p");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.dec(asmjit::x86::dword_ptr(p));
        return true;
    }
    case asBC_INCi16: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("inc16_p");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.inc(asmjit::x86::word_ptr(p));
        return true;
    }
    case asBC_DECi16: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("dec16_p");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.dec(asmjit::x86::word_ptr(p));
        return true;
    }
    case asBC_INCi8: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("inc8_p");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.inc(asmjit::x86::byte_ptr(p));
        return true;
    }
    case asBC_DECi8: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("dec8_p");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.dec(asmjit::x86::byte_ptr(p));
        return true;
    }
    case asBC_BNOT:
        m_cc.not_(FpSlot(ReadBcSWordArg0(ip), 4));
        return true;
    case asBC_BAND: {
        asmjit::x86::Gp v = m_cc.new_gp32("band");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.and_(v, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_BOR: {
        asmjit::x86::Gp v = m_cc.new_gp32("bor");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.or_(v, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_BXOR: {
        asmjit::x86::Gp v = m_cc.new_gp32("bxor");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.xor_(v, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_BSLL:
    case asBC_BSRL:
    case asBC_BSRA: {
        asmjit::x86::Gp v = m_cc.new_gp32("sh_v");
        asmjit::x86::Gp c = m_cc.new_gp32("sh_c");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.mov(c, FpSlot(ReadBcSWordArg2(ip), 4));
        if (inst.opcode == asBC_BSLL) {
            m_cc.shl(v, c);
        } else if (inst.opcode == asBC_BSRL) {
            m_cc.shr(v, c);
        } else {
            m_cc.sar(v, c);
        }
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_ADDIf:
    case asBC_SUBIf:
    case asBC_MULIf: {
        asmjit::x86::Vec a = m_cc.new_xmm("fp_ia");
        asmjit::x86::Vec b = m_cc.new_xmm("fp_ib");
        asmjit::x86::Gp bits = m_cc.new_gp32("fp_ibits");
        m_cc.movss(a, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.mov(bits, asmjit::imm(ReadBcDWordArg(ip, 2)));
        m_cc.movd(b, bits);
        if (m_useAvx) {
            if (inst.opcode == asBC_ADDIf) {
                m_cc.vaddss(a, a, b);
            } else if (inst.opcode == asBC_SUBIf) {
                m_cc.vsubss(a, a, b);
            } else {
                m_cc.vmulss(a, a, b);
            }
        } else {
            if (inst.opcode == asBC_ADDIf) {
                m_cc.addss(a, b);
            } else if (inst.opcode == asBC_SUBIf) {
                m_cc.subss(a, b);
            } else {
                m_cc.mulss(a, b);
            }
        }
        m_cc.movss(FpSlot(ReadBcSWordArg0(ip), 4), a);
        return true;
    }
    case asBC_ADDf:
    case asBC_SUBf:
    case asBC_MULf:
    case asBC_DIVf: {
        asmjit::x86::Vec a = m_cc.new_xmm("fp_a");
        m_cc.movss(a, FpSlot(ReadBcSWordArg1(ip), 4));
        if (m_useAvx) {
            asmjit::x86::Vec b = m_cc.new_xmm("fp_b");
            m_cc.movss(b, FpSlot(ReadBcSWordArg2(ip), 4));
            switch (inst.opcode) {
            case asBC_ADDIf:
            case asBC_SUBIf:
            case asBC_MULIf: {
                asmjit::x86::Vec a = m_cc.new_xmm("fp_ia");
                asmjit::x86::Vec b = m_cc.new_xmm("fp_ib");
                asmjit::x86::Gp bits = m_cc.new_gp32("fp_ibits");
                m_cc.movss(a, FpSlot(ReadBcSWordArg1(ip), 4));
                m_cc.mov(bits, asmjit::imm(ReadBcDWordArg(ip, 2)));
                m_cc.movd(b, bits);
                if (m_useAvx) {
                    if (inst.opcode == asBC_ADDIf) {
                        m_cc.vaddss(a, a, b);
                    } else if (inst.opcode == asBC_SUBIf) {
                        m_cc.vsubss(a, a, b);
                    } else {
                        m_cc.vmulss(a, a, b);
                    }
                } else {
                    if (inst.opcode == asBC_ADDIf) {
                        m_cc.addss(a, b);
                    } else if (inst.opcode == asBC_SUBIf) {
                        m_cc.subss(a, b);
                    } else {
                        m_cc.mulss(a, b);
                    }
                }
                m_cc.movss(FpSlot(ReadBcSWordArg0(ip), 4), a);
                return true;
            }
            case asBC_ADDf:
                m_cc.vaddss(a, a, b);
                break;
            case asBC_SUBf:
                m_cc.vsubss(a, a, b);
                break;
            case asBC_MULf:
                m_cc.vmulss(a, a, b);
                break;
            case asBC_DIVf:
                m_cc.vdivss(a, a, b);
                break;
            default:
                break;
            }
        } else {
            switch (inst.opcode) {
            case asBC_ADDIf:
            case asBC_SUBIf:
            case asBC_MULIf: {
                asmjit::x86::Vec a = m_cc.new_xmm("fp_ia");
                asmjit::x86::Vec b = m_cc.new_xmm("fp_ib");
                asmjit::x86::Gp bits = m_cc.new_gp32("fp_ibits");
                m_cc.movss(a, FpSlot(ReadBcSWordArg1(ip), 4));
                m_cc.mov(bits, asmjit::imm(ReadBcDWordArg(ip, 2)));
                m_cc.movd(b, bits);
                if (m_useAvx) {
                    if (inst.opcode == asBC_ADDIf) {
                        m_cc.vaddss(a, a, b);
                    } else if (inst.opcode == asBC_SUBIf) {
                        m_cc.vsubss(a, a, b);
                    } else {
                        m_cc.vmulss(a, a, b);
                    }
                } else {
                    if (inst.opcode == asBC_ADDIf) {
                        m_cc.addss(a, b);
                    } else if (inst.opcode == asBC_SUBIf) {
                        m_cc.subss(a, b);
                    } else {
                        m_cc.mulss(a, b);
                    }
                }
                m_cc.movss(FpSlot(ReadBcSWordArg0(ip), 4), a);
                return true;
            }
            case asBC_ADDf:
                m_cc.addss(a, FpSlot(ReadBcSWordArg2(ip), 4));
                break;
            case asBC_SUBf:
                m_cc.subss(a, FpSlot(ReadBcSWordArg2(ip), 4));
                break;
            case asBC_MULf:
                m_cc.mulss(a, FpSlot(ReadBcSWordArg2(ip), 4));
                break;
            case asBC_DIVf:
                m_cc.divss(a, FpSlot(ReadBcSWordArg2(ip), 4));
                break;
            default:
                break;
            }
        }
        m_cc.movss(FpSlot(ReadBcSWordArg0(ip), 4), a);
        return true;
    }
    case asBC_ADDd:
    case asBC_SUBd:
    case asBC_MULd:
    case asBC_DIVd: {
        asmjit::x86::Vec a = m_cc.new_xmm("dp_a");
        m_cc.movsd(a, FpSlot(ReadBcSWordArg1(ip), 8));
        if (m_useAvx) {
            asmjit::x86::Vec b = m_cc.new_xmm("dp_b");
            m_cc.movsd(b, FpSlot(ReadBcSWordArg2(ip), 8));
            switch (inst.opcode) {
            case asBC_ADDd:
                m_cc.vaddsd(a, a, b);
                break;
            case asBC_SUBd:
                m_cc.vsubsd(a, a, b);
                break;
            case asBC_MULd:
                m_cc.vmulsd(a, a, b);
                break;
            case asBC_DIVd:
                m_cc.vdivsd(a, a, b);
                break;
            default:
                break;
            }
        } else {
            switch (inst.opcode) {
            case asBC_ADDd:
                m_cc.addsd(a, FpSlot(ReadBcSWordArg2(ip), 8));
                break;
            case asBC_SUBd:
                m_cc.subsd(a, FpSlot(ReadBcSWordArg2(ip), 8));
                break;
            case asBC_MULd:
                m_cc.mulsd(a, FpSlot(ReadBcSWordArg2(ip), 8));
                break;
            case asBC_DIVd:
                m_cc.divsd(a, FpSlot(ReadBcSWordArg2(ip), 8));
                break;
            default:
                break;
            }
        }
        m_cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), a);
        return true;
    }
    case asBC_NEGf: {
        asmjit::x86::Gp v = m_cc.new_gp32("negf");
        m_cc.mov(v, FpSlot(ReadBcSWordArg0(ip), 4));
        m_cc.xor_(v, asmjit::imm(0x80000000u));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_NEGd: {
        asmjit::x86::Gp hi = m_cc.new_gp32("negd_hi");
        const std::int32_t hiOff =
            -static_cast<std::int32_t>(ReadBcSWordArg0(ip)) * static_cast<std::int32_t>(kWordBytes) + 4;
        m_cc.mov(hi, asmjit::x86::dword_ptr(m_fpPtr, hiOff));
        m_cc.xor_(hi, asmjit::imm(0x80000000u));
        m_cc.mov(asmjit::x86::dword_ptr(m_fpPtr, hiOff), hi);
        return true;
    }
    case asBC_MODf: {
        asmjit::x86::Vec a = m_cc.new_xmm("modf_a");
        asmjit::x86::Vec b = m_cc.new_xmm("modf_b");
        asmjit::x86::Mem dst = FpSlot(ReadBcSWordArg0(ip), 4);
        asmjit::x86::Gp dstPtr = m_cc.new_gp_ptr("modf_dst");
        m_cc.movss(a, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.movss(b, FpSlot(ReadBcSWordArg2(ip), 4));
        m_cc.lea(dstPtr, dst);
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitModF),
                    asmjit::FuncSignature::build<asDWORD, float, float, float*>());
        call->set_arg(0, a);
        call->set_arg(1, b);
        call->set_arg(2, dstPtr);
        return true;
    }
    case asBC_MODd: {
        asmjit::x86::Vec a = m_cc.new_xmm("modd_a");
        asmjit::x86::Vec b = m_cc.new_xmm("modd_b");
        asmjit::x86::Mem dst = FpSlot(ReadBcSWordArg0(ip), 8);
        asmjit::x86::Gp dstPtr = m_cc.new_gp_ptr("modd_dst");
        m_cc.movsd(a, FpSlot(ReadBcSWordArg1(ip), 8));
        m_cc.movsd(b, FpSlot(ReadBcSWordArg2(ip), 8));
        m_cc.lea(dstPtr, dst);
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitModD),
                    asmjit::FuncSignature::build<asDWORD, double, double, double*>());
        call->set_arg(0, a);
        call->set_arg(1, b);
        call->set_arg(2, dstPtr);
        return true;
    }
    case asBC_CMPi:
    case asBC_CMPIi:
    case asBC_CMPu:
    case asBC_CMPIu: {
        if (tryFuse()) {
            return true;
        }
        const bool isSigned = (inst.opcode == asBC_CMPi || inst.opcode == asBC_CMPIi);
        const bool isImm = (inst.opcode == asBC_CMPIi || inst.opcode == asBC_CMPIu);
        asmjit::x86::Gp a = m_cc.new_gp32("cmp_a");
        asmjit::x86::Gp res = m_cc.new_gp32("cmp_res");
        asmjit::x86::Gp tmp = m_cc.new_gp32("cmp_tmp");
        m_cc.xor_(res, res);
        m_cc.mov(a, FpSlot(ReadBcSWordArg0(ip), 4));
        if (isImm) {
            m_cc.cmp(a, asmjit::imm(ReadBcIntArg(ip, 1)));
        } else {
            m_cc.cmp(a, FpSlot(ReadBcSWordArg1(ip), 4));
        }
        m_cc.mov(tmp, asmjit::imm(-1));
        if (isSigned) {
            m_cc.cmovl(res, tmp);
            m_cc.mov(tmp, asmjit::imm(1));
            m_cc.cmovg(res, tmp);
        } else {
            m_cc.cmovb(res, tmp);
            m_cc.mov(tmp, asmjit::imm(1));
            m_cc.cmova(res, tmp);
        }
        m_cc.mov(RegPtr(kRegValueRegister, 4), res);
        return true;
    }
    case asBC_CMPf:
        if (tryFuse()) {
            return true;
        }
        EmitFloatCmpToValueReg(false, ReadBcSWordArg0(ip), ReadBcSWordArg1(ip));
        return true;
    case asBC_CMPd:
        if (tryFuse()) {
            return true;
        }
        EmitFloatCmpToValueReg(true, ReadBcSWordArg0(ip), ReadBcSWordArg1(ip));
        return true;
    case asBC_CMPIf: {
        asmjit::x86::Vec a = m_cc.new_xmm("cmpif_a");
        asmjit::x86::Vec b = m_cc.new_xmm("cmpif_b");
        asmjit::x86::Gp immBits = m_cc.new_gp32("cmpif_bits");
        asmjit::x86::Gp res = m_cc.new_gp32("cmpif_res");
        asmjit::x86::Gp tmp = m_cc.new_gp32("cmpif_tmp");
        asmjit::Label done = m_cc.new_label();
        m_cc.movss(a, FpSlot(ReadBcSWordArg0(ip), 4));
        m_cc.mov(immBits, asmjit::imm(ReadBcDWordArg(ip, 1)));
        m_cc.movd(b, immBits);
        m_cc.mov(res, asmjit::imm(1));
        m_cc.ucomiss(a, b);
        m_cc.jp(done);
        m_cc.ja(done);
        m_cc.mov(tmp, asmjit::imm(0));
        m_cc.cmove(res, tmp);
        m_cc.mov(tmp, asmjit::imm(-1));
        m_cc.cmovb(res, tmp);
        m_cc.bind(done);
        m_cc.mov(RegPtr(kRegValueRegister, 4), res);
        return true;
    }
    case asBC_iTOf: {
        asmjit::x86::Vec v = m_cc.new_xmm("itof");
        m_cc.cvtsi2ss(v, FpSlot(ReadBcSWordArg0(ip), 4));
        m_cc.movss(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_fTOi: {
        asmjit::x86::Gp v = m_cc.new_gp32("ftoi");
        m_cc.cvttss2si(v, FpSlot(ReadBcSWordArg0(ip), 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_iTOd: {
        asmjit::x86::Vec v = m_cc.new_xmm("itod");
        m_cc.cvtsi2sd(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), v);
        return true;
    }
    case asBC_dTOi: {
        asmjit::x86::Gp v = m_cc.new_gp32("dtoi");
        m_cc.cvttsd2si(v, FpSlot(ReadBcSWordArg1(ip), 8));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_fTOd: {
        asmjit::x86::Vec v = m_cc.new_xmm("ftod");
        m_cc.cvtss2sd(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), v);
        return true;
    }
    case asBC_dTOf: {
        asmjit::x86::Vec v = m_cc.new_xmm("dtof");
        m_cc.cvtsd2ss(v, FpSlot(ReadBcSWordArg1(ip), 8));
        m_cc.movss(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_sbTOi: {
        asmjit::x86::Gp v = m_cc.new_gp32("sbtoi");
        m_cc.movsx(v, FpSlot(ReadBcSWordArg0(ip), 1));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_swTOi: {
        asmjit::x86::Gp v = m_cc.new_gp32("swtoi");
        m_cc.movsx(v, FpSlot(ReadBcSWordArg0(ip), 2));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_ubTOi: {
        asmjit::x86::Gp v = m_cc.new_gp32("ubtoi");
        m_cc.movzx(v, FpSlot(ReadBcSWordArg0(ip), 1));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_uwTOi: {
        asmjit::x86::Gp v = m_cc.new_gp32("uwtoi");
        m_cc.movzx(v, FpSlot(ReadBcSWordArg0(ip), 2));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_iTOb:
    case asBC_iTOw:
        return true;
    case asBC_ClrHi:
        m_cc.mov(RegPtr(kRegValueRegister + 1, 1), asmjit::imm(0));
        m_cc.mov(RegPtr(kRegValueRegister + 2, 2), asmjit::imm(0));
        return true;
    default:
        return false;
    }
}

} // namespace hl::scripting::jit
