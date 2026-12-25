#include "scripting/jit/Emitter.h"

#include <vector>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

namespace direct_call_detail {

enum class ArgKind : std::uint8_t { I32 = 0, U32, I64, U64, F32, F64, Ptr };

bool ClassifyParamType(const asCDataType& dt, ArgKind& outKind, int& outStackWords) noexcept {
    if (dt.IsReference() || dt.IsObjectHandle()) {
        outKind = ArgKind::Ptr;
        outStackWords = kPtrWords;
        return true;
    }
    if (dt.IsObject() || dt.IsFuncdef() || dt.IsArrayType()) {
        return false;
    }
    if (dt.IsBooleanType()) {
        outKind = ArgKind::U32;
        outStackWords = 1;
        return true;
    }
    if (dt.IsEnumType() || dt.IsIntegerType()) {
        const int dw = dt.GetSizeInMemoryDWords();
        if (dw == 1) {
            outKind = ArgKind::I32;
            outStackWords = 1;
            return true;
        }
        if (dw == 2) {
            if constexpr (kPtrBytes == 4) {
                return false;
            }
            outKind = ArgKind::I64;
            outStackWords = 2;
            return true;
        }
        return false;
    }
    if (dt.IsUnsignedType()) {
        const int dw = dt.GetSizeInMemoryDWords();
        if (dw == 1) {
            outKind = ArgKind::U32;
            outStackWords = 1;
            return true;
        }
        if (dw == 2) {
            if constexpr (kPtrBytes == 4) {
                return false;
            }
            outKind = ArgKind::U64;
            outStackWords = 2;
            return true;
        }
        return false;
    }
    if (dt.IsFloatType()) {
        outKind = ArgKind::F32;
        outStackWords = 1;
        return true;
    }
    if (dt.IsDoubleType()) {
        outKind = ArgKind::F64;
        outStackWords = 2;
        return true;
    }
    return false;
}

enum class RetKind : std::uint8_t { Void = 0, Bool, I8, U8, I16, U16, I32, U32, I64, U64, F32, F64, Ref, Handle };

bool ClassifyReturnType(const asCDataType& dt, const asSSystemFunctionInterface& sys, RetKind& outKind) noexcept {
    if (dt.GetTokenType() == ttVoid && !dt.IsReference() && !dt.IsObjectHandle()) {
        outKind = RetKind::Void;
        return true;
    }
    if (dt.IsReference()) {
        outKind = RetKind::Ref;
        return true;
    }
    if (dt.IsObjectHandle()) {
        if (sys.returnAutoHandle) {
            return false;
        }
        outKind = RetKind::Handle;
        return true;
    }
    if (dt.IsObject() || dt.IsFuncdef() || dt.IsArrayType()) {
        return false;
    }
    if (dt.IsBooleanType()) {
        outKind = RetKind::Bool;
        return true;
    }
    if (dt.IsFloatType()) {
        outKind = RetKind::F32;
        return true;
    }
    if (dt.IsDoubleType()) {
        outKind = RetKind::F64;
        return true;
    }
    if (dt.IsEnumType() || dt.IsIntegerType() || dt.IsUnsignedType()) {
        const bool isSigned = dt.IsIntegerType() || dt.IsEnumType();
        const int sz = dt.GetSizeInMemoryBytes();
        if (sz == 1) {
            outKind = isSigned ? RetKind::I8 : RetKind::U8;
            return true;
        }
        if (sz == 2) {
            outKind = isSigned ? RetKind::I16 : RetKind::U16;
            return true;
        }
        if (sz == 4) {
            outKind = isSigned ? RetKind::I32 : RetKind::U32;
            return true;
        }
        if (sz == 8) {
            if constexpr (kPtrBytes == 4) {
                return false;
            }
            outKind = isSigned ? RetKind::I64 : RetKind::U64;
            return true;
        }
    }
    return false;
}

asmjit::TypeId AsmJitTypeForArg(ArgKind k) noexcept {
    switch (k) {
    case ArgKind::I32:
        return asmjit::TypeId::kInt32;
    case ArgKind::U32:
        return asmjit::TypeId::kUInt32;
    case ArgKind::I64:
        return asmjit::TypeId::kInt64;
    case ArgKind::U64:
        return asmjit::TypeId::kUInt64;
    case ArgKind::F32:
        return asmjit::TypeId::kFloat32;
    case ArgKind::F64:
        return asmjit::TypeId::kFloat64;
    case ArgKind::Ptr:
        return (kPtrBytes == 8) ? asmjit::TypeId::kUInt64 : asmjit::TypeId::kUInt32;
    }
    return asmjit::TypeId::kVoid;
}

asmjit::TypeId AsmJitTypeForRet(RetKind k) noexcept {
    switch (k) {
    case RetKind::Void:
        return asmjit::TypeId::kVoid;
    case RetKind::Bool:
    case RetKind::U8:
        return asmjit::TypeId::kUInt8;
    case RetKind::I8:
        return asmjit::TypeId::kInt8;
    case RetKind::U16:
        return asmjit::TypeId::kUInt16;
    case RetKind::I16:
        return asmjit::TypeId::kInt16;
    case RetKind::I32:
        return asmjit::TypeId::kInt32;
    case RetKind::U32:
        return asmjit::TypeId::kUInt32;
    case RetKind::I64:
        return asmjit::TypeId::kInt64;
    case RetKind::U64:
        return asmjit::TypeId::kUInt64;
    case RetKind::F32:
        return asmjit::TypeId::kFloat32;
    case RetKind::F64:
        return asmjit::TypeId::kFloat64;
    case RetKind::Ref:
    case RetKind::Handle:
        return (kPtrBytes == 8) ? asmjit::TypeId::kUInt64 : asmjit::TypeId::kUInt32;
    }
    return asmjit::TypeId::kVoid;
}

} // namespace direct_call_detail

