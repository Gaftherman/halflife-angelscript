#include "scripting/jit/ir/SsaIr.h"

#include <climits>
#include <functional>
#include <unordered_map>
#include <unordered_set>

#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/ContextLayout.h"
#include "scripting/jit/JitExecObserver.h"

namespace hl::scripting::jit::ir {

namespace ssa_lower_detail {

struct SignedDivMagic {
    std::int32_t multiplier = 0;
    int shift = 0;
};

SignedDivMagic ComputeSignedDivMagic(std::int32_t d) noexcept {
    constexpr std::uint32_t kTwo31 = 0x80000000u;
    const std::uint32_t ad = (d < 0) ? (0u - static_cast<std::uint32_t>(d)) : static_cast<std::uint32_t>(d);
    const std::uint32_t t = kTwo31 + (static_cast<std::uint32_t>(d) >> 31);
    const std::uint32_t anc = t - 1u - (t % ad);
    int p = 31;
    std::uint32_t q1 = kTwo31 / anc;
    std::uint32_t r1 = kTwo31 - q1 * anc;
    std::uint32_t q2 = kTwo31 / ad;
    std::uint32_t r2 = kTwo31 - q2 * ad;
    std::uint32_t delta = 0;
    do {
        ++p;
        q1 = 2u * q1;
        r1 = 2u * r1;
        if (r1 >= anc) {
            ++q1;
            r1 -= anc;
        }
        q2 = 2u * q2;
        r2 = 2u * r2;
        if (r2 >= ad) {
            ++q2;
            r2 -= ad;
        }
        delta = ad - r2;
    } while (p < 64 && (q1 < delta || (q1 == delta && r1 == 0u)));
    const std::uint32_t mag = q2 + 1u;
    const std::int32_t signedMag = (d < 0) ? static_cast<std::int32_t>(0u - mag) : static_cast<std::int32_t>(mag);
    return SignedDivMagic{signedMag, p - 32};
}

struct ColdStub {
    asmjit::Label label;
    std::function<void()> emit;
};

struct LowerCtx {
    asmjit::x86::Compiler& cc;
    const IrFunction& fn;
    const JitConfig& config;
    asmjit::x86::Gp regsPtr;
    asmjit::x86::Gp jitArg;
    asmjit::x86::Gp fpPtr;
    asmjit::x86::Gp spPtr;
    asmjit::x86::Gp pollCounter;
    bool hasPollCounter = false;
    asmjit::Label exitLabel;
    std::vector<asmjit::Label> blockLabels;
    std::vector<ColdStub> coldStubs;
    std::unordered_map<ValueId, asmjit::x86::Gp> gpVals;
    std::unordered_map<ValueId, asmjit::x86::Vec> xmmVals;
    std::unordered_map<ValueId, IrType> valTypes;
    std::unordered_map<ValueId, std::int64_t> constInts;
    std::unordered_set<ValueId> immFolded;
    std::unordered_map<ValueId, const IrInst*> defInsts;

    asmjit::x86::Mem RegPtr(std::size_t off, std::uint32_t sz) noexcept {
        return asmjit::x86::ptr(regsPtr, static_cast<std::int32_t>(off), sz);
    }

    asmjit::x86::Mem FpSlot(short off, std::uint32_t sz) noexcept {
        return asmjit::x86::ptr(fpPtr, -static_cast<std::int32_t>(off) * static_cast<std::int32_t>(kWordBytes), sz);
    }

    asmjit::Label AddCold(std::function<void()> fnEmit) {
        asmjit::Label l = cc.new_label();
        coldStubs.push_back({l, std::move(fnEmit)});
        return l;
    }

    void SyncFrameState(const FrameState& fs) {
        for (const auto& [slot, val] : fs.liveSlots) {
            auto tit = valTypes.find(val);
            if (tit == valTypes.end()) {
                continue;
            }
            if (tit->second == IrType::F32) {
                auto it = xmmVals.find(val);
                if (it != xmmVals.end()) {
                    cc.movss(FpSlot(slot, 4), it->second);
                }
            } else if (tit->second == IrType::Ptr) {
                auto it = gpVals.find(val);
                if (it != gpVals.end()) {
                    cc.mov(FpSlot(slot, static_cast<std::uint32_t>(kPtrBytes)), it->second);
                }
            } else {
                auto it = gpVals.find(val);
                if (it != gpVals.end()) {
                    cc.mov(FpSlot(slot, 4), it->second);
                }
            }
        }
        cc.mov(RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), fpPtr);
        cc.mov(RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), spPtr);
    }

