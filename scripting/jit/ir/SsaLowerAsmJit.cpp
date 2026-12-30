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

struct UnsignedDivMagic {
    std::uint32_t multiplier = 0;
    bool add = false;
    int shift = 0;
};

UnsignedDivMagic ComputeUnsignedDivMagic(std::uint32_t d) noexcept {
    int p = 31;
    const std::uint32_t nc = 0xFFFFFFFFu - ((0u - d) % d);
    std::uint32_t q1 = 0x80000000u / nc;
    std::uint32_t r1 = 0x80000000u - q1 * nc;
    std::uint32_t q2 = 0x7FFFFFFFu / d;
    std::uint32_t r2 = 0x7FFFFFFFu - q2 * d;
    std::uint32_t delta = 0;
    bool add = false;
    do {
        ++p;
        if (r1 >= nc - r1) {
            q1 = 2u * q1 + 1u;
            r1 = 2u * r1 - nc;
        } else {
            q1 = 2u * q1;
            r1 = 2u * r1;
        }
        if (r2 + 1u >= d - r2) {
            if (q2 >= 0x7FFFFFFFu) {
                add = true;
            }
            q2 = 2u * q2 + 1u;
            r2 = 2u * r2 + 1u - d;
        } else {
            if (q2 >= 0x80000000u) {
                add = true;
            }
            q2 = 2u * q2;
            r2 = 2u * r2 + 1u;
        }
        delta = d - 1u - r2;
    } while (p < 64 && (q1 < delta || (q1 == delta && r1 == 0u)));
    return UnsignedDivMagic{q2 + 1u, add, p - 32};
}

void EmitAddImmNoPrefix(asmjit::x86::Compiler& cc, const asmjit::x86::Gp& dst, const asmjit::x86::Gp& src,
                        std::int32_t immVal) {
    if (immVal == 0) {
        if (dst.id() != src.id()) {
            cc.mov(dst, src);
        }
        return;
    }
    if (dst.id() == src.id()) {
        if (immVal == 1) {
            cc.inc(dst);
        } else if (immVal == -1) {
            cc.dec(dst);
        } else {
            cc.add(dst, asmjit::imm(immVal));
        }
        return;
    }
    if constexpr (kPtrBytes == 8) {
        cc.lea(dst.r64(), asmjit::x86::ptr(src.r64(), immVal));
    } else {
        cc.lea(dst, asmjit::x86::ptr(src, immVal));
    }
}

void EmitConstSignedDivMod(asmjit::x86::Compiler& cc, bool isMod, const asmjit::x86::Gp& lhs, std::int32_t d,
                           const asmjit::x86::Gp& dst, const asmjit::x86::Gp* preloadedMul = nullptr) {
    const SignedDivMagic mg = ComputeSignedDivMagic(d);
    asmjit::x86::Gp hi;
    if constexpr (kPtrBytes == 8) {
        const bool needsFix = (d > 0 && mg.multiplier < 0) || (d < 0 && mg.multiplier > 0);
        asmjit::x86::Gp prod64 = cc.new_gp64("ssa_md_p64");
        cc.movsxd(prod64, lhs);
        if (preloadedMul != nullptr) {
            cc.imul(prod64, *preloadedMul);
        } else {
            asmjit::x86::Gp mul64 = cc.new_gp64("ssa_md_m64");
            cc.mov(mul64, asmjit::imm(static_cast<std::int64_t>(mg.multiplier)));
            cc.imul(prod64, mul64);
        }
        if (!needsFix && mg.shift > 0) {
            cc.sar(prod64, asmjit::imm(32 + mg.shift));
            hi = prod64.r32();
        } else {
            cc.sar(prod64, asmjit::imm(32));
            hi = prod64.r32();
            if (d > 0 && mg.multiplier < 0) {
                cc.add(hi, lhs);
            } else if (d < 0 && mg.multiplier > 0) {
                cc.sub(hi, lhs);
            }
            if (mg.shift > 0) {
                cc.sar(hi, asmjit::imm(mg.shift));
            }
        }
    } else {
        hi = cc.new_gp32("ssa_md_hi");
        asmjit::x86::Gp lo = cc.new_gp32("ssa_md_lo");
        cc.mov(lo, lhs);
        if (preloadedMul != nullptr) {
            cc.imul(hi, lo, *preloadedMul);
        } else {
            asmjit::x86::Gp mul = cc.new_gp32("ssa_md_m");
            cc.mov(mul, asmjit::imm(mg.multiplier));
            cc.imul(hi, lo, mul);
        }
        if (d > 0 && mg.multiplier < 0) {
            cc.add(hi, lhs);
        } else if (d < 0 && mg.multiplier > 0) {
            cc.sub(hi, lhs);
        }
        if (mg.shift > 0) {
            cc.sar(hi, asmjit::imm(mg.shift));
        }
    }
    asmjit::x86::Gp sgn = cc.new_gp32("ssa_md_s");
    cc.mov(sgn, hi);
    cc.shr(sgn, asmjit::imm(31));
    cc.add(hi, sgn);
    if (!isMod) {
        cc.mov(dst, hi);
    } else {
        asmjit::x86::Gp prod = cc.new_gp32("ssa_md_p");
        cc.imul(prod, hi, asmjit::imm(d));
        cc.mov(dst, lhs);
        cc.sub(dst, prod);
    }
}