bool JitEmitter::TryEmitDirectNativeCall(std::size_t index, const DecodedInst& inst, asCScriptFunction* callee) {
    (void)index;
    if (!m_config.directNativeCall || !m_config.directNativeNoThrow) {
        return false;
    }
    if (callee == nullptr || callee->funcType != asFUNC_SYSTEM || callee->sysFuncIntf == nullptr) {
        return false;
    }
    const asSSystemFunctionInterface& sys = *callee->sysFuncIntf;
    if (sys.func == nullptr || sys.takesObjByVal || sys.hostReturnInMemory || callee->DoesReturnOnStack() ||
        sys.returnAutoHandle || sys.cleanArgs.GetLength() != 0 || sys.baseOffset != 0 || sys.compositeOffset != 0 ||
        sys.auxiliary != nullptr) {
        return false;
    }
    for (asUINT i = 0; i < sys.paramAutoHandles.GetLength(); ++i) {
        if (sys.paramAutoHandles[i]) {
            return false;
        }
    }

    asmjit::CallConvId ccId = asmjit::CallConvId::kCDecl;
    bool hasObj = false;
    bool objFirst = false;
    switch (sys.callConv) {
    case ICC_CDECL:
        ccId = asmjit::CallConvId::kCDecl;
        break;
#if defined(_WIN32) && AS_PTR_SIZE == 1
    case ICC_STDCALL:
        ccId = asmjit::CallConvId::kStdCall;
        break;
    case ICC_THISCALL:
        ccId = asmjit::CallConvId::kThisCall;
        hasObj = true;
        objFirst = true;
        break;
#else
    case ICC_THISCALL:
        ccId = asmjit::CallConvId::kCDecl;
        hasObj = true;
        objFirst = true;
        break;
#endif
    case ICC_CDECL_OBJFIRST:
        ccId = asmjit::CallConvId::kCDecl;
        hasObj = true;
        objFirst = true;
        break;
    case ICC_CDECL_OBJLAST:
        ccId = asmjit::CallConvId::kCDecl;
        hasObj = true;
        objFirst = false;
        break;
    default:
        return false;
    }

    using namespace direct_call_detail;
    RetKind retKind = RetKind::Void;
    if (!ClassifyReturnType(callee->returnType, sys, retKind)) {
        return false;
    }

    const asUINT paramCount = callee->parameterTypes.GetLength();
    if (paramCount > 12) {
        return false;
    }
    std::vector<ArgKind> argKinds(paramCount);
    std::vector<int> argByteOffsets(paramCount);
    int curByteOff = hasObj ? static_cast<int>(kPtrBytes) : 0;
    for (asUINT i = 0; i < paramCount; ++i) {
        int words = 0;
        if (!ClassifyParamType(callee->parameterTypes[i], argKinds[i], words)) {
            return false;
        }
        argByteOffsets[i] = curByteOff;
        curByteOff += words * static_cast<int>(kWordBytes);
    }

    const asDWORD* ip = m_bc + inst.wordOffset;
    const asDWORD* nextIp = ip + inst.sizeWords;
    const asDWORD funcId = ReadBcDWordArg(ip, 1);

    asmjit::Label slowPath = m_cc.new_label();
    asmjit::Label done = m_cc.new_label();

    asmjit::x86::Gp objReg;
    if (hasObj) {
        objReg = m_cc.new_gp_ptr("dc_obj");
        m_cc.mov(objReg, SpSlot(0, static_cast<std::uint32_t>(kPtrBytes)));
        m_cc.test(objReg, objReg);
        m_cc.jz(slowPath);
    }

    asmjit::FuncSignature sig(ccId);
    sig.set_ret(AsmJitTypeForRet(retKind));
    if (hasObj && objFirst) {
        sig.add_arg(AsmJitTypeForArg(ArgKind::Ptr));
    }
    for (asUINT i = 0; i < paramCount; ++i) {
        sig.add_arg(AsmJitTypeForArg(argKinds[i]));
    }
    if (hasObj && !objFirst) {
        sig.add_arg(AsmJitTypeForArg(ArgKind::Ptr));
    }

    struct LoadedArg {
        ArgKind kind;
        asmjit::x86::Gp gp;
        asmjit::x86::Gp gpHi;
        asmjit::x86::Vec vec;
        bool isPair32 = false;
    };
    std::vector<LoadedArg> loaded(paramCount);
    for (asUINT i = 0; i < paramCount; ++i) {
        const int off = argByteOffsets[i];
        LoadedArg& la = loaded[i];
        la.kind = argKinds[i];
        switch (la.kind) {
        case ArgKind::I32:
        case ArgKind::U32:
            la.gp = m_cc.new_gp32("dc_a32");
            m_cc.mov(la.gp, SpSlot(off, 4));
            break;
        case ArgKind::I64:
        case ArgKind::U64:
            if constexpr (kPtrBytes == 8) {
                la.gp = m_cc.new_gp64("dc_a64");
                m_cc.mov(la.gp, SpSlot(off, 8));
            } else {
                la.gp = m_cc.new_gp32("dc_a64lo");
                la.gpHi = m_cc.new_gp32("dc_a64hi");
                m_cc.mov(la.gp, SpSlot(off, 4));
                m_cc.mov(la.gpHi, SpSlot(off + 4, 4));
                la.isPair32 = true;
            }
            break;
        case ArgKind::F32:
            la.vec = m_cc.new_xmm("dc_f32");
            m_cc.movss(la.vec, SpSlot(off, 4));
            break;
        case ArgKind::F64:
            la.vec = m_cc.new_xmm("dc_f64");
            m_cc.movsd(la.vec, SpSlot(off, 8));
            break;
        case ArgKind::Ptr:
            la.gp = m_cc.new_gp_ptr("dc_ptr");
            m_cc.mov(la.gp, SpSlot(off, static_cast<std::uint32_t>(kPtrBytes)));
            break;
        }
    }

    if (curByteOff > 0) {
        m_cc.add(m_spPtr, asmjit::imm(curByteOff));
    }
    EmitFlushSp();
    asmjit::x86::Gp ipReg = m_cc.new_gp_ptr("dc_ip");
    m_cc.mov(ipReg, asmjit::imm(ip));
    m_cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), ipReg);

    asmjit::InvokeNode* call = nullptr;
    m_cc.invoke(asmjit::Out(call), asmjit::imm(FuncPtrToUInt(sys.func)), sig);
    std::uint32_t argIdx = 0;
    if (hasObj && objFirst) {
        call->set_arg(argIdx++, objReg);
    }
    for (asUINT i = 0; i < paramCount; ++i) {
        const LoadedArg& la = loaded[i];
        if (la.kind == ArgKind::F32 || la.kind == ArgKind::F64) {
            call->set_arg(argIdx++, la.vec);
        } else if (la.isPair32) {
            // Pair splitting unsupported directly in single InvokeNode slot; bail out earlier for 64-bit int on x86.
            return false;
        } else {
            call->set_arg(argIdx++, la.gp);
        }
    }
    if (hasObj && !objFirst) {
        call->set_arg(argIdx++, objReg);
    }

    asmjit::x86::Gp retGp;
    asmjit::x86::Vec retVec;
    switch (retKind) {
    case RetKind::Void:
        break;
    case RetKind::Bool:
    case RetKind::U8:
    case RetKind::I8:
    case RetKind::U16:
    case RetKind::I16:
    case RetKind::I32:
    case RetKind::U32:
        retGp = m_cc.new_gp32("dc_ret32");
        call->set_ret(0, retGp);
        break;
    case RetKind::I64:
    case RetKind::U64:
        if constexpr (kPtrBytes == 8) {
            retGp = m_cc.new_gp64("dc_ret64");
            call->set_ret(0, retGp);
        } else {
            return false;
        }
        break;
    case RetKind::F32:
    case RetKind::F64:
        retVec = m_cc.new_xmm("dc_retf");
        call->set_ret(0, retVec);
        break;
    case RetKind::Ref:
    case RetKind::Handle:
        retGp = m_cc.new_gp_ptr("dc_retp");
        call->set_ret(0, retGp);
        break;
    }

    asmjit::x86::Gp nextIpReg = m_cc.new_gp_ptr("dc_nextip");
    m_cc.mov(nextIpReg, asmjit::imm(nextIp));
    m_cc.mov(RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)), nextIpReg);

    asmjit::x86::Gp ctx = m_cc.new_gp_ptr("dc_ctx");
    m_cc.mov(ctx, RegPtr(kRegCtx, static_cast<std::uint32_t>(kPtrBytes)));
    m_cc.cmp(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStatus)), asmjit::imm(asEXECUTION_ACTIVE));
    m_cc.jne(m_exitLabel);

    switch (retKind) {
    case RetKind::Void:
        break;
    case RetKind::Bool:
    case RetKind::U8:
        m_cc.movzx(retGp, retGp.r8());
        m_cc.mov(RegPtr(kRegValueRegister, 4), retGp);
        m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case RetKind::I8:
        m_cc.movsx(retGp, retGp.r8());
        m_cc.mov(RegPtr(kRegValueRegister, 4), retGp);
        m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case RetKind::U16:
        m_cc.movzx(retGp, retGp.r16());
        m_cc.mov(RegPtr(kRegValueRegister, 4), retGp);
        m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case RetKind::I16:
        m_cc.movsx(retGp, retGp.r16());
        m_cc.mov(RegPtr(kRegValueRegister, 4), retGp);
        m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case RetKind::I32:
    case RetKind::U32:
        m_cc.mov(RegPtr(kRegValueRegister, 4), retGp);
        m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case RetKind::I64:
    case RetKind::U64:
        m_cc.mov(RegPtr(kRegValueRegister, 8), retGp);
        break;
    case RetKind::F32:
        m_cc.movss(RegPtr(kRegValueRegister, 4), retVec);
        m_cc.mov(RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
        break;
    case RetKind::F64:
        m_cc.movsd(RegPtr(kRegValueRegister, 8), retVec);
        break;
    case RetKind::Ref: {
        asmjit::x86::Gp typeReg = m_cc.new_gp_ptr("dc_rtype");
        m_cc.mov(typeReg, asmjit::imm(callee->returnType.GetTypeInfo()));
        m_cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), typeReg);
        m_cc.mov(RegPtr(kRegValueRegister, static_cast<std::uint32_t>(kPtrBytes)), retGp);
        break;
    }
    case RetKind::Handle: {
        asmjit::x86::Gp typeReg = m_cc.new_gp_ptr("dc_htype");
        m_cc.mov(typeReg, asmjit::imm(callee->returnType.GetTypeInfo()));
        m_cc.mov(RegPtr(kRegObjectType, static_cast<std::uint32_t>(kPtrBytes)), typeReg);
        m_cc.mov(RegPtr(kRegObjectRegister, static_cast<std::uint32_t>(kPtrBytes)), retGp);
        break;
    }
    }

    if (m_config.backedgeSuspendPoll && !m_config.ignoreSuspend) {
        asmjit::Label noSusp = m_cc.new_label();
        m_cc.cmp(RegPtr(kRegDoProcessSuspend, 1), asmjit::imm(0));
        m_cc.je(noSusp);
        m_cc.cmp(asmjit::x86::byte_ptr(ctx, static_cast<std::int32_t>(kCtxDoSuspend)), asmjit::imm(0));
        m_cc.je(noSusp);
        m_cc.mov(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStatus)),
                 asmjit::imm(asEXECUTION_SUSPENDED));
        m_cc.jmp(m_exitLabel);
        m_cc.bind(noSusp);
    }

    if (hasObj) {
        m_cc.jmp(done);
        m_cc.bind(slowPath);
        EmitSysFuncSlowPath(ip, funcId, done);
    }
    m_cc.bind(done);
    return true;
}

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
            if (callee != nullptr && TryEmitDirectNativeCall(index, inst, callee)) {
                ++m_stats.directNativeCalls;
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