    bool HasPhiMoves(BlockId fromBlk, BlockId toBlk) const noexcept {
        const IrBlock& dst = fn.blocks[toBlk];
        for (const auto& ins : dst.insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.op != IrOp::Phi) {
                break;
            }
            for (const auto& [pb, pv] : ins.phiIn) {
                if (pb == fromBlk && pv != ins.id) {
                    return true;
                }
            }
        }
        return false;
    }

    void EmitPhiMoves(BlockId fromBlk, BlockId toBlk) {
        const IrBlock& dst = fn.blocks[toBlk];
        struct CopyPair {
            IrType type;
            ValueId dstVal;
            ValueId srcVal;
            asmjit::x86::Gp tmpGp;
            asmjit::x86::Vec tmpXmm;
            bool srcIsTemp = false;
        };
        std::vector<CopyPair> copies;
        for (const auto& ins : dst.insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.op != IrOp::Phi) {
                break;
            }
            for (const auto& [pb, pv] : ins.phiIn) {
                if (pb == fromBlk && pv != ins.id) {
                    CopyPair cp;
                    cp.type = ins.type;
                    cp.dstVal = ins.id;
                    cp.srcVal = pv;
                    copies.push_back(cp);
                    break;
                }
            }
        }
        if (copies.empty()) {
            return;
        }
        auto emitOne = [&](const CopyPair& cp) {
            if (cp.type == IrType::F32) {
                cc.movaps(xmmVals.at(cp.dstVal), cp.srcIsTemp ? cp.tmpXmm : xmmVals.at(cp.srcVal));
            } else {
                cc.mov(gpVals.at(cp.dstVal), cp.srcIsTemp ? cp.tmpGp : gpVals.at(cp.srcVal));
            }
        };
        // Emit acyclic moves directly; break remaining cycles with one temp register per cycle.
        while (!copies.empty()) {
            std::size_t readyIdx = copies.size();
            for (std::size_t i = 0; i < copies.size(); ++i) {
                bool blocked = false;
                for (std::size_t j = 0; j < copies.size(); ++j) {
                    if (i != j && !copies[j].srcIsTemp && copies[j].srcVal == copies[i].dstVal) {
                        blocked = true;
                        break;
                    }
                }
                if (!blocked) {
                    readyIdx = i;
                    break;
                }
            }
            if (readyIdx < copies.size()) {
                emitOne(copies[readyIdx]);
                copies.erase(copies.begin() + static_cast<std::ptrdiff_t>(readyIdx));
                continue;
            }
            const ValueId savedVal = copies[0].dstVal;
            const IrType savedType = copies[0].type;
            asmjit::x86::Gp savedGp;
            asmjit::x86::Vec savedXmm;
            if (savedType == IrType::F32) {
                savedXmm = cc.new_xmm("phi_tf");
                cc.movaps(savedXmm, xmmVals.at(savedVal));
            } else if (savedType == IrType::Ptr) {
                savedGp = cc.new_gp_ptr("phi_tp");
                cc.mov(savedGp, gpVals.at(savedVal));
            } else {
                savedGp = cc.new_gp32("phi_ti");
                cc.mov(savedGp, gpVals.at(savedVal));
            }
            for (auto& cp : copies) {
                if (!cp.srcIsTemp && cp.srcVal == savedVal) {
                    cp.srcIsTemp = true;
                    cp.tmpGp = savedGp;
                    cp.tmpXmm = savedXmm;
                }
            }
        }
    }

    void EmitFloatCmpBranch(IrCmpPred pred, const asmjit::x86::Vec& a, const asmjit::x86::Vec& b,
                            const asmjit::Label& trueLbl, const asmjit::Label& falseLbl) {
        cc.ucomiss(a, b);
        switch (pred) {
        case IrCmpPred::Fgt:
            cc.jp(trueLbl);
            cc.ja(trueLbl);
            cc.jmp(falseLbl);
            break;
        case IrCmpPred::Fle:
            cc.jp(falseLbl);
            cc.jbe(trueLbl);
            cc.jmp(falseLbl);
            break;
        case IrCmpPred::Flt:
            cc.jp(falseLbl);
            cc.jb(trueLbl);
            cc.jmp(falseLbl);
            break;
        case IrCmpPred::Fge:
            cc.jp(trueLbl);
            cc.jae(trueLbl);
            cc.jmp(falseLbl);
            break;
        case IrCmpPred::Feq:
            cc.jp(falseLbl);
            cc.je(trueLbl);
            cc.jmp(falseLbl);
            break;
        case IrCmpPred::Fne:
        default:
            cc.jp(trueLbl);
            cc.jne(trueLbl);
            cc.jmp(falseLbl);
            break;
        }
    }

    void EmitIntOrPtrCmpBranch(IrCmpPred pred, const asmjit::x86::Gp& a, const asmjit::x86::Gp& b,
                               const asmjit::Label& trueLbl, const asmjit::Label& falseLbl) {
        cc.cmp(a, b);
        EmitCondJmpFromPred(pred, trueLbl, falseLbl);
    }

    void EmitIntCmpBranchImm(IrCmpPred pred, const asmjit::x86::Gp& a, std::int32_t immVal,
                             const asmjit::Label& trueLbl, const asmjit::Label& falseLbl) {
        cc.cmp(a, asmjit::imm(immVal));
        EmitCondJmpFromPred(pred, trueLbl, falseLbl);
    }

    void EmitCondJmpFromPred(IrCmpPred pred, const asmjit::Label& trueLbl, const asmjit::Label& falseLbl) {
        switch (pred) {
        case IrCmpPred::Eq:
            cc.je(trueLbl);
            break;
        case IrCmpPred::Ne:
            cc.jne(trueLbl);
            break;
        case IrCmpPred::Slt:
            cc.jl(trueLbl);
            break;
        case IrCmpPred::Sle:
            cc.jle(trueLbl);
            break;
        case IrCmpPred::Sgt:
            cc.jg(trueLbl);
            break;
        case IrCmpPred::Sge:
            cc.jge(trueLbl);
            break;
        case IrCmpPred::Ult:
            cc.jb(trueLbl);
            break;
        case IrCmpPred::Ule:
            cc.jbe(trueLbl);
            break;
        case IrCmpPred::Ugt:
            cc.ja(trueLbl);
            break;
        case IrCmpPred::Uge:
        default:
            cc.jae(trueLbl);
            break;
        }
        cc.jmp(falseLbl);
    }

    void EmitCmpBool(IrCmpPred pred, ValueId lhs, ValueId rhs, const asmjit::x86::Gp& dst) {
        const IrType ty = valTypes.at(lhs);
        if (ty == IrType::F32) {
            asmjit::Label tLbl = cc.new_label();
            asmjit::Label fLbl = cc.new_label();
            asmjit::Label dLbl = cc.new_label();
            EmitFloatCmpBranch(pred, xmmVals.at(lhs), xmmVals.at(rhs), tLbl, fLbl);
            cc.bind(tLbl);
            cc.mov(dst, asmjit::imm(1));
            cc.jmp(dLbl);
            cc.bind(fLbl);
            cc.xor_(dst, dst);
            cc.bind(dLbl);
            return;
        }
        cc.xor_(dst, dst);
        if (immFolded.count(rhs) != 0) {
            cc.cmp(gpVals.at(lhs), asmjit::imm(static_cast<std::int32_t>(constInts.at(rhs))));
        } else {
            cc.cmp(gpVals.at(lhs), gpVals.at(rhs));
        }
        switch (pred) {
        case IrCmpPred::Eq:
            cc.sete(dst.r8());
            break;
        case IrCmpPred::Ne:
            cc.setne(dst.r8());
            break;
        case IrCmpPred::Slt:
            cc.setl(dst.r8());
            break;
        case IrCmpPred::Sle:
            cc.setle(dst.r8());
            break;
        case IrCmpPred::Sgt:
            cc.setg(dst.r8());
            break;
        case IrCmpPred::Sge:
            cc.setge(dst.r8());
            break;
        case IrCmpPred::Ult:
            cc.setb(dst.r8());
            break;
        case IrCmpPred::Ule:
            cc.setbe(dst.r8());
            break;
        case IrCmpPred::Ugt:
            cc.seta(dst.r8());
            break;
        case IrCmpPred::Uge:
        default:
            cc.setae(dst.r8());
            break;
        }
    }
};

} // namespace ssa_lower_detail