void EmitConstUnsignedDivMod(asmjit::x86::Compiler& cc, bool isMod, const asmjit::x86::Gp& lhs, std::uint32_t d,
                             const asmjit::x86::Gp& dst, const asmjit::x86::Gp* preloadedMul = nullptr) {
    if (d == 1u) {
        if (isMod) {
            cc.xor_(dst, dst);
        } else {
            cc.mov(dst, lhs);
        }
        return;
    }
    if ((d & (d - 1u)) == 0u) {
        int sh = 0;
        std::uint32_t tmp = d;
        while (tmp > 1u) {
            tmp >>= 1u;
            ++sh;
        }
        if (isMod) {
            cc.mov(dst, lhs);
            cc.and_(dst, asmjit::imm(d - 1u));
        } else {
            cc.mov(dst, lhs);
            cc.shr(dst, asmjit::imm(sh));
        }
        return;
    }
    const UnsignedDivMagic mg = ComputeUnsignedDivMagic(d);
    asmjit::x86::Gp hi;
    if constexpr (kPtrBytes == 8) {
        asmjit::x86::Gp prod64 = cc.new_gp64("ssa_umd_p64");
        cc.mov(prod64.r32(), lhs);
        if (preloadedMul != nullptr) {
            cc.imul(prod64, *preloadedMul);
        } else {
            asmjit::x86::Gp mul64 = cc.new_gp64("ssa_umd_m64");
            cc.mov(mul64, asmjit::imm(static_cast<std::uint64_t>(mg.multiplier)));
            cc.imul(prod64, mul64);
        }
        if (!mg.add) {
            cc.shr(prod64, asmjit::imm(32 + mg.shift));
            hi = prod64.r32();
        } else {
            cc.shr(prod64, asmjit::imm(32));
            hi = prod64.r32();
            asmjit::x86::Gp t = cc.new_gp32("ssa_umd_t");
            cc.mov(t, lhs);
            cc.sub(t, hi);
            cc.shr(t, asmjit::imm(1));
            cc.add(hi, t);
            if (mg.shift > 1) {
                cc.shr(hi, asmjit::imm(mg.shift - 1));
            }
        }
    } else {
        hi = cc.new_gp32("ssa_umd_hi");
        asmjit::x86::Gp lo = cc.new_gp32("ssa_umd_lo");
        cc.mov(lo, lhs);
        if (preloadedMul != nullptr) {
            cc.mul(hi, lo, *preloadedMul);
        } else {
            asmjit::x86::Gp mul = cc.new_gp32("ssa_umd_m");
            cc.mov(mul, asmjit::imm(mg.multiplier));
            cc.mul(hi, lo, mul);
        }
        if (mg.add) {
            asmjit::x86::Gp t = cc.new_gp32("ssa_umd_t");
            cc.mov(t, lhs);
            cc.sub(t, hi);
            cc.shr(t, asmjit::imm(1));
            cc.add(hi, t);
            if (mg.shift > 1) {
                cc.shr(hi, asmjit::imm(mg.shift - 1));
            }
        } else if (mg.shift > 0) {
            cc.shr(hi, asmjit::imm(mg.shift));
        }
    }
    if (!isMod) {
        cc.mov(dst, hi);
    } else {
        asmjit::x86::Gp prod = cc.new_gp32("ssa_umd_p");
        cc.imul(prod, hi, asmjit::imm(static_cast<std::int32_t>(d)));
        cc.mov(dst, lhs);
        cc.sub(dst, prod);
    }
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
    std::unordered_map<ValueId, asmjit::x86::Gp> cachedArrBuf;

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
                auto cit = constInts.find(val);
                if (cit != constInts.end() && immFolded.count(val) != 0) {
                    cc.mov(FpSlot(slot, 4), asmjit::imm(static_cast<std::int32_t>(cit->second)));
                    continue;
                }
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
                            const asmjit::Label& trueLbl, const asmjit::Label& falseLbl, bool emitFalseJmp = true) {
        cc.ucomiss(a, b);
        switch (pred) {
        case IrCmpPred::Fgt:
            cc.jp(trueLbl);
            cc.ja(trueLbl);
            break;
        case IrCmpPred::Fle:
            cc.jp(falseLbl);
            cc.jbe(trueLbl);
            break;
        case IrCmpPred::Flt:
            cc.jp(falseLbl);
            cc.jb(trueLbl);
            break;
        case IrCmpPred::Fge:
            cc.jp(trueLbl);
            cc.jae(trueLbl);
            break;
        case IrCmpPred::Feq:
            cc.jp(falseLbl);
            cc.je(trueLbl);
            break;
        case IrCmpPred::Fne:
        default:
            cc.jp(trueLbl);
            cc.jne(trueLbl);
            break;
        }
        if (emitFalseJmp) {
            cc.jmp(falseLbl);
        }
    }

    void EmitIntOrPtrCmpBranch(IrCmpPred pred, const asmjit::x86::Gp& a, const asmjit::x86::Gp& b,
                               const asmjit::Label& trueLbl, const asmjit::Label& falseLbl, bool emitFalseJmp = true) {
        cc.cmp(a, b);
        EmitCondJmpFromPred(pred, trueLbl, falseLbl, emitFalseJmp);
    }

    void EmitIntCmpBranchImm(IrCmpPred pred, const asmjit::x86::Gp& a, std::int32_t immVal,
                             const asmjit::Label& trueLbl, const asmjit::Label& falseLbl, bool emitFalseJmp = true) {
        cc.cmp(a, asmjit::imm(immVal));
        EmitCondJmpFromPred(pred, trueLbl, falseLbl, emitFalseJmp);
    }

    void EmitCondJmpFromPred(IrCmpPred pred, const asmjit::Label& trueLbl, const asmjit::Label& falseLbl,
                             bool emitFalseJmp = true) {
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
        if (emitFalseJmp) {
            cc.jmp(falseLbl);
        }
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
                      std::uint32_t codeGeneration, SsaOptStats* outOptStats) {
    (void)analysis;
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
            // FrameState materializes folded ConstI32 values directly on cold traps.
            if (ins.hasFrameState) {
                for (const auto& [slot, lv] : ins.frameState.liveSlots) {
                    (void)slot;
                    if (lctx.valTypes.count(lv) != 0 && lctx.valTypes.at(lv) != IrType::I32) {
                        disallowImm(lv);
                    }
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
                if (ai == 1 && (ins.op == IrOp::DivU32 || ins.op == IrOp::ModU32)) {
                    auto cit = lctx.constInts.find(a);
                    if (cit != lctx.constInts.end() && static_cast<std::uint32_t>(cit->second) != 0u) {
                        continue;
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

    // Coalesce NullCheck onto its input value.
    std::vector<std::pair<ValueId, ValueId>> nullCheckAliases;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead || ins.id == kInvalidValue || lctx.immFolded.count(ins.id) != 0) {
                continue;
            }
            if (ins.op == IrOp::NullCheck && ins.args.size() == 1) {
                nullCheckAliases.push_back({ins.id, ins.args[0]});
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
    for (const auto& [dstId, srcId] : nullCheckAliases) {
        ValueId root = srcId;
        std::size_t guard = 0;
        while (lctx.gpVals.find(root) == lctx.gpVals.end() && guard++ < nullCheckAliases.size()) {
            auto dit = lctx.defInsts.find(root);
            if (dit == lctx.defInsts.end() || dit->second->op != IrOp::NullCheck || dit->second->args.size() != 1) {
                break;
            }
            root = dit->second->args[0];
        }
        auto rit = lctx.gpVals.find(root);
        if (rit == lctx.gpVals.end()) {
            lctx.gpVals[dstId] = cc.new_gp_ptr("sv_nc");
        } else {
            lctx.gpVals[dstId] = rit->second;
        }
    }

    std::unordered_map<BlockId, const SsaReductionLoop*> reductionByPreheader;
    if (caps.hasSse2) {
        for (const auto& rl : fn.reductionLoops) {
            reductionByPreheader[rl.preheader] = &rl;
        }
    }
    std::unordered_map<BlockId, const SsaScalarUnrollLoop*> scalarUnrollByPreheader;
    for (const auto& ul : fn.unrolledScalarLoops) {
        scalarUnrollByPreheader[ul.preheader] = &ul;
    }
    std::vector<BlockId> nextReachableBlock(fn.blocks.size(), kInvalidBlock);
    {
        BlockId nextLive = kInvalidBlock;
        for (std::size_t bi = fn.blocks.size(); bi-- > 0;) {
            nextReachableBlock[bi] = nextLive;
            if (fn.idom[bi] != kInvalidBlock) {
                nextLive = static_cast<BlockId>(bi);
            }
        }
    }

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

    JitIsaKind predictedSsaIsa = caps.hasSse2 ? JitIsaKind::Sse2 : JitIsaKind::Scalar;
    if (caps.hasAvx2 && config.allowAvx2) {
        for (const auto& rl : fn.reductionLoops) {
            if (rl.reduceOp != IrOp::AddF32) {
                predictedSsaIsa = JitIsaKind::Avx2;
                break;
            }
        }
    }
    const std::uint32_t ssaEntryDetail =
        PackObserverDetail(0u, JitFallbackReason::None, JitExecRoute::SsaTier2, predictedSsaIsa);
    for (std::size_t bi = 0; bi < fn.blocks.size(); ++bi) {
        if (fn.idom[bi] == kInvalidBlock) {
            continue;
        }
        const IrBlock& blk = fn.blocks[bi];
        lctx.cachedArrBuf.clear();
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
            obsCall->set_arg(4, asmjit::imm(ssaEntryDetail));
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
                    } else if (ins.op == IrOp::AddI32) {
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, dst, lctx.gpVals.at(ins.args[0]), rv);
                    } else if (ins.op == IrOp::SubI32 && rv != INT_MIN) {
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, dst, lctx.gpVals.at(ins.args[0]), -rv);
                    } else {
                        cc.mov(dst, lctx.gpVals.at(ins.args[0]));
                        if (ins.op == IrOp::SubI32) {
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
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                const FrameState fs = ins.frameState;
                auto cit = lctx.constInts.find(ins.args[1]);
                if (cit != lctx.constInts.end()) {
                    const std::int32_t d = static_cast<std::int32_t>(cit->second);
                    if (d != 0 && d != 1 && d != -1 && d != INT_MIN) {
                        ssa_lower_detail::EmitConstSignedDivMod(cc, ins.op == IrOp::ModI32, lhs, d, dst);
                        break;
                    }
                }
                const asmjit::x86::Gp& rhs = lctx.gpVals.at(ins.args[1]);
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
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                const FrameState fs = ins.frameState;
                auto cit = lctx.constInts.find(ins.args[1]);
                if (cit != lctx.constInts.end()) {
                    const std::uint32_t d = static_cast<std::uint32_t>(cit->second);
                    if (d != 0u) {
                        ssa_lower_detail::EmitConstUnsignedDivMod(cc, ins.op == IrOp::ModU32, lhs, d, dst);
                        break;
                    }
                }
                const asmjit::x86::Gp& rhs = lctx.gpVals.at(ins.args[1]);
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
                lctx.cachedArrBuf.clear();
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
                const asmjit::x86::Gp& dst = lctx.gpVals.at(ins.id);
                if (dst.id() != p.id()) {
                    cc.mov(dst, p);
                }
                break;
            }
            case IrOp::ArrayDataLoad: {
                const ValueId arrId = ins.args[0];
                asmjit::x86::Gp buf;
                auto bit = lctx.cachedArrBuf.find(arrId);
                if (bit != lctx.cachedArrBuf.end()) {
                    buf = bit->second;
                } else {
                    buf = cc.new_gp_ptr("ssa_abuf");
                    cc.mov(buf, asmjit::x86::ptr(lctx.gpVals.at(arrId),
                                                 static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                                 static_cast<std::uint32_t>(kPtrBytes)));
                    lctx.cachedArrBuf[arrId] = buf;
                }
                asmjit::Label zLbl = cc.new_label();
                asmjit::Label dLbl = cc.new_label();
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
                const ValueId arrId = ins.args[0];
                asmjit::x86::Gp buf;
                auto bit = lctx.cachedArrBuf.find(arrId);
                if (bit != lctx.cachedArrBuf.end()) {
                    buf = bit->second;
                } else {
                    buf = cc.new_gp_ptr("ssa_lbuf");
                    cc.mov(buf, asmjit::x86::ptr(lctx.gpVals.at(arrId),
                                                 static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                                 static_cast<std::uint32_t>(kPtrBytes)));
                    lctx.cachedArrBuf[arrId] = buf;
                }
                asmjit::Label zLbl = cc.new_label();
                asmjit::Label dLbl = cc.new_label();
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
                lctx.cachedArrBuf.clear();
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
                    obsCall->set_arg(4, asmjit::imm(ssaEntryDetail));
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
                    asmjit::x86::Gp idxZ = cc.new_gp_ptr("vec_idx");
                    if (rl.reduceOp == IrOp::AddF32) {
                        // Preserve exact sequential IEEE-754 addss order (no horizontal reassociation).
                        asmjit::Label vecLoop8 = cc.new_label();
                        asmjit::Label tryVec4 = cc.new_label();
                        asmjit::Label vecLoop4 = cc.new_label();
                        asmjit::x86::Gp lenM = cc.new_gp32("vec_lmf");
                        const asmjit::x86::Vec& acc = lctx.xmmVals.at(rl.accPhi);
                        cc.cmp(lenVal, asmjit::imm(8));
                        cc.jb(tryVec4);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -8);
                        cc.cmp(iv, lenM);
                        cc.ja(tryVec4);
                        cc.bind(vecLoop8);
                        if (rl.hasSuspendPoll) {
                            asmjit::Label skipPoll = cc.new_label();
                            cc.sub(lctx.pollCounter, asmjit::imm(8));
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
                        cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, 16));
                        cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, 20));
                        cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, 24));
                        cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, 28));
                        cc.add(iv, asmjit::imm(8));
                        cc.cmp(iv, lenM);
                        cc.jbe(vecLoop8);
                        cc.bind(tryVec4);
                        cc.cmp(lenVal, asmjit::imm(4));
                        cc.jb(skipVec);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -4);
                        cc.cmp(iv, lenM);
                        cc.ja(skipVec);
                        cc.bind(vecLoop4);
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
                        cc.cmp(iv, lenM);
                        cc.jbe(vecLoop4);
                    } else if (caps.hasAvx2 && config.allowAvx2) {
                        if (outOptStats != nullptr) {
                            ++outOptStats->avx2ReductionLoops;
                            ++outOptStats->reductionLoopsTotal;
                        }
                        const asmjit::x86::Gp& acc = lctx.gpVals.at(rl.accPhi);
                        asmjit::x86::Vec v0 = cc.new_ymm("v256_a0");
                        asmjit::x86::Vec v1 = cc.new_ymm("v256_a1");
                        asmjit::x86::Vec v2 = cc.new_ymm("v256_a2");
                        asmjit::x86::Vec v3 = cc.new_ymm("v256_a3");
                        asmjit::x86::Gp hsum = cc.new_gp32("v256_hsum");
                        asmjit::x86::Gp lenM = cc.new_gp32("v256_lm");
                        asmjit::Label tryTail8 = cc.new_label();
                        asmjit::Label loop32 = cc.new_label();
                        asmjit::Label loop8 = cc.new_label();
                        asmjit::Label foldExit = cc.new_label();
                        auto resetYmm = [&](const asmjit::x86::Vec& v) {
                            if (rl.reduceOp == IrOp::AndI32) {
                                cc.vpcmpeqd(v, v, v);
                            } else {
                                cc.vpxor(v, v, v);
                            }
                        };
                        auto applyYmmMem = [&](const asmjit::x86::Vec& d, const asmjit::x86::Mem& m) {
                            if (rl.reduceOp == IrOp::AddI32) {
                                cc.vpaddd(d, d, m);
                            } else if (rl.reduceOp == IrOp::XorI32) {
                                cc.vpxor(d, d, m);
                            } else if (rl.reduceOp == IrOp::OrI32) {
                                cc.vpor(d, d, m);
                            } else {
                                cc.vpand(d, d, m);
                            }
                        };
                        auto applyYmm = [&](const asmjit::x86::Vec& d, const asmjit::x86::Vec& s) {
                            if (rl.reduceOp == IrOp::AddI32) {
                                cc.vpaddd(d, d, s);
                            } else if (rl.reduceOp == IrOp::XorI32) {
                                cc.vpxor(d, d, s);
                            } else if (rl.reduceOp == IrOp::OrI32) {
                                cc.vpor(d, d, s);
                            } else {
                                cc.vpand(d, d, s);
                            }
                        };
                        auto applyXmmVex = [&](const asmjit::x86::Vec& d, const asmjit::x86::Vec& s) {
                            if (rl.reduceOp == IrOp::AddI32) {
                                cc.vpaddd(d, d, s);
                            } else if (rl.reduceOp == IrOp::XorI32) {
                                cc.vpxor(d, d, s);
                            } else if (rl.reduceOp == IrOp::OrI32) {
                                cc.vpor(d, d, s);
                            } else {
                                cc.vpand(d, d, s);
                            }
                        };
                        auto foldYmmToAcc = [&](bool doReset) {
                            applyYmm(v0, v1);
                            applyYmm(v2, v3);
                            applyYmm(v0, v2);
                            asmjit::x86::Vec lo = v0.xmm();
                            asmjit::x86::Vec hi = cc.new_xmm("v256_hi");
                            asmjit::x86::Vec sh = cc.new_xmm("v256_sh");
                            cc.vextracti128(hi, v0, asmjit::imm(1));
                            applyXmmVex(lo, hi);
                            cc.vpshufd(sh, lo, asmjit::imm(0x4E));
                            applyXmmVex(lo, sh);
                            cc.vpshufd(sh, lo, asmjit::imm(0xB1));
                            applyXmmVex(lo, sh);
                            cc.vmovd(hsum, lo);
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
                                resetYmm(v0);
                                resetYmm(v1);
                                resetYmm(v2);
                                resetYmm(v3);
                            }
                        };
                        cc.cmp(lenVal, asmjit::imm(8));
                        cc.jb(skipVec);
                        resetYmm(v0);
                        resetYmm(v1);
                        resetYmm(v2);
                        resetYmm(v3);
                        cc.cmp(lenVal, asmjit::imm(32));
                        cc.jb(tryTail8);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -32);
                        cc.cmp(iv, lenM);
                        cc.ja(tryTail8);
                        cc.bind(loop32);
                        if (rl.hasSuspendPoll) {
                            asmjit::Label skipPoll = cc.new_label();
                            cc.sub(lctx.pollCounter, asmjit::imm(32));
                            cc.jg(skipPoll);
                            cc.mov(lctx.pollCounter, asmjit::imm(pollStride));
                            // Fold and drop ymm accumulators before the poll call to avoid 32B alignment spills.
                            foldYmmToAcc(false);
                            cc.vzeroupper();
                            lctx.SyncFrameState(rl.pollFrameState);
                            asmjit::x86::Gp stop = cc.new_gp32("v256_pstop");
                            asmjit::InvokeNode* pCall = nullptr;
                            cc.invoke(asmjit::Out(pCall), asmjit::imm(&JitPollSuspendSteps),
                                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
                            pCall->set_arg(0, lctx.regsPtr);
                            pCall->set_arg(1, asmjit::imm(pollStride));
                            pCall->set_arg(2, asmjit::imm(rl.pollFrameState.bcIp));
                            pCall->set_ret(0, stop);
                            cc.test(stop, stop);
                            cc.jnz(lctx.exitLabel);
                            resetYmm(v0);
                            resetYmm(v1);
                            resetYmm(v2);
                            resetYmm(v3);
                            cc.bind(skipPoll);
                        }
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        applyYmmMem(v0, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 0));
                        applyYmmMem(v1, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 32));
                        applyYmmMem(v2, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 64));
                        applyYmmMem(v3, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 96));
                        cc.add(iv, asmjit::imm(32));
                        cc.cmp(iv, lenM);
                        cc.jbe(loop32);
                        cc.bind(tryTail8);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -8);
                        cc.cmp(iv, lenM);
                        cc.ja(foldExit);
                        cc.bind(loop8);
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        applyYmmMem(v0, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 0));
                        cc.add(iv, asmjit::imm(8));
                        cc.cmp(iv, lenM);
                        cc.jbe(loop8);
                        cc.bind(foldExit);
                        foldYmmToAcc(false);
                        cc.vzeroupper();
                    } else {
                        if (outOptStats != nullptr) {
                            ++outOptStats->sse2ReductionLoops;
                            ++outOptStats->reductionLoopsTotal;
                        }
                        const asmjit::x86::Gp& acc = lctx.gpVals.at(rl.accPhi);
                        asmjit::x86::Vec v0 = cc.new_xmm("v128_a0");
                        asmjit::x86::Vec v1 = cc.new_xmm("v128_a1");
                        asmjit::x86::Vec v2 = cc.new_xmm("v128_a2");
                        asmjit::x86::Vec v3 = cc.new_xmm("v128_a3");
                        asmjit::x86::Vec vt0 = cc.new_xmm("v128_t0");
                        asmjit::x86::Vec vt1 = cc.new_xmm("v128_t1");
                        asmjit::x86::Gp hsum = cc.new_gp32("v128_hsum");
                        asmjit::x86::Gp lenM = cc.new_gp32("v128_lm");
                        asmjit::Label tryTail4 = cc.new_label();
                        asmjit::Label loop16 = cc.new_label();
                        asmjit::Label loop4 = cc.new_label();
                        asmjit::Label foldExit = cc.new_label();
                        auto resetXmm = [&](const asmjit::x86::Vec& v) {
                            if (rl.reduceOp == IrOp::AndI32) {
                                cc.pcmpeqd(v, v);
                            } else {
                                cc.pxor(v, v);
                            }
                        };
                        auto applyXmm = [&](const asmjit::x86::Vec& d, const asmjit::x86::Vec& s) {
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
                        auto foldXmmToAcc = [&](bool doReset) {
                            applyXmm(v0, v1);
                            applyXmm(v2, v3);
                            applyXmm(v0, v2);
                            cc.pshufd(vt0, v0, asmjit::imm(0x4E));
                            applyXmm(v0, vt0);
                            cc.pshufd(vt0, v0, asmjit::imm(0xB1));
                            applyXmm(v0, vt0);
                            cc.movd(hsum, v0);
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
                                resetXmm(v0);
                                resetXmm(v1);
                                resetXmm(v2);
                                resetXmm(v3);
                            }
                        };
                        cc.cmp(lenVal, asmjit::imm(4));
                        cc.jb(skipVec);
                        resetXmm(v0);
                        resetXmm(v1);
                        resetXmm(v2);
                        resetXmm(v3);
                        cc.cmp(lenVal, asmjit::imm(16));
                        cc.jb(tryTail4);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -16);
                        cc.cmp(iv, lenM);
                        cc.ja(tryTail4);
                        cc.bind(loop16);
                        if (rl.hasSuspendPoll) {
                            asmjit::Label skipPoll = cc.new_label();
                            cc.sub(lctx.pollCounter, asmjit::imm(16));
                            cc.jg(skipPoll);
                            cc.mov(lctx.pollCounter, asmjit::imm(pollStride));
                            foldXmmToAcc(false);
                            lctx.SyncFrameState(rl.pollFrameState);
                            asmjit::x86::Gp stop = cc.new_gp32("v128_pstop");
                            asmjit::InvokeNode* pCall = nullptr;
                            cc.invoke(asmjit::Out(pCall), asmjit::imm(&JitPollSuspendSteps),
                                      asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
                            pCall->set_arg(0, lctx.regsPtr);
                            pCall->set_arg(1, asmjit::imm(pollStride));
                            pCall->set_arg(2, asmjit::imm(rl.pollFrameState.bcIp));
                            pCall->set_ret(0, stop);
                            cc.test(stop, stop);
                            cc.jnz(lctx.exitLabel);
                            resetXmm(v0);
                            resetXmm(v1);
                            resetXmm(v2);
                            resetXmm(v3);
                            cc.bind(skipPoll);
                        }
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        cc.movdqu(vt0, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 0));
                        applyXmm(v0, vt0);
                        cc.movdqu(vt1, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 16));
                        applyXmm(v1, vt1);
                        cc.movdqu(vt0, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 32));
                        applyXmm(v2, vt0);
                        cc.movdqu(vt1, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 48));
                        applyXmm(v3, vt1);
                        cc.add(iv, asmjit::imm(16));
                        cc.cmp(iv, lenM);
                        cc.jbe(loop16);
                        cc.bind(tryTail4);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -4);
                        cc.cmp(iv, lenM);
                        cc.ja(foldExit);
                        cc.bind(loop4);
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        cc.movdqu(vt0, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 0));
                        applyXmm(v0, vt0);
                        cc.add(iv, asmjit::imm(4));
                        cc.cmp(iv, lenM);
                        cc.jbe(loop4);
                        cc.bind(foldExit);
                        foldXmmToAcc(false);
                    }
                    cc.bind(skipVec);
                }
                auto uit = scalarUnrollByPreheader.find(static_cast<BlockId>(bi));
                if (uit != scalarUnrollByPreheader.end() && uit->second->header == tgt) {
                    const SsaScalarUnrollLoop& ul = *uit->second;
                    const IrBlock& bodyBlk = fn.blocks[ul.body];
                    const asmjit::x86::Gp& iv = lctx.gpVals.at(ul.ivPhi);
                    const asmjit::x86::Gp& lim = lctx.gpVals.at(ul.limitVal);
                    asmjit::Label skipUnroll = cc.new_label();
                    asmjit::Label unrollLoop = cc.new_label();
                    asmjit::x86::Gp limM4 = cc.new_gp32("su_lm4");
                    cc.cmp(lim, asmjit::imm(4));
                    if (ul.isUnsignedPred) {
                        cc.jb(skipUnroll);
                    } else {
                        cc.jl(skipUnroll);
                    }
                    ssa_lower_detail::EmitAddImmNoPrefix(cc, limM4, lim, -4);
                    cc.cmp(iv, limM4);
                    if (ul.isUnsignedPred) {
                        cc.ja(skipUnroll);
                    } else {
                        cc.jg(skipUnroll);
                    }
                    // Hoist invariant constant-divisor magic multipliers out of the unrolled loop.
                    std::unordered_map<std::uint64_t, asmjit::x86::Gp> hoistedMagic;
                    const std::size_t maxHoisted = (kPtrBytes == 8) ? 4u : (ul.carriedPhiNext.size() <= 3u ? 1u : 0u);
                    for (std::size_t opIdx : ul.bodyOpIndices) {
                        if (hoistedMagic.size() >= maxHoisted) {
                            break;
                        }
                        const IrInst& bIns = bodyBlk.insts[opIdx];
                        if (bIns.op != IrOp::DivI32 && bIns.op != IrOp::ModI32 && bIns.op != IrOp::DivU32 &&
                            bIns.op != IrOp::ModU32) {
                            continue;
                        }
                        auto cit = lctx.constInts.find(bIns.args[1]);
                        if (cit == lctx.constInts.end()) {
                            continue;
                        }
                        const bool isUnsigned = (bIns.op == IrOp::DivU32 || bIns.op == IrOp::ModU32);
                        const std::uint32_t rawDiv = static_cast<std::uint32_t>(cit->second);
                        if (isUnsigned && (rawDiv <= 1u || (rawDiv & (rawDiv - 1u)) == 0u)) {
                            continue;
                        }
                        const std::uint64_t key = (static_cast<std::uint64_t>(isUnsigned ? 1u : 0u) << 32) | rawDiv;
                        if (hoistedMagic.count(key) != 0) {
                            continue;
                        }
                        asmjit::x86::Gp mReg;
                        if constexpr (kPtrBytes == 8) {
                            mReg = cc.new_gp64("su_mag64");
                            if (isUnsigned) {
                                const auto mg = ssa_lower_detail::ComputeUnsignedDivMagic(rawDiv);
                                cc.mov(mReg, asmjit::imm(static_cast<std::uint64_t>(mg.multiplier)));
                            } else {
                                const auto mg =
                                    ssa_lower_detail::ComputeSignedDivMagic(static_cast<std::int32_t>(rawDiv));
                                cc.mov(mReg, asmjit::imm(static_cast<std::int64_t>(mg.multiplier)));
                            }
                        } else {
                            mReg = cc.new_gp32("su_mag32");
                            if (isUnsigned) {
                                const auto mg = ssa_lower_detail::ComputeUnsignedDivMagic(rawDiv);
                                cc.mov(mReg, asmjit::imm(mg.multiplier));
                            } else {
                                const auto mg =
                                    ssa_lower_detail::ComputeSignedDivMagic(static_cast<std::int32_t>(rawDiv));
                                cc.mov(mReg, asmjit::imm(mg.multiplier));
                            }
                        }
                        hoistedMagic[key] = mReg;
                    }
                    // Keep x86-32 spill-free (8 GPRs total): parallel IVs and multi-acc split only on x64.
                    const bool parallelIv = (kPtrBytes == 8);
                    const bool splitIntAcc = (ul.accPhi != kInvalidValue && ul.accNext != kInvalidValue &&
                                              (ul.accOp == IrOp::AddI32 || ul.accOp == IrOp::XorI32 ||
                                               ul.accOp == IrOp::OrI32 || ul.accOp == IrOp::AndI32));
                    const int accLanes = (kPtrBytes == 8) ? 4 : 1;
                    asmjit::x86::Gp accRegs[4];
                    auto applyAccOp = [&](const asmjit::x86::Gp& d, const asmjit::x86::Gp& s) {
                        if (ul.accOp == IrOp::AddI32) {
                            cc.add(d, s);
                        } else if (ul.accOp == IrOp::XorI32) {
                            cc.xor_(d, s);
                        } else if (ul.accOp == IrOp::OrI32) {
                            cc.or_(d, s);
                        } else {
                            cc.and_(d, s);
                        }
                    };
                    auto resetAccLane = [&](const asmjit::x86::Gp& d) {
                        if (ul.accOp == IrOp::AndI32) {
                            cc.mov(d, asmjit::imm(-1));
                        } else {
                            cc.xor_(d, d);
                        }
                    };
                    auto foldSplitAcc = [&](bool doReset) {
                        if (accLanes == 4) {
                            applyAccOp(accRegs[0], accRegs[1]);
                            applyAccOp(accRegs[2], accRegs[3]);
                            applyAccOp(accRegs[0], accRegs[2]);
                        } else if (accLanes == 2) {
                            applyAccOp(accRegs[0], accRegs[1]);
                        }
                        if (doReset) {
                            for (int a = 1; a < accLanes; ++a) {
                                resetAccLane(accRegs[a]);
                            }
                        }
                    };
                    if (splitIntAcc) {
                        accRegs[0] = lctx.gpVals.at(ul.accPhi);
                        for (int a = 1; a < accLanes; ++a) {
                            accRegs[a] = cc.new_gp32("su_acc");
                            resetAccLane(accRegs[a]);
                        }
                    }
                    cc.bind(unrollLoop);
                    if (ul.hasSuspendPoll) {
                        asmjit::Label skipPoll = cc.new_label();
                        cc.sub(lctx.pollCounter, asmjit::imm(4));
                        cc.jg(skipPoll);
                        cc.mov(lctx.pollCounter, asmjit::imm(pollStride));
                        if (splitIntAcc) {
                            foldSplitAcc(true);
                        }
                        lctx.SyncFrameState(ul.pollFrameState);
                        asmjit::x86::Gp stop = cc.new_gp32("su_pstop");
                        asmjit::InvokeNode* pCall = nullptr;
                        cc.invoke(asmjit::Out(pCall), asmjit::imm(&JitPollSuspendSteps),
                                  asmjit::FuncSignature::build<asDWORD, asSVMRegisters*, asDWORD, asDWORD*>());
                        pCall->set_arg(0, lctx.regsPtr);
                        pCall->set_arg(1, asmjit::imm(pollStride));
                        pCall->set_arg(2, asmjit::imm(ul.pollFrameState.bcIp));
                        pCall->set_ret(0, stop);
                        cc.test(stop, stop);
                        cc.jnz(lctx.exitLabel);
                        cc.bind(skipPoll);
                    }
                    // On x64 derive iv+1..iv+3 from header iv; on x86-32 step iv in place to avoid spills.
                    asmjit::x86::Gp ivLanes[4];
                    ivLanes[0] = iv;
                    if (parallelIv) {
                        for (int u = 1; u < 4; ++u) {
                            ivLanes[u] = cc.new_gp32("su_iv");
                            ssa_lower_detail::EmitAddImmNoPrefix(cc, ivLanes[u], iv, u);
                        }
                    } else {
                        for (int u = 1; u < 4; ++u) {
                            ivLanes[u] = iv;
                        }
                    }
                    std::unordered_map<ValueId, asmjit::x86::Gp> curGp;
                    std::unordered_map<ValueId, asmjit::x86::Vec> curXmm;
                    for (const auto& [phiId, nxtId] : ul.carriedPhiNext) {
                        (void)nxtId;
                        if (phiId == ul.ivPhi || (splitIntAcc && phiId == ul.accPhi)) {
                            continue;
                        }
                        if (lctx.valTypes.at(phiId) == IrType::F32) {
                            curXmm[phiId] = lctx.xmmVals.at(phiId);
                        } else {
                            curGp[phiId] = lctx.gpVals.at(phiId);
                        }
                    }
                    auto resolveGp = [&](ValueId id, const std::unordered_map<ValueId, asmjit::x86::Gp>& localGp) {
                        auto lit = localGp.find(id);
                        if (lit != localGp.end()) {
                            return lit->second;
                        }
                        auto pit = curGp.find(id);
                        if (pit != curGp.end()) {
                            return pit->second;
                        }
                        return lctx.gpVals.at(id);
                    };
                    auto resolveXmm = [&](ValueId id, const std::unordered_map<ValueId, asmjit::x86::Vec>& localXmm) {
                        auto lit = localXmm.find(id);
                        if (lit != localXmm.end()) {
                            return lit->second;
                        }
                        auto pit = curXmm.find(id);
                        if (pit != curXmm.end()) {
                            return pit->second;
                        }
                        return lctx.xmmVals.at(id);
                    };
                    auto getConstI32 = [&](ValueId id, std::int32_t& out) -> bool {
                        auto cit = lctx.constInts.find(id);
                        if (cit != lctx.constInts.end()) {
                            out = static_cast<std::int32_t>(cit->second);
                            return true;
                        }
                        return false;
                    };
                    bool ivNextUsedInBody = false;
                    bool ivPhiUsedAfterIvNext = false;
                    bool seenIvNext = false;
                    for (std::size_t opIdx : ul.bodyOpIndices) {
                        const IrInst& bIns = bodyBlk.insts[opIdx];
                        if (bIns.id == ul.ivNext) {
                            seenIvNext = true;
                            continue;
                        }
                        for (ValueId a : bIns.args) {
                            if (a == ul.ivNext) {
                                ivNextUsedInBody = true;
                            }
                            if (seenIvNext && a == ul.ivPhi) {
                                ivPhiUsedAfterIvNext = true;
                            }
                        }
                    }
                    const bool stepIvInPlace = (!parallelIv && !ivNextUsedInBody && !ivPhiUsedAfterIvNext);
                    for (int u = 0; u < 4; ++u) {
                        std::unordered_map<ValueId, asmjit::x86::Gp> locGp;
                        std::unordered_map<ValueId, asmjit::x86::Vec> locXmm;
                        if (parallelIv || stepIvInPlace) {
                            locGp[ul.ivPhi] = parallelIv ? ivLanes[u] : iv;
                        }
                        if (parallelIv && u < 3) {
                            locGp[ul.ivNext] = ivLanes[u + 1];
                        }
                        for (std::size_t opIdx : ul.bodyOpIndices) {
                            const IrInst& bIns = bodyBlk.insts[opIdx];
                            if (bIns.id == ul.ivNext) {
                                if (parallelIv) {
                                    if (u == 3 && ivNextUsedInBody) {
                                        asmjit::x86::Gp iv4 = cc.new_gp32("su_iv4");
                                        ssa_lower_detail::EmitAddImmNoPrefix(cc, iv4, iv, 4);
                                        locGp[ul.ivNext] = iv4;
                                    }
                                    continue;
                                }
                                if (stepIvInPlace) {
                                    cc.inc(iv);
                                    continue;
                                }
                            }
                            if (splitIntAcc && bIns.id == ul.accNext) {
                                const ValueId termId = (bIns.args[0] == ul.accPhi) ? bIns.args[1] : bIns.args[0];
                                const asmjit::x86::Gp targetAcc = accRegs[u % accLanes];
                                std::int32_t immTerm = 0;
                                if (getConstI32(termId, immTerm)) {
                                    if (ul.accOp == IrOp::AddI32) {
                                        cc.add(targetAcc, asmjit::imm(immTerm));
                                    } else if (ul.accOp == IrOp::XorI32) {
                                        cc.xor_(targetAcc, asmjit::imm(immTerm));
                                    } else if (ul.accOp == IrOp::OrI32) {
                                        cc.or_(targetAcc, asmjit::imm(immTerm));
                                    } else {
                                        cc.and_(targetAcc, asmjit::imm(immTerm));
                                    }
                                } else {
                                    applyAccOp(targetAcc, resolveGp(termId, locGp));
                                }
                                locGp[ul.accNext] = targetAcc;
                                continue;
                            }
                            if (bIns.type == IrType::F32) {
                                asmjit::x86::Vec dst = cc.new_xmm("su_f");
                                locXmm[bIns.id] = dst;
                                if (bIns.op == IrOp::BitcastI32ToF32) {
                                    cc.movd(dst, resolveGp(bIns.args[0], locGp));
                                } else if (bIns.op == IrOp::NegF32) {
                                    asmjit::x86::Gp b = cc.new_gp32("su_nf");
                                    cc.movd(b, resolveXmm(bIns.args[0], locXmm));
                                    cc.xor_(b, asmjit::imm(0x80000000u));
                                    cc.movd(dst, b);
                                } else {
                                    cc.movaps(dst, resolveXmm(bIns.args[0], locXmm));
                                    const asmjit::x86::Vec rhs = resolveXmm(bIns.args[1], locXmm);
                                    if (bIns.op == IrOp::AddF32) {
                                        cc.addss(dst, rhs);
                                    } else if (bIns.op == IrOp::SubF32) {
                                        cc.subss(dst, rhs);
                                    } else if (bIns.op == IrOp::MulF32) {
                                        cc.mulss(dst, rhs);
                                    } else if (bIns.op == IrOp::DivF32) {
                                        cc.divss(dst, rhs);
                                    }
                                }
                                continue;
                            }
                            asmjit::x86::Gp dst = cc.new_gp32("su_i");
                            locGp[bIns.id] = dst;
                            std::int32_t immR = 0;
                            switch (bIns.op) {
                            case IrOp::AddI32:
                                if (getConstI32(bIns.args[1], immR)) {
                                    ssa_lower_detail::EmitAddImmNoPrefix(cc, dst, resolveGp(bIns.args[0], locGp), immR);
                                } else {
                                    cc.mov(dst, resolveGp(bIns.args[0], locGp));
                                    cc.add(dst, resolveGp(bIns.args[1], locGp));
                                }
                                break;
                            case IrOp::SubI32:
                                if (getConstI32(bIns.args[1], immR) && immR != INT_MIN) {
                                    ssa_lower_detail::EmitAddImmNoPrefix(cc, dst, resolveGp(bIns.args[0], locGp),
                                                                         -immR);
                                } else {
                                    cc.mov(dst, resolveGp(bIns.args[0], locGp));
                                    if (getConstI32(bIns.args[1], immR)) {
                                        cc.sub(dst, asmjit::imm(immR));
                                    } else {
                                        cc.sub(dst, resolveGp(bIns.args[1], locGp));
                                    }
                                }
                                break;
                            case IrOp::MulI32:
                                if (getConstI32(bIns.args[1], immR)) {
                                    cc.imul(dst, resolveGp(bIns.args[0], locGp), asmjit::imm(immR));
                                } else {
                                    cc.mov(dst, resolveGp(bIns.args[0], locGp));
                                    cc.imul(dst, resolveGp(bIns.args[1], locGp));
                                }
                                break;
                            case IrOp::AndI32:
                            case IrOp::OrI32:
                            case IrOp::XorI32: {
                                cc.mov(dst, resolveGp(bIns.args[0], locGp));
                                const bool isImm = getConstI32(bIns.args[1], immR);
                                if (bIns.op == IrOp::AndI32) {
                                    if (isImm) {
                                        cc.and_(dst, asmjit::imm(immR));
                                    } else {
                                        cc.and_(dst, resolveGp(bIns.args[1], locGp));
                                    }
                                } else if (bIns.op == IrOp::OrI32) {
                                    if (isImm) {
                                        cc.or_(dst, asmjit::imm(immR));
                                    } else {
                                        cc.or_(dst, resolveGp(bIns.args[1], locGp));
                                    }
                                } else {
                                    if (isImm) {
                                        cc.xor_(dst, asmjit::imm(immR));
                                    } else {
                                        cc.xor_(dst, resolveGp(bIns.args[1], locGp));
                                    }
                                }
                                break;
                            }
                            case IrOp::ShlI32:
                            case IrOp::ShrI32:
                            case IrOp::SarI32: {
                                cc.mov(dst, resolveGp(bIns.args[0], locGp));
                                if (getConstI32(bIns.args[1], immR)) {
                                    const std::uint32_t sh = static_cast<std::uint32_t>(immR) & 31u;
                                    if (bIns.op == IrOp::ShlI32) {
                                        cc.shl(dst, asmjit::imm(sh));
                                    } else if (bIns.op == IrOp::ShrI32) {
                                        cc.shr(dst, asmjit::imm(sh));
                                    } else {
                                        cc.sar(dst, asmjit::imm(sh));
                                    }
                                } else {
                                    asmjit::x86::Gp cnt = cc.new_gp32("su_sh");
                                    cc.mov(cnt, resolveGp(bIns.args[1], locGp));
                                    if (bIns.op == IrOp::ShlI32) {
                                        cc.shl(dst, cnt);
                                    } else if (bIns.op == IrOp::ShrI32) {
                                        cc.shr(dst, cnt);
                                    } else {
                                        cc.sar(dst, cnt);
                                    }
                                }
                                break;
                            }
                            case IrOp::NegI32:
                                cc.mov(dst, resolveGp(bIns.args[0], locGp));
                                cc.neg(dst);
                                break;
                            case IrOp::NotI32:
                                cc.mov(dst, resolveGp(bIns.args[0], locGp));
                                cc.not_(dst);
                                break;
                            case IrOp::Sext8:
                                cc.movsx(dst, resolveGp(bIns.args[0], locGp).r8());
                                break;
                            case IrOp::Sext16:
                                cc.movsx(dst, resolveGp(bIns.args[0], locGp).r16());
                                break;
                            case IrOp::Zext8:
                                cc.movzx(dst, resolveGp(bIns.args[0], locGp).r8());
                                break;
                            case IrOp::Zext16:
                                cc.movzx(dst, resolveGp(bIns.args[0], locGp).r16());
                                break;
                            case IrOp::BitcastF32ToI32:
                                cc.movd(dst, resolveXmm(bIns.args[0], locXmm));
                                break;
                            case IrOp::DivI32:
                            case IrOp::ModI32: {
                                (void)getConstI32(bIns.args[1], immR);
                                const std::uint64_t mKey = static_cast<std::uint32_t>(immR);
                                auto mit = hoistedMagic.find(mKey);
                                const asmjit::x86::Gp* mp = (mit != hoistedMagic.end()) ? &mit->second : nullptr;
                                ssa_lower_detail::EmitConstSignedDivMod(cc, bIns.op == IrOp::ModI32,
                                                                        resolveGp(bIns.args[0], locGp), immR, dst, mp);
                                break;
                            }
                            case IrOp::DivU32:
                            case IrOp::ModU32: {
                                (void)getConstI32(bIns.args[1], immR);
                                const std::uint64_t mKey = (1ULL << 32) | static_cast<std::uint32_t>(immR);
                                auto mit = hoistedMagic.find(mKey);
                                const asmjit::x86::Gp* mp = (mit != hoistedMagic.end()) ? &mit->second : nullptr;
                                ssa_lower_detail::EmitConstUnsignedDivMod(cc, bIns.op == IrOp::ModU32,
                                                                          resolveGp(bIns.args[0], locGp),
                                                                          static_cast<std::uint32_t>(immR), dst, mp);
                                break;
                            }
                            case IrOp::Cmp: {
                                const IrType lt = lctx.valTypes.at(bIns.args[0]);
                                if (lt == IrType::F32) {
                                    asmjit::Label tL = cc.new_label();
                                    asmjit::Label fL = cc.new_label();
                                    asmjit::Label dL = cc.new_label();
                                    lctx.EmitFloatCmpBranch(bIns.pred, resolveXmm(bIns.args[0], locXmm),
                                                            resolveXmm(bIns.args[1], locXmm), tL, fL);
                                    cc.bind(tL);
                                    cc.mov(dst, asmjit::imm(1));
                                    cc.jmp(dL);
                                    cc.bind(fL);
                                    cc.xor_(dst, dst);
                                    cc.bind(dL);
                                } else {
                                    cc.xor_(dst, dst);
                                    if (getConstI32(bIns.args[1], immR)) {
                                        cc.cmp(resolveGp(bIns.args[0], locGp), asmjit::imm(immR));
                                    } else {
                                        cc.cmp(resolveGp(bIns.args[0], locGp), resolveGp(bIns.args[1], locGp));
                                    }
                                    switch (bIns.pred) {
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
                                    default:
                                        cc.setae(dst.r8());
                                        break;
                                    }
                                }
                                break;
                            }
                            default:
                                break;
                            }
                        }
                        std::unordered_map<ValueId, asmjit::x86::Gp> nextGp;
                        std::unordered_map<ValueId, asmjit::x86::Vec> nextXmm;
                        for (const auto& [phiId, nxtId] : ul.carriedPhiNext) {
                            if (((parallelIv || stepIvInPlace) && phiId == ul.ivPhi) ||
                                (splitIntAcc && phiId == ul.accPhi)) {
                                continue;
                            }
                            if (lctx.valTypes.at(phiId) == IrType::F32) {
                                nextXmm[phiId] = resolveXmm(nxtId, locXmm);
                            } else {
                                nextGp[phiId] = resolveGp(nxtId, locGp);
                            }
                        }
                        curGp = std::move(nextGp);
                        curXmm = std::move(nextXmm);
                    }
                    for (const auto& [phiId, nxtId] : ul.carriedPhiNext) {
                        (void)nxtId;
                        if (((parallelIv || stepIvInPlace) && phiId == ul.ivPhi) ||
                            (splitIntAcc && phiId == ul.accPhi)) {
                            continue;
                        }
                        if (lctx.valTypes.at(phiId) == IrType::F32) {
                            cc.movaps(lctx.xmmVals.at(phiId), curXmm.at(phiId));
                        } else {
                            cc.mov(lctx.gpVals.at(phiId), curGp.at(phiId));
                        }
                    }
                    if (parallelIv) {
                        cc.add(iv, asmjit::imm(4));
                    }
                    cc.cmp(iv, limM4);
                    if (ul.isUnsignedPred) {
                        cc.jbe(unrollLoop);
                    } else {
                        cc.jle(unrollLoop);
                    }
                    if (splitIntAcc && accLanes > 1) {
                        foldSplitAcc(false);
                    }
                    cc.bind(skipUnroll);
                }
                if (tgt != nextReachableBlock[bi]) {
                    cc.jmp(lctx.blockLabels[tgt]);
                }
                break;
            }
            case IrOp::BranchCond: {
                const BlockId tBlk = blk.succs[0];
                const BlockId fBlk = blk.succs[1];
                const bool tMoves = lctx.HasPhiMoves(static_cast<BlockId>(bi), tBlk);
                const bool fMoves = lctx.HasPhiMoves(static_cast<BlockId>(bi), fBlk);
                const bool fFallthrough = (!tMoves && !fMoves && fBlk == nextReachableBlock[bi]);
                asmjit::Label tEdge = tMoves ? cc.new_label() : lctx.blockLabels[tBlk];
                asmjit::Label fEdge = fMoves ? cc.new_label() : lctx.blockLabels[fBlk];
                if (fusedCmps.count(ins.args[0]) != 0) {
                    const IrInst* cmp = lctx.defInsts.at(ins.args[0]);
                    if (lctx.valTypes.at(cmp->args[0]) == IrType::F32) {
                        lctx.EmitFloatCmpBranch(cmp->pred, lctx.xmmVals.at(cmp->args[0]), lctx.xmmVals.at(cmp->args[1]),
                                                tEdge, fEdge, !fFallthrough);
                    } else if (lctx.immFolded.count(cmp->args[1]) != 0) {
                        lctx.EmitIntCmpBranchImm(cmp->pred, lctx.gpVals.at(cmp->args[0]),
                                                 static_cast<std::int32_t>(lctx.constInts.at(cmp->args[1])), tEdge,
                                                 fEdge, !fFallthrough);
                    } else {
                        lctx.EmitIntOrPtrCmpBranch(cmp->pred, lctx.gpVals.at(cmp->args[0]),
                                                   lctx.gpVals.at(cmp->args[1]), tEdge, fEdge, !fFallthrough);
                    }
                } else {
                    cc.test(lctx.gpVals.at(ins.args[0]), lctx.gpVals.at(ins.args[0]));
                    cc.jnz(tEdge);
                    if (!fFallthrough) {
                        cc.jmp(fEdge);
                    }
                }
                if (tMoves) {
                    cc.bind(tEdge);
                    lctx.EmitPhiMoves(static_cast<BlockId>(bi), tBlk);
                    cc.jmp(lctx.blockLabels[tBlk]);
                }
                if (fMoves) {
                    cc.bind(fEdge);
                    lctx.EmitPhiMoves(static_cast<BlockId>(bi), fBlk);
                    if (fBlk != nextReachableBlock[bi]) {
                        cc.jmp(lctx.blockLabels[fBlk]);
                    }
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
        obsExit->set_arg(4, asmjit::imm(ssaEntryDetail));
    }
#endif
    cc.bind(declineExitLabel);
    cc.end_func();
    return true;
}

