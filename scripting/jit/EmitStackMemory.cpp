#include "scripting/jit/Emitter.h"

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

bool JitEmitter::EmitStackMemory(std::size_t index, const DecodedInst& inst) {
    (void)index;
    const asDWORD* ip = m_bc + inst.wordOffset;

    switch (inst.opcode) {
    case asBC_PopPtr:
        m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        return true;
    case asBC_PshNull:
        m_cc.sub(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
        return true;
    case asBC_PshC4:
        m_cc.sub(m_spPtr, asmjit::imm(4));
        m_cc.mov(SpSlot(0, 4), asmjit::imm(ReadBcDWordArg(ip, 1)));
        return true;
    case asBC_PshC8: {
        const asQWORD q = ReadBcQWordArg(ip, 1);
        m_cc.sub(m_spPtr, asmjit::imm(8));
        m_cc.mov(SpSlot(0, 4), asmjit::imm(static_cast<asDWORD>(q & 0xFFFFFFFFu)));
        m_cc.mov(SpSlot(4, 4), asmjit::imm(static_cast<asDWORD>(q >> 32)));
        return true;
    }
    case asBC_PshV4: {
        asmjit::x86::Gp v = m_cc.new_gp32("pshv4");
        m_cc.mov(v, FpSlot(ReadBcSWordArg0(ip), 4));
        m_cc.sub(m_spPtr, asmjit::imm(4));
        m_cc.mov(SpSlot(0, 4), v);
        return true;
    }
    case asBC_PshV8: {
        asmjit::x86::Vec v = m_cc.new_xmm("pshv8");
        m_cc.movsd(v, FpSlot(ReadBcSWordArg0(ip), 8));
        m_cc.sub(m_spPtr, asmjit::imm(8));
        m_cc.movsd(SpSlot(0, 8), v);
        return true;
    }
    case asBC_PshVPtr: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("pshvptr");
        m_cc.mov(p, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.sub(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_PshG4: {
        const asPWORD gPtr = ReadBcPtrArg(ip, 1);
        asmjit::x86::Gp p = m_cc.new_gp_ptr("pshg4_p");
        asmjit::x86::Gp v = m_cc.new_gp32("pshg4_v");
        m_cc.mov(p, asmjit::imm(gPtr));
        m_cc.mov(v, asmjit::x86::dword_ptr(p));
        m_cc.sub(m_spPtr, asmjit::imm(4));
        m_cc.mov(SpSlot(0, 4), v);
        return true;
    }
    case asBC_PshGPtr: {
        const asPWORD gPtr = ReadBcPtrArg(ip, 1);
        asmjit::x86::Gp p = m_cc.new_gp_ptr("pshgptr_p");
        asmjit::x86::Gp v = m_cc.new_gp_ptr("pshgptr_v");
        m_cc.mov(p, asmjit::imm(gPtr));
        m_cc.mov(v, asmjit::x86::ptr(p, 0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.sub(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), v);
        return true;
    }
    case asBC_PGA: {
        const asPWORD gPtr = ReadBcPtrArg(ip, 1);
        asmjit::x86::Gp p = m_cc.new_gp_ptr("pga");
        m_cc.mov(p, asmjit::imm(gPtr));
        m_cc.sub(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_VAR: {
        asmjit::x86::Gp v = m_cc.new_gp_ptr("var_idx");
        m_cc.mov(v, asmjit::imm(static_cast<asPWORD>(static_cast<std::intptr_t>(ReadBcSWordArg0(ip)))));
        m_cc.sub(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), v);
        return true;
    }
    case asBC_PSF: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("psf");
        m_cc.lea(p, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.sub(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_PshRPtr: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("pshrptr");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.sub(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_PopRPtr: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("poprptr");
        m_cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.add(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_SetV1:
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), asmjit::imm(ReadBcDWordArg(ip, 1) & 0xFFu));
        return true;
    case asBC_SetV2:
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), asmjit::imm(ReadBcDWordArg(ip, 1) & 0xFFFFu));
        return true;
    case asBC_SetV4:
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), asmjit::imm(ReadBcDWordArg(ip, 1)));
        return true;
    case asBC_SetV8: {
        const asQWORD q = ReadBcQWordArg(ip, 1);
        const std::int32_t base =
            -static_cast<std::int32_t>(ReadBcSWordArg0(ip)) * static_cast<std::int32_t>(kWordBytes);
        m_cc.mov(asmjit::x86::dword_ptr(m_fpPtr, base), asmjit::imm(static_cast<asDWORD>(q & 0xFFFFFFFFu)));
        m_cc.mov(asmjit::x86::dword_ptr(m_fpPtr, base + 4), asmjit::imm(static_cast<asDWORD>(q >> 32)));
        return true;
    }
    case asBC_SetG4: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("setg4_p");
        m_cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
        m_cc.mov(asmjit::x86::dword_ptr(p), asmjit::imm(ReadBcDWordArg(ip, 1 + kPtrWords)));
        return true;
    }
    case asBC_ClrVPtr:
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
        return true;
    case asBC_CpyVtoV4: {
        asmjit::x86::Gp v = m_cc.new_gp32("cpyvv4");
        m_cc.mov(v, FpSlot(ReadBcSWordArg1(ip), 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_CpyVtoV8: {
        asmjit::x86::Vec v = m_cc.new_xmm("cpyvv8");
        m_cc.movsd(v, FpSlot(ReadBcSWordArg1(ip), 8));
        m_cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), v);
        return true;
    }
    case asBC_CpyVtoR4: {
        asmjit::x86::Gp v = m_cc.new_gp32("cpyvr4");
        m_cc.mov(v, FpSlot(ReadBcSWordArg0(ip), 4));
        m_cc.mov(RegPtr(kRegValueRegister, 4), v);
        return true;
    }
    case asBC_CpyVtoR8: {
        asmjit::x86::Vec v = m_cc.new_xmm("cpyvr8");
        m_cc.movsd(v, FpSlot(ReadBcSWordArg0(ip), 8));
        m_cc.movsd(RegPtr(kRegValueRegister, 8), v);
        return true;
    }
    case asBC_CpyRtoV4: {
        asmjit::x86::Gp v = m_cc.new_gp32("cpyrv4");
        m_cc.mov(v, RegPtr(kRegValueRegister, 4));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_CpyRtoV8: {
        asmjit::x86::Vec v = m_cc.new_xmm("cpyrv8");
        m_cc.movsd(v, RegPtr(kRegValueRegister, 8));
        m_cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), v);
        return true;
    }
    case asBC_CpyVtoG4: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("cpyvg4_p");
        asmjit::x86::Gp v = m_cc.new_gp32("cpyvg4_v");
        m_cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
        m_cc.mov(v, FpSlot(ReadBcSWordArg0(ip), 4));
        m_cc.mov(asmjit::x86::dword_ptr(p), v);
        return true;
    }
    case asBC_CpyGtoV4: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("cpygv4_p");
        asmjit::x86::Gp v = m_cc.new_gp32("cpygv4_v");
        m_cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
        m_cc.mov(v, asmjit::x86::dword_ptr(p));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_LoadRObjR: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("lrobjr");
        asmjit::Label ok = m_cc.new_label();
        m_cc.mov(p, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(p, p);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        m_cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg1(ip))));
        m_cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_LoadVObjR: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("lvobjr");
        m_cc.lea(p, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg1(ip))));
        m_cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_LoadThisR: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("lthisr");
        asmjit::Label ok = m_cc.new_label();
        m_cc.mov(p, FpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(p, p);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        m_cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg0(ip))));
        m_cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_ADDSi: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("addsi");
        asmjit::Label ok = m_cc.new_label();
        m_cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(p, p);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        m_cc.add(p, asmjit::imm(static_cast<std::int32_t>(ReadBcSWordArg0(ip))));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_RDSPtr: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("rdsptr");
        asmjit::Label ok = m_cc.new_label();
        m_cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(p, p);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        m_cc.mov(p, asmjit::x86::ptr(p, 0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_WRTV4: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("wrtv4_p");
        asmjit::x86::Gp v = m_cc.new_gp32("wrtv4_v");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.mov(v, FpSlot(ReadBcSWordArg0(ip), 4));
        m_cc.mov(asmjit::x86::dword_ptr(p), v);
        return true;
    }
    case asBC_WRTV8: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("wrtv8_p");
        asmjit::x86::Vec v = m_cc.new_xmm("wrtv8_v");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.movsd(v, FpSlot(ReadBcSWordArg0(ip), 8));
        m_cc.movsd(asmjit::x86::qword_ptr(p), v);
        return true;
    }
    case asBC_WRTV2: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("wrtv2_p");
        asmjit::x86::Gp v = m_cc.new_gp32("wrtv2_v");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.movzx(v, FpSlot(ReadBcSWordArg0(ip), 2));
        m_cc.mov(asmjit::x86::word_ptr(p), v.r16());
        return true;
    }
    case asBC_WRTV1: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("wrtv1_p");
        asmjit::x86::Gp v = m_cc.new_gp32("wrtv1_v");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.movzx(v, FpSlot(ReadBcSWordArg0(ip), 1));
        m_cc.mov(asmjit::x86::byte_ptr(p), v.r8());
        return true;
    }
    case asBC_RDR4: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("rdr4_p");
        asmjit::x86::Gp v = m_cc.new_gp32("rdr4_v");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.mov(v, asmjit::x86::dword_ptr(p));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_RDR8: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("rdr8_p");
        asmjit::x86::Vec v = m_cc.new_xmm("rdr8_v");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.movsd(v, asmjit::x86::qword_ptr(p));
        m_cc.movsd(FpSlot(ReadBcSWordArg0(ip), 8), v);
        return true;
    }
    case asBC_RDR2: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("rdr2_p");
        asmjit::x86::Gp v = m_cc.new_gp32("rdr2_v");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.movzx(v, asmjit::x86::word_ptr(p));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_RDR1: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("rdr1_p");
        asmjit::x86::Gp v = m_cc.new_gp32("rdr1_v");
        m_cc.mov(p, RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.movzx(v, asmjit::x86::byte_ptr(p));
        m_cc.mov(FpSlot(ReadBcSWordArg0(ip), 4), v);
        return true;
    }
    case asBC_LDV: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("ldv");
        m_cc.lea(p, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_LDG: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("ldg");
        m_cc.mov(p, asmjit::imm(ReadBcPtrArg(ip, 1)));
        m_cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), p);
        return true;
    }
    case asBC_OBJTYPE: {
        asmjit::x86::Gp objReg = m_cc.new_gp_ptr("objtype");
        m_cc.mov(objReg, asmjit::imm(ReadBcPtrArg(ip, 1)));
        m_cc.sub(m_spPtr, asmjit::imm(static_cast<std::int32_t>(kPtrBytes)));
        m_cc.mov(SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)), objReg);
        return true;
    }
    case asBC_TYPEID:
        m_cc.sub(m_spPtr, asmjit::imm(4));
        m_cc.mov(SpSlot(0, 4), asmjit::imm(ReadBcDWordArg(ip, 1)));
        return true;
    case asBC_CmpPtr: {
        asmjit::x86::Gp a = m_cc.new_gp_ptr("cmpp_a");
        asmjit::x86::Gp res = m_cc.new_gp32("cmpp_res");
        asmjit::x86::Gp tmp = m_cc.new_gp32("cmpp_tmp");
        m_cc.xor_(res, res);
        m_cc.mov(a, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.cmp(a, FpSlot(ReadBcSWordArg1(ip), static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.mov(tmp, asmjit::imm(-1));
        m_cc.cmovb(res, tmp);
        m_cc.mov(tmp, asmjit::imm(1));
        m_cc.cmova(res, tmp);
        m_cc.mov(RegPtr(kRegValueRegister, 4), res);
        return true;
    }
    case asBC_CHKREF: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("chkref_p");
        asmjit::Label ok = m_cc.new_label();
        m_cc.mov(p, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(p, p);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkRef),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        return true;
    }
    case asBC_ChkNullV: {
        asmjit::x86::Gp p = m_cc.new_gp_ptr("chknullv_p");
        asmjit::Label ok = m_cc.new_label();
        m_cc.mov(p, FpSlot(ReadBcSWordArg0(ip), static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(p, p);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkNullV),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        return true;
    }
    case asBC_ChkNullS: {
        const int off = static_cast<int>(ReadBcWordArg0(ip)) * static_cast<int>(kWordBytes);
        asmjit::x86::Gp p = m_cc.new_gp_ptr("chknulls_p");
        asmjit::Label ok = m_cc.new_label();
        m_cc.mov(p, SpSlot(off, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(p, p);
        m_cc.jnz(ok);
        EmitFlushSp();
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitChkNullS),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(ok);
        return true;
    }
    case asBC_Thiscall1: {
        const asDWORD funcId = ReadBcDWordArg(ip, 1);
        if (m_engine != nullptr && funcId < m_engine->scriptFunctions.GetLength()) {
            asCScriptFunction* callee = m_engine->scriptFunctions[funcId];
            if (callee != nullptr && TryEmitHl1Intrinsic(index, inst, callee)) {
                ++m_stats.intrinsicHits;
                return true;
            }
        }
        EmitFlushSp();
        asmjit::x86::Gp stop = m_cc.new_gp32("tc1_stop");
        asmjit::InvokeNode* call = nullptr;
        m_cc.invoke(asmjit::Out(call), asmjit::imm(&JitCallThiscall1),
                    asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
        call->set_arg(0, m_regsPtr);
        call->set_arg(1, asmjit::imm(ip));
        call->set_arg(2, asmjit::imm(funcId));
        call->set_ret(0, stop);
        EmitReturnIfNonZero(stop);
        EmitReloadRegs();
        return true;
    }
    default:
        return false;
    }
}

} // namespace hl::scripting::jit