bool LowerSsaToAsmJit(asmjit::x86::Compiler& cc, const IrFunction& fn, const FunctionAnalysis& analysis,
                      const JitConfig& config, const CpuCapabilities& caps, JitCompilerStats& stats,
                      std::uint32_t codeGeneration) {
    (void)analysis;
    (void)caps;
    (void)stats;
#if !(defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER)
    (void)codeGeneration;
#endif
    if (fn.blocks.empty() || fn.idom.size() != fn.blocks.size()) {
        return false;
    }

    ssa_lower_detail::LowerCtx lctx{cc, fn, config};
    lctx.blockLabels.resize(fn.blocks.size());
    for (std::size_t i = 0; i < fn.blocks.size(); ++i) {
        lctx.blockLabels[i] = cc.new_label();
    }
    lctx.exitLabel = cc.new_label();

    asmjit::FuncNode* fnNode = cc.add_func(asmjit::FuncSignature::build<void, asSVMRegisters*, asPWORD>());
    lctx.regsPtr = cc.new_gp_ptr("ssa_regs");
    lctx.jitArg = cc.new_gp_ptr("ssa_arg");
    lctx.fpPtr = cc.new_gp_ptr("ssa_fp");
    lctx.spPtr = cc.new_gp_ptr("ssa_sp");
    fnNode->set_arg(0, lctx.regsPtr);
    fnNode->set_arg(1, lctx.jitArg);

    cc.mov(lctx.fpPtr, lctx.RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)));
    cc.mov(lctx.spPtr, lctx.RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)));

    const asDWORD pollStride = config.backedgePollStride > 0u ? config.backedgePollStride : 1u;
    bool needsPollCounter = false;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (!ins.isDead && ins.op == IrOp::SuspendPoll) {
                needsPollCounter = true;
                break;
            }
        }
        if (needsPollCounter) {
            break;
        }
    }
    if (needsPollCounter) {
        lctx.pollCounter = cc.new_gp32("ssa_pcnt");
        cc.mov(lctx.pollCounter, asmjit::imm(pollStride));
        lctx.hasPollCounter = true;
    }

    asmjit::Label declineExitLabel = cc.new_label();
    asmjit::Label declineEntry = lctx.AddCold([&lctx, declineExitLabel]() {
        lctx.cc.add(lctx.RegPtr(kRegProgramPointer, static_cast<std::uint32_t>(kPtrBytes)),
                    asmjit::imm(static_cast<std::int32_t>((1u + kPtrWords) * kWordBytes)));
        lctx.cc.jmp(declineExitLabel);
    });

    // Record metadata and identify ConstI32 values foldable into immediate operands.
    std::unordered_map<ValueId, bool> canFoldImm;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead || ins.id == kInvalidValue) {
                continue;
            }
            lctx.valTypes[ins.id] = ins.type;
            lctx.defInsts[ins.id] = &ins;
            if (ins.op == IrOp::ConstI32) {
                lctx.constInts[ins.id] = ins.imm;
                canFoldImm[ins.id] = true;
            }
        }
    }
    auto disallowImm = [&](ValueId v) {
        auto it = canFoldImm.find(v);
        if (it != canFoldImm.end()) {
            it->second = false;
        }
    };
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead) {
                continue;
            }
            for (const auto& [pb, pv] : ins.phiIn) {
                (void)pb;
                disallowImm(pv);
            }
            if (ins.hasFrameState) {
                for (const auto& [slot, lv] : ins.frameState.liveSlots) {
                    (void)slot;
                    disallowImm(lv);
                }
            }
            const bool rhsImmOk =
                (ins.op == IrOp::AddI32 || ins.op == IrOp::SubI32 || ins.op == IrOp::MulI32 || ins.op == IrOp::AndI32 ||
                 ins.op == IrOp::OrI32 || ins.op == IrOp::XorI32 || ins.op == IrOp::ShlI32 || ins.op == IrOp::ShrI32 ||
                 ins.op == IrOp::SarI32 || ins.op == IrOp::Cmp);
            for (std::size_t ai = 0; ai < ins.args.size(); ++ai) {
                const ValueId a = ins.args[ai];
                if (ai == 1 && rhsImmOk) {
                    if (ins.op == IrOp::Cmp && lctx.valTypes.at(ins.args[0]) != IrType::I32) {
                        disallowImm(a);
                    }
                    continue;
                }
                if (ai == 1 && (ins.op == IrOp::DivI32 || ins.op == IrOp::ModI32)) {
                    auto cit = lctx.constInts.find(a);
                    if (cit != lctx.constInts.end()) {
                        const std::int32_t d = static_cast<std::int32_t>(cit->second);
                        if (d != 0 && d != 1 && d != -1 && d != INT_MIN) {
                            continue;
                        }
                    }
                }
                disallowImm(a);
            }
        }
    }
    for (const auto& [vid, ok] : canFoldImm) {
        if (ok) {
            lctx.immFolded.insert(vid);
        }
    }

    // Pre-allocate one virtual register per non-folded live SSA ValueId.
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead || ins.id == kInvalidValue || lctx.immFolded.count(ins.id) != 0) {
                continue;
            }
            if (ins.type == IrType::F32) {
                lctx.xmmVals[ins.id] = cc.new_xmm("sv_f");
            } else if (ins.type == IrType::Ptr) {
                lctx.gpVals[ins.id] = cc.new_gp_ptr("sv_p");
            } else if (ins.type == IrType::I32) {
                lctx.gpVals[ins.id] = cc.new_gp32("sv_i");
            } else {
                return false;
            }
        }
    }

    std::unordered_map<BlockId, const SsaReductionLoop*> reductionByPreheader;
    if (caps.hasSse2) {
        for (const auto& rl : fn.reductionLoops) {
            reductionByPreheader[rl.preheader] = &rl;
        }
    }

    // Track single-use Cmp instructions directly fused into BranchCond.
    std::unordered_map<ValueId, std::size_t> useCount;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead) {
                continue;
            }
            for (ValueId a : ins.args) {
                ++useCount[a];
            }
            for (const auto& [pb, pv] : ins.phiIn) {
                (void)pb;
                ++useCount[pv];
            }
        }
    }
    std::unordered_set<ValueId> fusedCmps;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (!ins.isDead && ins.op == IrOp::BranchCond && ins.args.size() == 1) {
                auto dit = lctx.defInsts.find(ins.args[0]);
                if (dit != lctx.defInsts.end() && dit->second->op == IrOp::Cmp && useCount[ins.args[0]] == 1) {
                    fusedCmps.insert(ins.args[0]);
                }
            }
        }
    }

    for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
        if (fn.idom[bi] == kInvalidBlock) {
            continue;
        }
        const IrBlock& blk = fn.blocks[bi];
        cc.bind(lctx.blockLabels[bi]);
        if (bi == 0 && blk.insts.size() >= 1 && blk.insts[0].op != IrOp::OsrDispatch && blk.osrJitArg != 0) {
            cc.cmp(lctx.jitArg, asmjit::imm(blk.osrJitArg));
            cc.jne(declineEntry);
        }
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        if (bi == 0 && (blk.insts.empty() || blk.insts[0].op != IrOp::OsrDispatch)) {
            asmjit::InvokeNode* obsCall = nullptr;
            cc.invoke(asmjit::Out(obsCall), asmjit::imm(&RecordExecEventThunk),
                      asmjit::FuncSignature::build<void, std::uint32_t, asIScriptFunction*, std::uint32_t,
                                                   std::uint32_t, std::uint32_t>());
            obsCall->set_arg(0, asmjit::imm(static_cast<std::uint32_t>(JitExecEventKind::Tier2Entry)));
            obsCall->set_arg(1, asmjit::imm(fn.func));
            obsCall->set_arg(2, asmjit::imm(codeGeneration));
            obsCall->set_arg(3, asmjit::imm(1u));
            obsCall->set_arg(4, asmjit::imm(0u));
        }