bool EmitTier2SsaFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                          const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                          JitCompilerStats& stats, SsaOptStats* outOptStats, std::uint32_t codeGeneration,
                          bool requireProfitable) {
    IrFunction irFn;
    if (!BuildSsaFromBytecode(func, bc, analysis, config, irFn)) {
        return false;
    }
    SsaOptStats localStats;
    SsaOptStats& optStats = (outOptStats != nullptr) ? *outOptStats : localStats;
    RunSsaOptPasses(irFn, config, &optStats);
    optStats.profitableDecision = IsSsaProfitable(irFn, optStats, analysis);
    if (requireProfitable && !optStats.profitableDecision) {
        return false;
    }
    std::string err;
    if (!VerifySsaFunction(irFn, err)) {
        return false;
    }
    return LowerSsaToAsmJit(cc, irFn, analysis, config, caps, stats, codeGeneration, &optStats);
}

bool EmitThinArraySsaFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                              const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                              SsaOptStats* outOptStats) {
    if (!config.enableThinEntry || !config.arrayAccessFastPath || !config.arrayAccess.IsValid() || func == nullptr ||
        bc == nullptr || !caps.hasSse2) {
        return false;
    }
    auto* impl = static_cast<asCScriptFunction*>(func);
    if (impl->funcType != asFUNC_SCRIPT || impl->scriptData == nullptr || impl->objectType != nullptr ||
        impl->DoesReturnOnStack() || impl->scriptData->tryCatchInfo.GetLength() != 0 ||
        impl->parameterTypes.GetLength() != 1) {
        return false;
    }
    const asCDataType& pt = impl->parameterTypes[0];
    if (!pt.IsObjectHandle() || pt.IsReference()) {
        return false;
    }
    const asCObjectType* ot = static_cast<const asCObjectType*>(pt.GetTypeInfo());
    if (ot == nullptr || ot->GetName() == nullptr || config.arrayAccess.templateName != ot->GetName() ||
        ot->templateSubTypes.GetLength() != 1) {
        return false;
    }
    const asCDataType& sub = ot->templateSubTypes[0];
    if (sub.IsObject() || sub.IsObjectHandle() || sub.IsReference() || sub.GetSizeInMemoryBytes() != 4) {
        return false;
    }
    const asCDataType& rt = impl->returnType;
    if (rt.GetTokenType() == ttVoid || rt.IsObject() || rt.IsObjectHandle() || rt.IsReference() || rt.IsDoubleType() ||
        rt.GetSizeInMemoryBytes() != 4) {
        return false;
    }

    IrFunction irFn;
    if (!BuildSsaFromBytecode(func, bc, analysis, config, irFn) || irFn.hasCalls || irFn.isVoidReturn) {
        return false;
    }
    SsaOptStats localStats;
    SsaOptStats& optStats = (outOptStats != nullptr) ? *outOptStats : localStats;
    RunSsaOptPasses(irFn, config, &optStats);
    optStats.profitableDecision = IsSsaProfitable(irFn, optStats, analysis);
    if (!optStats.profitableDecision) {
        return false;
    }
    std::string err;
    if (!VerifySsaFunction(irFn, err) || irFn.blocks.empty() || irFn.idom.size() != irFn.blocks.size()) {
        return false;
    }

    // Reject polls, OSR dispatch, and writes so any bail returns cleanly with zero side effects.
    for (const auto& blk : irFn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead) {
                continue;
            }
            switch (ins.op) {
            case IrOp::ConstI32:
            case IrOp::ConstF32:
            case IrOp::Phi:
            case IrOp::AddI32:
            case IrOp::SubI32:
            case IrOp::MulI32:
            case IrOp::AndI32:
            case IrOp::OrI32:
            case IrOp::XorI32:
            case IrOp::ShlI32:
            case IrOp::ShrI32:
            case IrOp::SarI32:
            case IrOp::NegI32:
            case IrOp::NotI32:
            case IrOp::AddF32:
            case IrOp::SubF32:
            case IrOp::MulF32:
            case IrOp::DivF32:
            case IrOp::NegF32:
            case IrOp::Cmp:
            case IrOp::NullCheck:
            case IrOp::FreeSlot:
            case IrOp::ArrayDataLoad:
            case IrOp::ArrayLenLoad:
            case IrOp::BoundsCheck:
            case IrOp::LoadElem32:
            case IrOp::Jump:
            case IrOp::BranchCond:
            case IrOp::Return:
                break;
            case IrOp::LoadSlotPtr:
                if (ins.imm != 0) {
                    return false;
                }
                break;
            default:
                return false;
            }
        }
    }

    asmjit::FuncNode* fnNode = cc.add_func(asmjit::FuncSignature::build<std::uint32_t, void*, std::uint32_t*>());
    asmjit::x86::Gp arrArg = cc.new_gp_ptr("ta_arr");
    asmjit::x86::Gp outRet = cc.new_gp_ptr("ta_out");
    fnNode->set_arg(0, arrArg);
    fnNode->set_arg(1, outRet);

    asmjit::Label bailLabel = cc.new_label();
    asmjit::Label exitLabel = cc.new_label();
    asmjit::x86::Gp retCode = cc.new_gp32("ta_rc");
    cc.test(arrArg, arrArg);
    cc.jz(bailLabel);

    std::vector<asmjit::Label> blockLabels(irFn.blocks.size());
    for (std::size_t i = 0; i < irFn.blocks.size(); ++i) {
        blockLabels[i] = cc.new_label();
    }

    std::unordered_map<ValueId, asmjit::x86::Gp> gpVals;
    std::unordered_map<ValueId, asmjit::x86::Vec> xmmVals;
    std::unordered_map<ValueId, IrType> valTypes;
    std::unordered_map<ValueId, std::int64_t> constInts;
    std::unordered_set<ValueId> immFolded;
    std::unordered_map<ValueId, const IrInst*> defInsts;
    std::unordered_map<ValueId, bool> canFoldImm;

    for (const auto& blk : irFn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead || ins.id == kInvalidValue) {
                continue;
            }
            valTypes[ins.id] = ins.type;
            defInsts[ins.id] = &ins;
            if (ins.op == IrOp::ConstI32) {
                constInts[ins.id] = ins.imm;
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
    for (const auto& blk : irFn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead) {
                continue;
            }
            for (const auto& [pb, pv] : ins.phiIn) {
                (void)pb;
                disallowImm(pv);
            }
            const bool rhsImmOk =
                (ins.op == IrOp::AddI32 || ins.op == IrOp::SubI32 || ins.op == IrOp::MulI32 || ins.op == IrOp::AndI32 ||
                 ins.op == IrOp::OrI32 || ins.op == IrOp::XorI32 || ins.op == IrOp::ShlI32 || ins.op == IrOp::ShrI32 ||
                 ins.op == IrOp::SarI32 || ins.op == IrOp::Cmp);
            for (std::size_t ai = 0; ai < ins.args.size(); ++ai) {
                if (ai == 1 && rhsImmOk && (ins.op != IrOp::Cmp || valTypes.at(ins.args[0]) == IrType::I32)) {
                    continue;
                }
                disallowImm(ins.args[ai]);
            }
        }
    }
    for (const auto& [vid, ok] : canFoldImm) {
        if (ok) {
            immFolded.insert(vid);
        }
    }

    std::vector<std::pair<ValueId, ValueId>> nullAliases;
    for (const auto& blk : irFn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead || ins.id == kInvalidValue || immFolded.count(ins.id) != 0) {
                continue;
            }
            if (ins.op == IrOp::LoadSlotPtr && ins.imm == 0) {
                gpVals[ins.id] = arrArg;
                continue;
            }
            if (ins.op == IrOp::NullCheck && ins.args.size() == 1) {
                nullAliases.push_back({ins.id, ins.args[0]});
                continue;
            }
            if (ins.type == IrType::F32) {
                xmmVals[ins.id] = cc.new_xmm("ta_f");
            } else if (ins.type == IrType::Ptr) {
                gpVals[ins.id] = cc.new_gp_ptr("ta_p");
            } else {
                gpVals[ins.id] = cc.new_gp32("ta_i");
            }
        }
    }
    for (const auto& [dstId, srcId] : nullAliases) {
        ValueId root = srcId;
        std::size_t guard = 0;
        while (gpVals.find(root) == gpVals.end() && guard++ < nullAliases.size()) {
            auto dit = defInsts.find(root);
            if (dit == defInsts.end() || dit->second->op != IrOp::NullCheck || dit->second->args.size() != 1) {
                break;
            }
            root = dit->second->args[0];
        }
        gpVals[dstId] = (gpVals.find(root) != gpVals.end()) ? gpVals[root] : arrArg;
    }

    std::unordered_map<BlockId, const SsaReductionLoop*> reductionByPreheader;
    for (const auto& rl : irFn.reductionLoops) {
        reductionByPreheader[rl.preheader] = &rl;
    }
    std::vector<BlockId> nextReachable(irFn.blocks.size(), kInvalidBlock);
    {
        BlockId nextLive = kInvalidBlock;
        for (std::size_t bi = irFn.blocks.size(); bi-- > 0;) {
            nextReachable[bi] = nextLive;
            if (irFn.idom[bi] != kInvalidBlock) {
                nextLive = static_cast<BlockId>(bi);
            }
        }
    }
    std::unordered_map<ValueId, std::size_t> useCount;
    for (const auto& blk : irFn.blocks) {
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
    for (const auto& blk : irFn.blocks) {
        for (const auto& ins : blk.insts) {
            if (!ins.isDead && ins.op == IrOp::BranchCond && ins.args.size() == 1) {
                auto dit = defInsts.find(ins.args[0]);
                if (dit != defInsts.end() && dit->second->op == IrOp::Cmp && useCount[ins.args[0]] == 1) {
                    fusedCmps.insert(ins.args[0]);
                }
            }
        }
    }

    auto emitPhiMoves = [&](BlockId fromBlk, BlockId toBlk) {
        const IrBlock& dst = irFn.blocks[toBlk];
        for (const auto& ins : dst.insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.op != IrOp::Phi) {
                break;
            }
            for (const auto& [pb, pv] : ins.phiIn) {
                if (pb == fromBlk && pv != ins.id) {
                    if (ins.type == IrType::F32) {
                        cc.movaps(xmmVals.at(ins.id), xmmVals.at(pv));
                    } else {
                        cc.mov(gpVals.at(ins.id), gpVals.at(pv));
                    }
                    break;
                }
            }
        }
    };
    auto hasPhiMoves = [&](BlockId fromBlk, BlockId toBlk) -> bool {
        const IrBlock& dst = irFn.blocks[toBlk];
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
    };
    auto emitCondJmp = [&](IrCmpPred pred, const asmjit::Label& tLbl, const asmjit::Label& fLbl, bool emitFalse) {
        switch (pred) {
        case IrCmpPred::Eq:
            cc.je(tLbl);
            break;
        case IrCmpPred::Ne:
            cc.jne(tLbl);
            break;
        case IrCmpPred::Slt:
            cc.jl(tLbl);
            break;
        case IrCmpPred::Sle:
            cc.jle(tLbl);
            break;
        case IrCmpPred::Sgt:
            cc.jg(tLbl);
            break;
        case IrCmpPred::Sge:
            cc.jge(tLbl);
            break;
        case IrCmpPred::Ult:
            cc.jb(tLbl);
            break;
        case IrCmpPred::Ule:
            cc.jbe(tLbl);
            break;
        case IrCmpPred::Ugt:
            cc.ja(tLbl);
            break;
        default:
            cc.jae(tLbl);
            break;
        }
        if (emitFalse) {
            cc.jmp(fLbl);
        }
    };

    std::unordered_map<ValueId, asmjit::x86::Gp> cachedArrBuf;
    for (std::size_t bi = 0; bi < irFn.blocks.size(); ++bi) {
        if (irFn.idom[bi] == kInvalidBlock) {
            continue;
        }
        cachedArrBuf.clear();
        const IrBlock& blk = irFn.blocks[bi];
        cc.bind(blockLabels[bi]);
        for (const auto& ins : blk.insts) {
            if (ins.isDead || ins.op == IrOp::Phi || ins.op == IrOp::FreeSlot || ins.op == IrOp::LoadSlotPtr ||
                fusedCmps.count(ins.id) != 0 || immFolded.count(ins.id) != 0) {
                continue;
            }
            switch (ins.op) {
            case IrOp::ConstI32:
                cc.mov(gpVals.at(ins.id), asmjit::imm(static_cast<std::int32_t>(ins.imm)));
                break;
            case IrOp::ConstF32: {
                asmjit::x86::Gp bits = cc.new_gp32("ta_cfb");
                cc.mov(bits, asmjit::imm(static_cast<std::uint32_t>(ins.imm)));
                cc.movd(xmmVals.at(ins.id), bits);
                break;
            }
            case IrOp::NullCheck: {
                const asmjit::x86::Gp& p = gpVals.at(ins.args[0]);
                if (p.id() != arrArg.id()) {
                    cc.test(p, p);
                    cc.jz(bailLabel);
                }
                break;
            }
            case IrOp::ArrayDataLoad:
            case IrOp::ArrayLenLoad: {
                const ValueId arrId = ins.args[0];
                asmjit::x86::Gp buf;
                auto bit = cachedArrBuf.find(arrId);
                if (bit != cachedArrBuf.end()) {
                    buf = bit->second;
                } else {
                    buf = cc.new_gp_ptr("ta_abuf");
                    cc.mov(buf, asmjit::x86::ptr(gpVals.at(arrId),
                                                 static_cast<std::int32_t>(config.arrayAccess.bufferOffset),
                                                 static_cast<std::uint32_t>(kPtrBytes)));
                    cachedArrBuf[arrId] = buf;
                }
                asmjit::Label zLbl = cc.new_label();
                asmjit::Label dLbl = cc.new_label();
                cc.test(buf, buf);
                cc.jz(zLbl);
                if (ins.op == IrOp::ArrayDataLoad) {
                    cc.lea(gpVals.at(ins.id),
                           asmjit::x86::ptr(buf, static_cast<std::int32_t>(config.arrayAccess.dataOffset)));
                } else {
                    cc.mov(gpVals.at(ins.id),
                           asmjit::x86::dword_ptr(buf, static_cast<std::int32_t>(config.arrayAccess.countOffset)));
                }
                cc.jmp(dLbl);
                cc.bind(zLbl);
                cc.xor_(gpVals.at(ins.id), gpVals.at(ins.id));
                cc.bind(dLbl);
                break;
            }
            case IrOp::BoundsCheck:
                cc.cmp(gpVals.at(ins.args[0]), gpVals.at(ins.args[1]));
                cc.jae(bailLabel);
                break;
            case IrOp::LoadElem32: {
                asmjit::x86::Gp idxZ = cc.new_gp_ptr("ta_eiz");
                if constexpr (kPtrBytes == 8) {
                    cc.mov(idxZ.r32(), gpVals.at(ins.args[1]));
                } else {
                    cc.mov(idxZ, gpVals.at(ins.args[1]));
                }
                const asmjit::x86::Mem mem = asmjit::x86::dword_ptr(gpVals.at(ins.args[0]), idxZ, 2u, 0);
                if (ins.type == IrType::F32) {
                    cc.movss(xmmVals.at(ins.id), mem);
                } else {
                    cc.mov(gpVals.at(ins.id), mem);
                }
                break;
            }
            case IrOp::AddI32:
            case IrOp::SubI32:
            case IrOp::MulI32:
            case IrOp::AndI32:
            case IrOp::OrI32:
            case IrOp::XorI32: {
                const asmjit::x86::Gp& dst = gpVals.at(ins.id);
                if (immFolded.count(ins.args[1]) != 0) {
                    const std::int32_t rv = static_cast<std::int32_t>(constInts.at(ins.args[1]));
                    if (ins.op == IrOp::AddI32) {
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, dst, gpVals.at(ins.args[0]), rv);
                    } else if (ins.op == IrOp::SubI32 && rv != INT_MIN) {
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, dst, gpVals.at(ins.args[0]), -rv);
                    } else if (ins.op == IrOp::MulI32) {
                        cc.imul(dst, gpVals.at(ins.args[0]), asmjit::imm(rv));
                    } else {
                        cc.mov(dst, gpVals.at(ins.args[0]));
                        if (ins.op == IrOp::SubI32) {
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
                cc.mov(dst, gpVals.at(ins.args[0]));
                const asmjit::x86::Gp& rhs = gpVals.at(ins.args[1]);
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
                const asmjit::x86::Gp& dst = gpVals.at(ins.id);
                cc.mov(dst, gpVals.at(ins.args[0]));
                if (immFolded.count(ins.args[1]) != 0) {
                    const std::uint32_t sh = static_cast<std::uint32_t>(constInts.at(ins.args[1])) & 31u;
                    if (ins.op == IrOp::ShlI32) {
                        cc.shl(dst, asmjit::imm(sh));
                    } else if (ins.op == IrOp::ShrI32) {
                        cc.shr(dst, asmjit::imm(sh));
                    } else {
                        cc.sar(dst, asmjit::imm(sh));
                    }
                } else {
                    asmjit::x86::Gp cnt = cc.new_gp32("ta_shc");
                    cc.mov(cnt, gpVals.at(ins.args[1]));
                    if (ins.op == IrOp::ShlI32) {
                        cc.shl(dst, cnt);
                    } else if (ins.op == IrOp::ShrI32) {
                        cc.shr(dst, cnt);
                    } else {
                        cc.sar(dst, cnt);
                    }
                }
                break;
            }
            case IrOp::NegI32:
                cc.mov(gpVals.at(ins.id), gpVals.at(ins.args[0]));
                cc.neg(gpVals.at(ins.id));
                break;
            case IrOp::NotI32:
                cc.mov(gpVals.at(ins.id), gpVals.at(ins.args[0]));
                cc.not_(gpVals.at(ins.id));
                break;
            case IrOp::AddF32:
            case IrOp::SubF32:
            case IrOp::MulF32:
            case IrOp::DivF32: {
                const asmjit::x86::Vec& dst = xmmVals.at(ins.id);
                cc.movaps(dst, xmmVals.at(ins.args[0]));
                const asmjit::x86::Vec& rhs = xmmVals.at(ins.args[1]);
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
                asmjit::x86::Gp b = cc.new_gp32("ta_nf");
                cc.movd(b, xmmVals.at(ins.args[0]));
                cc.xor_(b, asmjit::imm(0x80000000u));
                cc.movd(xmmVals.at(ins.id), b);
                break;
            }
            case IrOp::Jump: {
                const BlockId tgt = blk.succs[0];
                emitPhiMoves(static_cast<BlockId>(bi), tgt);
                auto rit = reductionByPreheader.find(static_cast<BlockId>(bi));
                if (rit != reductionByPreheader.end() && rit->second->header == tgt) {
                    const SsaReductionLoop& rl = *rit->second;
                    const asmjit::x86::Gp& dataPtr = gpVals.at(rl.dataPtr);
                    const asmjit::x86::Gp& lenVal = gpVals.at(rl.lenVal);
                    const asmjit::x86::Gp& iv = gpVals.at(rl.ivPhi);
                    asmjit::Label skipVec = cc.new_label();
                    asmjit::x86::Gp idxZ = cc.new_gp_ptr("ta_vidx");
                    if (rl.reduceOp == IrOp::AddF32) {
                        asmjit::Label vecLoop8 = cc.new_label();
                        asmjit::Label tryVec4 = cc.new_label();
                        asmjit::Label vecLoop4 = cc.new_label();
                        asmjit::x86::Gp lenM = cc.new_gp32("ta_lmf");
                        const asmjit::x86::Vec& acc = xmmVals.at(rl.accPhi);
                        cc.cmp(lenVal, asmjit::imm(8));
                        cc.jb(tryVec4);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -8);
                        cc.cmp(iv, lenM);
                        cc.ja(tryVec4);
                        cc.bind(vecLoop8);
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        for (int off = 0; off < 32; off += 4) {
                            cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, off));
                        }
                        cc.add(iv, asmjit::imm(8));
                        cc.cmp(iv, lenM);
                        cc.jbe(vecLoop8);
                        cc.bind(tryVec4);
                        cc.cmp(lenVal, asmjit::imm(4));
                        cc.jb(skipVec);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -4);
                        cc.cmp(iv, lenM);
                        cc.ja(skipVec);
                        cc.bind(vecLoop4);
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        for (int off = 0; off < 16; off += 4) {
                            cc.addss(acc, asmjit::x86::dword_ptr(dataPtr, idxZ, 2u, off));
                        }
                        cc.add(iv, asmjit::imm(4));
                        cc.cmp(iv, lenM);
                        cc.jbe(vecLoop4);
                    } else if (caps.hasAvx2 && config.allowAvx2) {
                        ++optStats.avx2ReductionLoops;
                        ++optStats.reductionLoopsTotal;
                        const asmjit::x86::Gp& acc = gpVals.at(rl.accPhi);
                        asmjit::x86::Vec v0 = cc.new_ymm("ta_y0");
                        asmjit::x86::Vec v1 = cc.new_ymm("ta_y1");
                        asmjit::x86::Vec v2 = cc.new_ymm("ta_y2");
                        asmjit::x86::Vec v3 = cc.new_ymm("ta_y3");
                        asmjit::x86::Gp hsum = cc.new_gp32("ta_hs");
                        asmjit::x86::Gp lenM = cc.new_gp32("ta_lm");
                        asmjit::Label tryTail8 = cc.new_label();
                        asmjit::Label loop32 = cc.new_label();
                        asmjit::Label loop8 = cc.new_label();
                        asmjit::Label foldExit = cc.new_label();
                        auto resetYmm = [&](const asmjit::x86::Vec& v) {
                            if (rl.reduceOp == IrOp::AndI32) {
                                cc.vpcmpeqd(v, v, v);
                            } else {
                                cc.vpxor(v, v, v);
                            }
                        };
                        auto applyYmmMem = [&](const asmjit::x86::Vec& d, const asmjit::x86::Mem& m) {
                            if (rl.reduceOp == IrOp::AddI32) {
                                cc.vpaddd(d, d, m);
                            } else if (rl.reduceOp == IrOp::XorI32) {
                                cc.vpxor(d, d, m);
                            } else if (rl.reduceOp == IrOp::OrI32) {
                                cc.vpor(d, d, m);
                            } else {
                                cc.vpand(d, d, m);
                            }
                        };
                        auto applyYmm = [&](const asmjit::x86::Vec& d, const asmjit::x86::Vec& s) {
                            if (rl.reduceOp == IrOp::AddI32) {
                                cc.vpaddd(d, d, s);
                            } else if (rl.reduceOp == IrOp::XorI32) {
                                cc.vpxor(d, d, s);
                            } else if (rl.reduceOp == IrOp::OrI32) {
                                cc.vpor(d, d, s);
                            } else {
                                cc.vpand(d, d, s);
                            }
                        };
                        cc.cmp(lenVal, asmjit::imm(8));
                        cc.jb(skipVec);
                        resetYmm(v0);
                        resetYmm(v1);
                        resetYmm(v2);
                        resetYmm(v3);
                        cc.cmp(lenVal, asmjit::imm(32));
                        cc.jb(tryTail8);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -32);
                        cc.cmp(iv, lenM);
                        cc.ja(tryTail8);
                        cc.bind(loop32);
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        applyYmmMem(v0, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 0));
                        applyYmmMem(v1, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 32));
                        applyYmmMem(v2, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 64));
                        applyYmmMem(v3, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 96));
                        cc.add(iv, asmjit::imm(32));
                        cc.cmp(iv, lenM);
                        cc.jbe(loop32);
                        cc.bind(tryTail8);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -8);
                        cc.cmp(iv, lenM);
                        cc.ja(foldExit);
                        cc.bind(loop8);
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        applyYmmMem(v0, asmjit::x86::ymmword_ptr(dataPtr, idxZ, 2u, 0));
                        cc.add(iv, asmjit::imm(8));
                        cc.cmp(iv, lenM);
                        cc.jbe(loop8);
                        cc.bind(foldExit);
                        applyYmm(v0, v1);
                        applyYmm(v2, v3);
                        applyYmm(v0, v2);
                        asmjit::x86::Vec lo = v0.xmm();
                        asmjit::x86::Vec hi = cc.new_xmm("ta_hi");
                        asmjit::x86::Vec sh = cc.new_xmm("ta_sh");
                        cc.vextracti128(hi, v0, asmjit::imm(1));
                        applyYmm(lo, hi);
                        cc.vpshufd(sh, lo, asmjit::imm(0x4E));
                        applyYmm(lo, sh);
                        cc.vpshufd(sh, lo, asmjit::imm(0xB1));
                        applyYmm(lo, sh);
                        cc.vmovd(hsum, lo);
                        if (rl.reduceOp == IrOp::AddI32) {
                            cc.add(acc, hsum);
                        } else if (rl.reduceOp == IrOp::XorI32) {
                            cc.xor_(acc, hsum);
                        } else if (rl.reduceOp == IrOp::OrI32) {
                            cc.or_(acc, hsum);
                        } else {
                            cc.and_(acc, hsum);
                        }
                        cc.vzeroupper();
                    } else {
                        ++optStats.sse2ReductionLoops;
                        ++optStats.reductionLoopsTotal;
                        const asmjit::x86::Gp& acc = gpVals.at(rl.accPhi);
                        asmjit::x86::Vec v0 = cc.new_xmm("ta_x0");
                        asmjit::x86::Vec v1 = cc.new_xmm("ta_x1");
                        asmjit::x86::Vec v2 = cc.new_xmm("ta_x2");
                        asmjit::x86::Vec v3 = cc.new_xmm("ta_x3");
                        asmjit::x86::Vec vt0 = cc.new_xmm("ta_xt0");
                        asmjit::x86::Vec vt1 = cc.new_xmm("ta_xt1");
                        asmjit::x86::Gp hsum = cc.new_gp32("ta_hs");
                        asmjit::x86::Gp lenM = cc.new_gp32("ta_lm");
                        asmjit::Label tryTail4 = cc.new_label();
                        asmjit::Label loop16 = cc.new_label();
                        asmjit::Label loop4 = cc.new_label();
                        asmjit::Label foldExit = cc.new_label();
                        auto resetXmm = [&](const asmjit::x86::Vec& v) {
                            if (rl.reduceOp == IrOp::AndI32) {
                                cc.pcmpeqd(v, v);
                            } else {
                                cc.pxor(v, v);
                            }
                        };
                        auto applyXmm = [&](const asmjit::x86::Vec& d, const asmjit::x86::Vec& s) {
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
                        cc.cmp(lenVal, asmjit::imm(4));
                        cc.jb(skipVec);
                        resetXmm(v0);
                        resetXmm(v1);
                        resetXmm(v2);
                        resetXmm(v3);
                        cc.cmp(lenVal, asmjit::imm(16));
                        cc.jb(tryTail4);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -16);
                        cc.cmp(iv, lenM);
                        cc.ja(tryTail4);
                        cc.bind(loop16);
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        cc.movdqu(vt0, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 0));
                        applyXmm(v0, vt0);
                        cc.movdqu(vt1, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 16));
                        applyXmm(v1, vt1);
                        cc.movdqu(vt0, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 32));
                        applyXmm(v2, vt0);
                        cc.movdqu(vt1, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 48));
                        applyXmm(v3, vt1);
                        cc.add(iv, asmjit::imm(16));
                        cc.cmp(iv, lenM);
                        cc.jbe(loop16);
                        cc.bind(tryTail4);
                        ssa_lower_detail::EmitAddImmNoPrefix(cc, lenM, lenVal, -4);
                        cc.cmp(iv, lenM);
                        cc.ja(foldExit);
                        cc.bind(loop4);
                        if constexpr (kPtrBytes == 8) {
                            cc.mov(idxZ.r32(), iv);
                        } else {
                            cc.mov(idxZ, iv);
                        }
                        cc.movdqu(vt0, asmjit::x86::xmmword_ptr(dataPtr, idxZ, 2u, 0));
                        applyXmm(v0, vt0);
                        cc.add(iv, asmjit::imm(4));
                        cc.cmp(iv, lenM);
                        cc.jbe(loop4);
                        cc.bind(foldExit);
                        applyXmm(v0, v1);
                        applyXmm(v2, v3);
                        applyXmm(v0, v2);
                        cc.pshufd(vt0, v0, asmjit::imm(0x4E));
                        applyXmm(v0, vt0);
                        cc.pshufd(vt0, v0, asmjit::imm(0xB1));
                        applyXmm(v0, vt0);
                        cc.movd(hsum, v0);
                        if (rl.reduceOp == IrOp::AddI32) {
                            cc.add(acc, hsum);
                        } else if (rl.reduceOp == IrOp::XorI32) {
                            cc.xor_(acc, hsum);
                        } else if (rl.reduceOp == IrOp::OrI32) {
                            cc.or_(acc, hsum);
                        } else {
                            cc.and_(acc, hsum);
                        }
                    }
                    cc.bind(skipVec);
                }
                if (tgt != nextReachable[bi]) {
                    cc.jmp(blockLabels[tgt]);
                }
                break;
            }
            case IrOp::BranchCond: {
                const BlockId tBlk = blk.succs[0];
                const BlockId fBlk = blk.succs[1];
                const bool tMoves = hasPhiMoves(static_cast<BlockId>(bi), tBlk);
                const bool fMoves = hasPhiMoves(static_cast<BlockId>(bi), fBlk);
                const bool fFall = (!tMoves && !fMoves && fBlk == nextReachable[bi]);
                asmjit::Label tEdge = tMoves ? cc.new_label() : blockLabels[tBlk];
                asmjit::Label fEdge = fMoves ? cc.new_label() : blockLabels[fBlk];
                if (fusedCmps.count(ins.args[0]) != 0) {
                    const IrInst* cmp = defInsts.at(ins.args[0]);
                    if (valTypes.at(cmp->args[0]) == IrType::F32) {
                        cc.ucomiss(xmmVals.at(cmp->args[0]), xmmVals.at(cmp->args[1]));
                        if (cmp->pred == IrCmpPred::Fgt) {
                            cc.jp(tEdge);
                            cc.ja(tEdge);
                        } else if (cmp->pred == IrCmpPred::Fle) {
                            cc.jp(fEdge);
                            cc.jbe(tEdge);
                        } else if (cmp->pred == IrCmpPred::Flt) {
                            cc.jp(fEdge);
                            cc.jb(tEdge);
                        } else if (cmp->pred == IrCmpPred::Fge) {
                            cc.jp(tEdge);
                            cc.jae(tEdge);
                        } else if (cmp->pred == IrCmpPred::Feq) {
                            cc.jp(fEdge);
                            cc.je(tEdge);
                        } else {
                            cc.jp(tEdge);
                            cc.jne(tEdge);
                        }
                        if (!fFall) {
                            cc.jmp(fEdge);
                        }
                    } else if (immFolded.count(cmp->args[1]) != 0) {
                        cc.cmp(gpVals.at(cmp->args[0]),
                               asmjit::imm(static_cast<std::int32_t>(constInts.at(cmp->args[1]))));
                        emitCondJmp(cmp->pred, tEdge, fEdge, !fFall);
                    } else {
                        cc.cmp(gpVals.at(cmp->args[0]), gpVals.at(cmp->args[1]));
                        emitCondJmp(cmp->pred, tEdge, fEdge, !fFall);
                    }
                } else {
                    cc.test(gpVals.at(ins.args[0]), gpVals.at(ins.args[0]));
                    cc.jnz(tEdge);
                    if (!fFall) {
                        cc.jmp(fEdge);
                    }
                }
                if (tMoves) {
                    cc.bind(tEdge);
                    emitPhiMoves(static_cast<BlockId>(bi), tBlk);
                    cc.jmp(blockLabels[tBlk]);
                }
                if (fMoves) {
                    cc.bind(fEdge);
                    emitPhiMoves(static_cast<BlockId>(bi), fBlk);
                    if (fBlk != nextReachable[bi]) {
                        cc.jmp(blockLabels[fBlk]);
                    }
                }
                break;
            }
            case IrOp::Return: {
                const ValueId rv = ins.args[0];
                if (valTypes.at(rv) == IrType::F32) {
                    cc.movss(asmjit::x86::dword_ptr(outRet), xmmVals.at(rv));
                } else {
                    cc.mov(asmjit::x86::dword_ptr(outRet), gpVals.at(rv));
                }
                cc.xor_(retCode, retCode);
                cc.jmp(exitLabel);
                break;
            }
            default:
                return false;
            }
        }
    }

    cc.bind(bailLabel);
    cc.mov(retCode, asmjit::imm(1));
    cc.bind(exitLabel);
    cc.ret(retCode);
    cc.end_func();
    return true;
}

} // namespace hl::scripting::jit::ir