#endif
        for (const auto& ins : blk.insts) {
            if (ins.isDead || ins.op == IrOp::Phi) {
                continue;
            }
            if (fusedCmps.count(ins.id) != 0 || lctx.immFolded.count(ins.id) != 0) {
                continue;
            }
            switch (ins.op) {
            case IrOp::ConstI32:
                cc.mov(lctx.gpVals.at(ins.id), asmjit::imm(static_cast<std::int32_t>(ins.imm)));
                break;
            case IrOp::ConstF32: {
                asmjit::x86::Gp bits = cc.new_gp32("ssa_cf_b");
                cc.mov(bits, asmjit::imm(static_cast<std::uint32_t>(ins.imm)));
                cc.movd(lctx.xmmVals.at(ins.id), bits);
                break;
            }
            case IrOp::ConstPtr:
                cc.mov(lctx.gpVals.at(ins.id), asmjit::imm(static_cast<asPWORD>(ins.imm)));
                break;
            case IrOp::LoadSlot32:
                if (ins.type == IrType::F32) {
                    cc.movss(lctx.xmmVals.at(ins.id), lctx.FpSlot(static_cast<short>(ins.imm), 4));
                } else {
                    cc.mov(lctx.gpVals.at(ins.id), lctx.FpSlot(static_cast<short>(ins.imm), 4));
                }
                break;
            case IrOp::LoadSlotPtr:
                cc.mov(lctx.gpVals.at(ins.id),
                       lctx.FpSlot(static_cast<short>(ins.imm), static_cast<std::uint32_t>(kPtrBytes)));
                break;
            case IrOp::AddI32:
            case IrOp::SubI32:
            case IrOp::MulI32:
            case IrOp::AndI32:
            case IrOp::OrI32:
            case IrOp::XorI32: {
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                if (lctx.immFolded.count(ins.args[1]) != 0) {
                    const std::int32_t rv = static_cast<std::int32_t>(lctx.constInts.at(ins.args[1]));
                    if (ins.op == IrOp::MulI32) {
                        cc.imul(dst, lctx.gpVals.at(ins.args[0]), asmjit::imm(rv));
                    } else {
                        cc.mov(dst, lctx.gpVals.at(ins.args[0]));
                        if (ins.op == IrOp::AddI32) {
                            cc.add(dst, asmjit::imm(rv));
                        } else if (ins.op == IrOp::SubI32) {
                            cc.sub(dst, asmjit::imm(rv));
                        } else if (ins.op == IrOp::AndI32) {
                            cc.and_(dst, asmjit::imm(rv));
                        } else if (ins.op == IrOp::OrI32) {
                            cc.or_(dst, asmjit::imm(rv));
                        } else {
                            cc.xor_(dst, asmjit::imm(rv));
                        }
                    }
                    break;
                }
                cc.mov(dst, lctx.gpVals.at(ins.args[0]));
                const asmjit::x86::Gp& rhs = lctx.gpVals.at(ins.args[1]);
                if (ins.op == IrOp::AddI32) {
                    cc.add(dst, rhs);
                } else if (ins.op == IrOp::SubI32) {
                    cc.sub(dst, rhs);
                } else if (ins.op == IrOp::MulI32) {
                    cc.imul(dst, rhs);
                } else if (ins.op == IrOp::AndI32) {
                    cc.and_(dst, rhs);
                } else if (ins.op == IrOp::OrI32) {
                    cc.or_(dst, rhs);
                } else {
                    cc.xor_(dst, rhs);
                }
                break;
            }
            case IrOp::ShlI32:
            case IrOp::ShrI32:
            case IrOp::SarI32: {
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                cc.mov(dst, lctx.gpVals.at(ins.args[0]));
                if (lctx.immFolded.count(ins.args[1]) != 0) {
                    const std::uint32_t sh = static_cast<std::uint32_t>(lctx.constInts.at(ins.args[1])) & 31u;
                    if (ins.op == IrOp::ShlI32) {
                        cc.shl(dst, asmjit::imm(sh));
                    } else if (ins.op == IrOp::ShrI32) {
                        cc.shr(dst, asmjit::imm(sh));
                    } else {
                        cc.sar(dst, asmjit::imm(sh));
                    }
                    break;
                }
                asmjit::x86::Gp cnt = cc.new_gp32("ssa_shc");
                cc.mov(cnt, lctx.gpVals.at(ins.args[1]));
                if (ins.op == IrOp::ShlI32) {
                    cc.shl(dst, cnt);
                } else if (ins.op == IrOp::ShrI32) {
                    cc.shr(dst, cnt);
                } else {
                    cc.sar(dst, cnt);
                }
                break;
            }
            case IrOp::BitcastI32ToF32:
                cc.movd(lctx.xmmVals.at(ins.id), lctx.gpVals.at(ins.args[0]));
                break;
            case IrOp::BitcastF32ToI32:
                cc.movd(lctx.gpVals.at(ins.id), lctx.xmmVals.at(ins.args[0]));
                break;
            case IrOp::NegI32:
                cc.mov(lctx.gpVals.at(ins.id), lctx.gpVals.at(ins.args[0]));
                cc.neg(lctx.gpVals.at(ins.id));
                break;
            case IrOp::NotI32:
                cc.mov(lctx.gpVals.at(ins.id), lctx.gpVals.at(ins.args[0]));
                cc.not_(lctx.gpVals.at(ins.id));
                break;
            case IrOp::Sext8:
                cc.movsx(lctx.gpVals.at(ins.id), lctx.gpVals.at(ins.args[0]).r8());
                break;
            case IrOp::Sext16:
                cc.movsx(lctx.gpVals.at(ins.id), lctx.gpVals.at(ins.args[0]).r16());
                break;
            case IrOp::Zext8:
                cc.movzx(lctx.gpVals.at(ins.id), lctx.gpVals.at(ins.args[0]).r8());
                break;
            case IrOp::Zext16:
                cc.movzx(lctx.gpVals.at(ins.id), lctx.gpVals.at(ins.args[0]).r16());
                break;
            case IrOp::DivI32:
            case IrOp::ModI32: {
                const asmjit::x86::Gp& lhs = lctx.gpVals.at(ins.args[0]);
                const asmjit::x86::Gp& rhs = lctx.gpVals.at(ins.args[1]);
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                const FrameState fs = ins.frameState;
                auto cit = lctx.constInts.find(ins.args[1]);
                if (cit != lctx.constInts.end()) {
                    const std::int32_t d = static_cast<std::int32_t>(cit->second);
                    if (d != 0 && d != 1 && d != -1 && d != INT_MIN) {
                        const ssa_lower_detail::SignedDivMagic mg = ssa_lower_detail::ComputeSignedDivMagic(d);
                        asmjit::x86::Gp hi = cc.new_gp32("ssa_md_hi");
                        asmjit::x86::Gp lo = cc.new_gp32("ssa_md_lo");
                        asmjit::x86::Gp mul = cc.new_gp32("ssa_md_m");
                        asmjit::x86::Gp sgn = cc.new_gp32("ssa_md_s");
                        cc.mov(lo, lhs);
                        cc.mov(mul, asmjit::imm(mg.multiplier));
                        cc.imul(hi, lo, mul);
                        if (d > 0 && mg.multiplier < 0) {
                            cc.add(hi, lhs);
                        } else if (d < 0 && mg.multiplier > 0) {
                            cc.sub(hi, lhs);
                        }
                        if (mg.shift > 0) {
                            cc.sar(hi, asmjit::imm(mg.shift));
                        }
                        cc.mov(sgn, hi);
                        cc.shr(sgn, asmjit::imm(31));
                        cc.add(hi, sgn);
                        if (ins.op == IrOp::DivI32) {
                            cc.mov(dst, hi);
                        } else {
                            asmjit::x86::Gp prod = cc.new_gp32("ssa_md_p");
                            cc.imul(prod, hi, asmjit::imm(d));
                            cc.mov(dst, lhs);
                            cc.sub(dst, prod);
                        }
                        break;
                    }
                }
                asmjit::Label ok = cc.new_label();
                asmjit::Label norm = cc.new_label();
                asmjit::Label dz = lctx.AddCold([&lctx, fs]() {
                    lctx.SyncFrameState(fs);
                    asmjit::InvokeNode* c = nullptr;
                    lctx.cc.invoke(asmjit::Out(c), asmjit::imm(&JitDivZero),
                                   asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    c->set_arg(0, lctx.regsPtr);
                    c->set_arg(1, asmjit::imm(fs.bcIp));
                    lctx.cc.jmp(lctx.exitLabel);
                });
                asmjit::Label ov = lctx.AddCold([&lctx, fs]() {
                    lctx.SyncFrameState(fs);
                    asmjit::InvokeNode* c = nullptr;
                    lctx.cc.invoke(asmjit::Out(c), asmjit::imm(&JitDivOverflow),
                                   asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    c->set_arg(0, lctx.regsPtr);
                    c->set_arg(1, asmjit::imm(fs.bcIp));
                    lctx.cc.jmp(lctx.exitLabel);
                });
                cc.test(rhs, rhs);
                cc.jz(dz);
                cc.bind(ok);
                cc.cmp(rhs, asmjit::imm(-1));
                cc.jne(norm);
                cc.cmp(lhs, asmjit::imm(INT_MIN));
                cc.je(ov);
                cc.bind(norm);
                asmjit::x86::Gp q = cc.new_gp32("ssa_q");
                asmjit::x86::Gp r = cc.new_gp32("ssa_r");
                cc.mov(q, lhs);
                cc.cdq(r, q);
                cc.idiv(r, q, rhs);
                cc.mov(dst, ins.op == IrOp::DivI32 ? q : r);
                break;
            }
            case IrOp::DivU32:
            case IrOp::ModU32: {
                const asmjit::x86::Gp& lhs = lctx.gpVals.at(ins.args[0]);
                const asmjit::x86::Gp& rhs = lctx.gpVals.at(ins.args[1]);
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                const FrameState fs = ins.frameState;
                asmjit::Label dz = lctx.AddCold([&lctx, fs]() {
                    lctx.SyncFrameState(fs);
                    asmjit::InvokeNode* c = nullptr;
                    lctx.cc.invoke(asmjit::Out(c), asmjit::imm(&JitDivZero),
                                   asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    c->set_arg(0, lctx.regsPtr);
                    c->set_arg(1, asmjit::imm(fs.bcIp));
                    lctx.cc.jmp(lctx.exitLabel);
                });
                cc.test(rhs, rhs);
                cc.jz(dz);
                asmjit::x86::Gp q = cc.new_gp32("ssa_uq");
                asmjit::x86::Gp r = cc.new_gp32("ssa_ur");
                cc.mov(q, lhs);
                cc.xor_(r, r);
                cc.div(r, q, rhs);
                cc.mov(dst, ins.op == IrOp::DivU32 ? q : r);
                break;
            }
            case IrOp::AddF32:
            case IrOp::SubF32:
            case IrOp::MulF32:
            case IrOp::DivF32: {
                const asmjit::x86::Vec& dst = lctx.xmmVals.at(ins.id);
                cc.movaps(dst, lctx.xmmVals.at(ins.args[0]));
                const asmjit::x86::Vec& rhs = lctx.xmmVals.at(ins.args[1]);
                if (ins.op == IrOp::AddF32) {
                    cc.addss(dst, rhs);
                } else if (ins.op == IrOp::SubF32) {
                    cc.subss(dst, rhs);
                } else if (ins.op == IrOp::MulF32) {
                    cc.mulss(dst, rhs);
                } else {
                    cc.divss(dst, rhs);
                }
                break;
            }
            case IrOp::NegF32: {
                asmjit::x86::Gp b = cc.new_gp32("ssa_nf");
                cc.movd(b, lctx.xmmVals.at(ins.args[0]));
                cc.xor_(b, asmjit::imm(0x80000000u));
                cc.movd(lctx.xmmVals.at(ins.id), b);
                break;
            }
            case IrOp::Cmp:
                lctx.EmitCmpBool(ins.pred, ins.args[0], ins.args[1], lctx.gpVals.at(ins.id));
                break;
            case IrOp::Cmp3WayI32:
            case IrOp::Cmp3WayU32: {
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                asmjit::x86::Gp tmp = cc.new_gp32("ssa_c3t");
                cc.xor_(dst, dst);
                cc.cmp(lctx.gpVals.at(ins.args[0]), lctx.gpVals.at(ins.args[1]));
                cc.mov(tmp, asmjit::imm(-1));
                if (ins.op == IrOp::Cmp3WayI32) {
                    cc.cmovl(dst, tmp);
                    cc.mov(tmp, asmjit::imm(1));
                    cc.cmovg(dst, tmp);
                } else {
                    cc.cmovb(dst, tmp);
                    cc.mov(tmp, asmjit::imm(1));
                    cc.cmova(dst, tmp);
                }
                break;
            }
            case IrOp::Cmp3WayF32: {
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                asmjit::x86::Gp tmp = cc.new_gp32("ssa_c3ft");
                asmjit::Label dLbl = cc.new_label();
                cc.mov(dst, asmjit::imm(1));
                cc.ucomiss(lctx.xmmVals.at(ins.args[0]), lctx.xmmVals.at(ins.args[1]));
                cc.jp(dLbl);
                cc.ja(dLbl);
                cc.mov(tmp, asmjit::imm(0));
                cc.cmove(dst, tmp);
                cc.mov(tmp, asmjit::imm(-1));
                cc.cmovb(dst, tmp);
                cc.bind(dLbl);
                break;
            }
            case IrOp::FreeSlot: {
                const asmjit::x86::Gp& p = lctx.gpVals.at(ins.args[0]);
                asmjit::Label skipFree = cc.new_label();
                cc.test(p, p);
                cc.jz(skipFree);
                cc.mov(lctx.FpSlot(static_cast<short>(ins.imm), static_cast<std::uint32_t>(kPtrBytes)), asmjit::imm(0));
                asmjit::InvokeNode* relCall = nullptr;
                cc.invoke(asmjit::Out(relCall), asmjit::imm(&JitReleaseObject),
                          asmjit::FuncSignature::build<void, asSVMRegisters*, void*, asPWORD>());
                relCall->set_arg(0, lctx.regsPtr);
                relCall->set_arg(1, p);
                relCall->set_arg(2, asmjit::imm(ins.ptrImm));
                cc.bind(skipFree);
                break;
            }
            case IrOp::NullCheck: {
                const asmjit::x86::Gp& p = lctx.gpVals.at(ins.args[0]);
                const FrameState fs = ins.frameState;
                asmjit::Label fail = lctx.AddCold([&lctx, fs]() {
                    lctx.SyncFrameState(fs);
                    asmjit::InvokeNode* c = nullptr;
                    lctx.cc.invoke(asmjit::Out(c), asmjit::imm(&JitChkRef),
                                   asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    c->set_arg(0, lctx.regsPtr);
                    c->set_arg(1, asmjit::imm(fs.bcIp));
                    lctx.cc.jmp(lctx.exitLabel);
                });
                cc.test(p, p);
                cc.jz(fail);
                cc.mov(lctx.gpVals.at(ins.id), p);
                break;
            }
            case IrOp::ArrayDataLoad: {
                asmjit::x86::Gp buf = cc.new_gp_ptr("ssa_abuf");
                asmjit::Label zLbl = cc.new_label();
                asmjit::Label dLbl = cc.new_label();
                cc.mov(buf, asmjit::x86::ptr(lctx.gpVals.at(ins.args[0]),
                                             static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                             static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(buf, buf);
                cc.jz(zLbl);
                cc.lea(lctx.gpVals.at(ins.id),
                       asmjit::x86::ptr(buf, static_cast<std::int32_t>(config.arrayAccess.dataOffset)));
                cc.jmp(dLbl);
                cc.bind(zLbl);
                cc.xor_(lctx.gpVals.at(ins.id), lctx.gpVals.at(ins.id));
                cc.bind(dLbl);
                break;
            }
            case IrOp::ArrayLenLoad: {
                asmjit::x86::Gp buf = cc.new_gp_ptr("ssa_lbuf");
                asmjit::Label zLbl = cc.new_label();
                asmjit::Label dLbl = cc.new_label();
                cc.mov(buf, asmjit::x86::ptr(lctx.gpVals.at(ins.args[0]),
                                             static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                             static_cast<std::uint32_t>(kPtrBytes)));
                cc.test(buf, buf);
                cc.jz(zLbl);
                cc.mov(lctx.gpVals.at(ins.id),
                       asmjit::x86::dword_ptr(buf, static_cast<std::int32_t>(config.arrayAccess.countOffset)));
                cc.jmp(dLbl);
                cc.bind(zLbl);
                cc.xor_(lctx.gpVals.at(ins.id), lctx.gpVals.at(ins.id));
                cc.bind(dLbl);
                break;
            }
            case IrOp::BoundsCheck: {
                const FrameState fs = ins.frameState;
                asmjit::Label fail = lctx.AddCold([&lctx, fs]() {
                    lctx.SyncFrameState(fs);
                    asmjit::InvokeNode* c = nullptr;
                    lctx.cc.invoke(asmjit::Out(c), asmjit::imm(&JitArrayOutOfBounds),
                                   asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*>());
                    c->set_arg(0, lctx.regsPtr);
                    c->set_arg(1, asmjit::imm(fs.bcIp));
                    lctx.cc.jmp(lctx.exitLabel);
                });
                cc.cmp(lctx.gpVals.at(ins.args[0]), lctx.gpVals.at(ins.args[1]));
                cc.jae(fail);
                break;
            }
            case IrOp::LoadElem32: {
                asmjit::x86::Gp idxZ = cc.new_gp_ptr("ssa_eiz");
                if constexpr (kPtrBytes == 8) {
                    cc.mov(idxZ.r32(), lctx.gpVals.at(ins.args[1]));
                } else {
                    cc.mov(idxZ, lctx.gpVals.at(ins.args[1]));
                }
                const asmjit::x86::Mem mem = asmjit::x86::dword_ptr(lctx.gpVals.at(ins.args[0]), idxZ, 2u, 0);
                if (ins.type == IrType::F32) {
                    cc.movss(lctx.xmmVals.at(ins.id), mem);
                } else {
                    cc.mov(lctx.gpVals.at(ins.id), mem);
                }
                break;
            }
            case IrOp::StoreElem32: {
                asmjit::x86::Gp idxZ = cc.new_gp_ptr("ssa_seiz");
                if constexpr (kPtrBytes == 8) {
                    cc.mov(idxZ.r32(), lctx.gpVals.at(ins.args[1]));
                } else {
                    cc.mov(idxZ, lctx.gpVals.at(ins.args[1]));
                }
                const asmjit::x86::Mem mem = asmjit::x86::dword_ptr(lctx.gpVals.at(ins.args[0]), idxZ, 2u, 0);
                if (lctx.valTypes.at(ins.args[2]) == IrType::F32) {
                    cc.movss(mem, lctx.xmmVals.at(ins.args[2]));
                } else {
                    cc.mov(mem, lctx.gpVals.at(ins.args[2]));
                }
                break;
            }
            case IrOp::LoadField32: {
                const asmjit::x86::Mem mem =
                    asmjit::x86::dword_ptr(lctx.gpVals.at(ins.args[0]), static_cast<std::int32_t>(ins.aux));
                if (ins.type == IrType::F32) {
                    cc.movss(lctx.xmmVals.at(ins.id), mem);
                } else {
                    cc.mov(lctx.gpVals.at(ins.id), mem);
                }
                break;
            }
            case IrOp::StoreField32: {
                const asmjit::x86::Mem mem =
                    asmjit::x86::dword_ptr(lctx.gpVals.at(ins.args[0]), static_cast<std::int32_t>(ins.aux));
                if (lctx.valTypes.at(ins.args[1]) == IrType::F32) {
                    cc.movss(mem, lctx.xmmVals.at(ins.args[1]));
                } else {
                    cc.mov(mem, lctx.gpVals.at(ins.args[1]));
                }
                break;
            }
            case IrOp::SuspendPoll: {
                asmjit::Label skip = cc.new_label();
                cc.dec(lctx.pollCounter);
                cc.jnz(skip);
                cc.mov(lctx.pollCounter, asmjit::imm(pollStride));
                lctx.SyncFrameState(ins.frameState);
                asmjit::x86::Gp stop = cc.new_gp32("ssa_pstop");
                asmjit::InvokeNode* pCall = nullptr;
                cc.invoke(asmjit::Out(pCall), asmjit::imm(&JitPollSuspendSteps),
                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
                pCall->set_arg(0, lctx.regsPtr);
                pCall->set_arg(1, asmjit::imm(pollStride));
                pCall->set_arg(2, asmjit::imm(ins.frameState.bcIp));
                pCall->set_ret(0, stop);
                cc.test(stop, stop);
                cc.jnz(lctx.exitLabel);
                cc.bind(skip);
                break;
            }
            case IrOp::OsrDispatch: {
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                asmjit::Label osrMatched = cc.new_label();
                for (const auto& [arg, tgtBlk] : ins.osrTargets) {
                    (void)tgtBlk;
                    cc.cmp(lctx.jitArg, asmjit::imm(arg));
                    cc.je(osrMatched);
                }
                cc.jmp(declineEntry);
                cc.bind(osrMatched);
                {
                    asmjit::InvokeNode* obsCall = nullptr;
                    cc.invoke(asmjit::Out(obsCall), asmjit::imm(&RecordExecEventThunk),
                              asmjit::FuncSignature::build<void, std::uint32_t, asIScriptFunction*, std::uint32_t,
                                                           std::uint32_t, std::uint32_t>());
                    obsCall->set_arg(0, asmjit::imm(static_cast<std::uint32_t>(JitExecEventKind::Tier2Entry)));
                    obsCall->set_arg(1, asmjit::imm(fn.func));
                    obsCall->set_arg(2, asmjit::imm(codeGeneration));
                    obsCall->set_arg(3, asmjit::imm(1u));
                    obsCall->set_arg(4, asmjit::imm(0u));
                }
                for (const auto& [arg, tgtBlk] : ins.osrTargets) {
                    cc.cmp(lctx.jitArg, asmjit::imm(arg));
                    cc.je(lctx.blockLabels[tgtBlk]);
                }
                cc.jmp(declineEntry);
#else
                for (const auto& [arg, tgtBlk] : ins.osrTargets) {
                    cc.cmp(lctx.jitArg, asmjit::imm(arg));
                    cc.je(lctx.blockLabels[tgtBlk]);
                }
                cc.jmp(declineEntry);
#endif
                break;
            }
            case IrOp::Jump: {
                const BlockId tgt = blk.succs[0];
                lctx.EmitPhiMoves(static_cast<BlockId>(bi), tgt);
                auto rit = reductionByPreheader.find(static_cast<BlockId>(bi));
                if (rit != reductionByPreheader.end() && rit->second->header == tgt) {
                    const SsaReductionLoop& rl = *rit->second;
                    const asmjit::x86::Gp& dataPtr = lctx.gpVals.at(rl.dataPtr);
                    const asmjit::x86::Gp& lenVal = lctx.gpVals.at(rl.lenVal);
                    const asmjit::x86::Gp& iv = lctx.gpVals.at(rl.ivPhi);
                    asmjit::Label skipVec = cc.new_label();
                    asmjit::Label vecLoop = cc.new_label();
                    asmjit::Label vecDone = cc.new_label();
                    asmjit::x86::Gp lenM4 = cc.new_gp32("vec_lm4");
                    asmjit::x86::Gp idxZ = cc.new_gp_ptr("vec_idx");
                    cc.cmp(lenVal, asmjit::imm(4));
                    cc.jb(skipVec);
                    cc.mov(lenM4, lenVal);
                    cc.sub(lenM4, asmjit::imm(4));
                    cc.cmp(iv, lenM4);
                    cc.ja(skipVec);
                    if (rl.reduceOp == IrOp::AddF32) {
                        const asmjit::x86::Vec& acc = lctx.xmmVals.at(rl.accPhi);
                        cc.bind(vecLoop);
                        if (rl.hasSuspendPoll) {
                            asmjit::Label skipPoll = cc.new_label();
                            cc.sub(lctx.pollCounter, asmjit::imm(4));
                            cc.jg(skipPoll);
                            cc.mov(lctx.pollCounter, asmjit::imm(pollStride));
                            lctx.SyncFrameState(rl.pollFrameState);
                            asmjit::x86::Gp stop = cc.new_gp32("vec_pstop");
                            asmjit::InvokeNode* pCall = nullptr;
                            cc.invoke(asmjit::Out(pCall), asmjit::imm(&JitPollSuspendSteps),
                                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
                            pCall->set_arg(0, lctx.regsPtr);
                            pCall->set_arg(1, asmjit::imm(pollStride));
                            pCall->set_arg(2, asmjit::imm(rl.pollFrameState.bcIp));
                            pCall->set_ret(0, stop);
                            cc.test(stop, stop);
                            cc.jnz(lctx.exitLabel);
                            cc.bind(skipPoll);
                        }
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, 0));
                        cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, 4));
                        cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, 8));
                        cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, 12));
                        cc.add(iv, asmjit::imm(4));
                        cc.cmp(iv, lenM4);
                        cc.jbe(vecLoop);
                    } else {
                        const asmjit::x86::Gp& acc = lctx.gpVals.at(rl.accPhi);
                        asmjit::x86::Vec vecAcc = cc.new_xmm("vec_acc");
                        asmjit::x86::Vec vecTmp = cc.new_xmm("vec_tmp");
                        asmjit::x86::Gp hsum = cc.new_gp32("vec_hsum");
                        auto resetVec = [&]() {
                            if (rl.reduceOp == IrOp::AndI32) {
                                cc.pcmpeqd(vecAcc, vecAcc);
                            } else {
                                cc.pxor(vecAcc, vecAcc);
                            }
                        };
                        auto applyVecOp = [&](const asmjit::x86::Vec& d, const asmjit::x86::Vec& s) {
                            if (rl.reduceOp == IrOp::AddI32) {
                                cc.paddd(d, s);
                            } else if (rl.reduceOp == IrOp::XorI32) {
                                cc.pxor(d, s);
                            } else if (rl.reduceOp == IrOp::OrI32) {
                                cc.por(d, s);
                            } else {
                                cc.pand(d, s);
                            }
                        };
                        auto foldVecToAcc = [&](bool doReset) {
                            cc.pshufd(vecTmp, vecAcc, asmjit::imm(0x4E));
                            applyVecOp(vecAcc, vecTmp);
                            cc.pshufd(vecTmp, vecAcc, asmjit::imm(0xB1));
                            applyVecOp(vecAcc, vecTmp);
                            cc.movd(hsum, vecAcc);
                            if (rl.reduceOp == IrOp::AddI32) {
                                cc.add(acc, hsum);
                            } else if (rl.reduceOp == IrOp::XorI32) {
                                cc.xor_(acc, hsum);
                            } else if (rl.reduceOp == IrOp::OrI32) {
                                cc.or_(acc, hsum);
                            } else {
                                cc.and_(acc, hsum);
                            }
                            if (doReset) {
                                resetVec();
                            }
                        };
                        resetVec();
                        cc.bind(vecLoop);
                        if (rl.hasSuspendPoll) {
                            asmjit::Label skipPoll = cc.new_label();
                            cc.sub(lctx.pollCounter, asmjit::imm(4));
                            cc.jg(skipPoll);
                            cc.mov(lctx.pollCounter, asmjit::imm(pollStride));
                            foldVecToAcc(true);
                            lctx.SyncFrameState(rl.pollFrameState);
                            asmjit::x86::Gp stop = cc.new_gp32("vec_pstop");
                            asmjit::InvokeNode* pCall = nullptr;
                            cc.invoke(asmjit::Out(pCall), asmjit::imm(&JitPollSuspendSteps),
                                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
                            pCall->set_arg(0, lctx.regsPtr);
                            pCall->set_arg(1, asmjit::imm(pollStride));
                            pCall->set_arg(2, asmjit::imm(rl.pollFrameState.bcIp));
                            pCall->set_ret(0, stop);
                            cc.test(stop, stop);
                            cc.jnz(lctx.exitLabel);
                            cc.bind(skipPoll);
                        }
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        cc.movdqu(vecTmp, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 0));
                        applyVecOp(vecAcc, vecTmp);
                        cc.add(iv, asmjit::imm(4));
                        cc.cmp(iv, lenM4);
                        cc.jbe(vecLoop);
                        cc.bind(vecDone);
                        foldVecToAcc(false);
                    }
                    cc.bind(skipVec);
                }
                cc.jmp(lctx.blockLabels[tgt]);
                break;
            }
            case IrOp::BranchCond: {
                const BlockId tBlk = blk.succs[0];
                const BlockId fBlk = blk.succs[1];
                const bool tMoves = lctx.HasPhiMoves(static_cast<BlockId>(bi), tBlk);
                const bool fMoves = lctx.HasPhiMoves(static_cast<BlockId>(bi), fBlk);
                asmjit::Label tEdge = tMoves ? cc.new_label() : lctx.blockLabels[tBlk];
                asmjit::Label fEdge = fMoves ? cc.new_label() : lctx.blockLabels[fBlk];
                if (fusedCmps.count(ins.args[0]) != 0) {
                    const IrInst* cmp = lctx.defInsts.at(ins.args[0]);
                    if (lctx.valTypes.at(cmp->args[0]) == IrType::F32) {
                        lctx.EmitFloatCmpBranch(cmp->pred, lctx.xmmVals.at(cmp->args[0]), lctx.xmmVals.at(cmp->args[1]),
                                                tEdge, fEdge);
                    } else if (lctx.immFolded.count(cmp->args[1]) != 0) {
                        lctx.EmitIntCmpBranchImm(cmp->pred, lctx.gpVals.at(cmp->args[0]),
                                                 static_cast<std::int32_t>(lctx.constInts.at(cmp->args[1])), tEdge,
                                                 fEdge);
                    } else {
                        lctx.EmitIntOrPtrCmpBranch(cmp->pred, lctx.gpVals.at(cmp->args[0]),
                                                   lctx.gpVals.at(cmp->args[1]), tEdge, fEdge);
                    }
                } else {
                    cc.test(lctx.gpVals.at(ins.args[0]), lctx.gpVals.at(ins.args[0]));
                    cc.jnz(tEdge);
                    cc.jmp(fEdge);
                }
                if (tMoves) {
                    cc.bind(tEdge);
                    lctx.EmitPhiMoves(static_cast<BlockId>(bi), tBlk);
                    cc.jmp(lctx.blockLabels[tBlk]);
                }
                if (fMoves) {
                    cc.bind(fEdge);
                    lctx.EmitPhiMoves(static_cast<BlockId>(bi), fBlk);
                    cc.jmp(lctx.blockLabels[fBlk]);
                }
                break;
            }
            case IrOp::Return: {
                if (!fn.isVoidReturn && !ins.args.empty()) {
                    const ValueId rv = ins.args[0];
                    if (lctx.valTypes.at(rv) == IrType::F32) {
                        cc.movss(lctx.RegPtr(kRegValueRegister, 4), lctx.xmmVals.at(rv));
                    } else {
                        cc.mov(lctx.RegPtr(kRegValueRegister, 4), lctx.gpVals.at(rv));
                    }
                    cc.mov(lctx.RegPtr(kRegValueRegister + 4, 4), asmjit::imm(0));
                }
                if (config.fastScriptReturn) {
                    asmjit::x86::Gp ctx = cc.new_gp_ptr("ssa_rctx");
                    asmjit::Label slowRet = cc.new_label();
                    cc.mov(ctx, lctx.RegPtr(kRegCtx, static_cast<std::uint32_t>(kPtrBytes)));
                    cc.cmp(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxCallStackLen)), asmjit::imm(0));
                    cc.jne(slowRet);
                    cc.mov(asmjit::x86::dword_ptr(ctx, static_cast<std::int32_t>(kCtxStatus)),
                           asmjit::imm(asEXECUTION_FINISHED));
                    cc.jmp(lctx.exitLabel);
                    cc.bind(slowRet);
                }
                cc.mov(lctx.RegPtr(kRegStackFramePointer, static_cast<std::uint32_t>(kPtrBytes)), lctx.fpPtr);
                cc.mov(lctx.RegPtr(kRegStackPointer, static_cast<std::uint32_t>(kPtrBytes)), lctx.spPtr);
                auto* impl = static_cast<asCScriptFunction*>(fn.func);
                const asDWORD argWords = (impl->objectType != nullptr ? static_cast<asDWORD>(kPtrWords) : 0u) +
                                         static_cast<asDWORD>(impl->GetSpaceNeededForArguments());
                asmjit::InvokeNode* rCall = nullptr;
                cc.invoke(asmjit::Out(rCall), asmjit::imm(&JitRet),
                          asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD*, asDWORD>());
                rCall->set_arg(0, lctx.regsPtr);
                rCall->set_arg(1, asmjit::imm(fn.bc));
                rCall->set_arg(2, asmjit::imm(argWords));
                cc.jmp(lctx.exitLabel);
                break;
            }
            default:
                return false;
            }
        }
    }

    for (const auto& cs : lctx.coldStubs) {
        cc.bind(cs.label);
        cs.emit();
    }
    cc.bind(lctx.exitLabel);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    {
        asmjit::InvokeNode* obsExit = nullptr;
        cc.invoke(asmjit::Out(obsExit), asmjit::imm(&RecordExecEventThunk),
                  asmjit::FuncSignature::build<void, std::uint32_t, asIScriptFunction*, std::uint32_t, std::uint32_t,
                                               std::uint32_t>());
        obsExit->set_arg(0, asmjit::imm(static_cast<std::uint32_t>(JitExecEventKind::Tier2Exit)));
        obsExit->set_arg(1, asmjit::imm(fn.func));
        obsExit->set_arg(2, asmjit::imm(codeGeneration));
        obsExit->set_arg(3, asmjit::imm(1u));
        obsExit->set_arg(4, asmjit::imm(0u));
    }
#endif
    cc.bind(declineExitLabel);
    cc.end_func();
    return true;
}

bool EmitTier2SsaFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                          const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                          JitCompilerStats& stats, SsaOptStats* outOptStats, std::uint32_t codeGeneration) {
    IrFunction irFn;
    if (!BuildSsaFromBytecode(func, bc, analysis, config, irFn)) {
        return false;
    }
    RunSsaOptPasses(irFn, config, outOptStats);
    std::string err;
    if (!VerifySsaFunction(irFn, err)) {
        return false;
    }
    return LowerSsaToAsmJit(cc, irFn, analysis, config, caps, stats, codeGeneration);
}

} // namespace hl::scripting::jit::ir
