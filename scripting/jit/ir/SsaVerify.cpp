#include "scripting/jit/ir/SsaIr.h"

#include <algorithm>
#include <unordered_map>

namespace hl::scripting::jit::ir {

namespace ssa_verify_detail {

void ComputeRpo(const IrFunction& fn, std::vector<BlockId>& outRpo, std::vector<int>& outRpoPos) {
    const std::size_t n = fn.blocks.size();
    outRpo.clear();
    outRpoPos.assign(n, -1);
    if (n == 0) {
        return;
    }
    std::vector<bool> visited(n, false);
    std::vector<std::pair<BlockId, std::size_t>> stack;
    visited[0] = true;
    stack.push_back({0, 0});
    while (!stack.empty()) {
        auto& top = stack.back();
        const IrBlock& blk = fn.blocks[top.first];
        if (top.second < blk.succs.size()) {
            const BlockId s = blk.succs[top.second++];
            if (s < n && !visited[s]) {
                visited[s] = true;
                stack.push_back({s, 0});
            }
        } else {
            outRpo.push_back(top.first);
            stack.pop_back();
        }
    }
    std::reverse(outRpo.begin(), outRpo.end());
    for (std::size_t i = 0; i < outRpo.size(); ++i) {
        outRpoPos[outRpo[i]] = static_cast<int>(i);
    }
}

BlockId Intersect(const std::vector<BlockId>& idom, const std::vector<int>& rpoPos, BlockId b1, BlockId b2) {
    BlockId f1 = b1;
    BlockId f2 = b2;
    while (f1 != f2) {
        while (rpoPos[f1] > rpoPos[f2]) {
            f1 = idom[f1];
            if (f1 == kInvalidBlock) {
                return kInvalidBlock;
            }
        }
        while (rpoPos[f2] > rpoPos[f1]) {
            f2 = idom[f2];
            if (f2 == kInvalidBlock) {
                return kInvalidBlock;
            }
        }
    }
    return f1;
}

bool IsTypeValidForArg(IrOp op, std::size_t argIdx, IrType actual) noexcept {
    switch (op) {
    case IrOp::AddI32:
    case IrOp::SubI32:
    case IrOp::MulI32:
    case IrOp::DivI32:
    case IrOp::ModI32:
    case IrOp::DivU32:
    case IrOp::ModU32:
    case IrOp::AndI32:
    case IrOp::OrI32:
    case IrOp::XorI32:
    case IrOp::ShlI32:
    case IrOp::ShrI32:
    case IrOp::SarI32:
    case IrOp::NegI32:
    case IrOp::NotI32:
    case IrOp::I32ToF32:
    case IrOp::U32ToF32:
    case IrOp::BitcastI32ToF32:
    case IrOp::Sext8:
    case IrOp::Sext16:
    case IrOp::Zext8:
    case IrOp::Zext16:
    case IrOp::Cmp3WayI32:
    case IrOp::Cmp3WayU32:
    case IrOp::BranchCond:
        return actual == IrType::I32;
    case IrOp::AddF32:
    case IrOp::SubF32:
    case IrOp::MulF32:
    case IrOp::DivF32:
    case IrOp::NegF32:
    case IrOp::F32ToI32:
    case IrOp::F32ToU32:
    case IrOp::BitcastF32ToI32:
    case IrOp::Cmp3WayF32:
    case IrOp::VecMake:
        return actual == IrType::F32;
    case IrOp::Cmp:
        return actual == IrType::I32 || actual == IrType::F32 || actual == IrType::Ptr;
    case IrOp::NullCheck:
    case IrOp::FreeSlot:
    case IrOp::ArrayDataLoad:
    case IrOp::ArrayLenLoad:
    case IrOp::LoadField32:
        return actual == IrType::Ptr;
    case IrOp::StoreField32:
        return argIdx == 0 ? actual == IrType::Ptr : (actual == IrType::I32 || actual == IrType::F32);
    case IrOp::BoundsCheck:
        return actual == IrType::I32;
    case IrOp::LoadElem32:
        return argIdx == 0 ? actual == IrType::Ptr : actual == IrType::I32;
    case IrOp::StoreElem32:
        if (argIdx == 0) {
            return actual == IrType::Ptr;
        }
        if (argIdx == 1) {
            return actual == IrType::I32;
        }
        return actual == IrType::I32 || actual == IrType::F32;
    case IrOp::StoreSlot32:
        return actual == IrType::I32 || actual == IrType::F32;
    case IrOp::StoreSlotPtr:
        return actual == IrType::Ptr;
    case IrOp::VecLane:
    case IrOp::VecAdd:
    case IrOp::VecSub:
    case IrOp::VecDot:
        return actual == IrType::Vec3;
    case IrOp::VecMulScalar:
        return argIdx == 0 ? actual == IrType::Vec3 : actual == IrType::F32;
    case IrOp::Return:
        return actual != IrType::Void;
    default:
        return true;
    }
}

} // namespace ssa_verify_detail

void ComputeDominators(IrFunction& fn) {
    const std::size_t n = fn.blocks.size();
    fn.idom.assign(n, kInvalidBlock);
    if (n == 0) {
        return;
    }
    std::vector<BlockId> rpo;
    std::vector<int> rpoPos;
    ssa_verify_detail::ComputeRpo(fn, rpo, rpoPos);
    if (rpo.empty()) {
        return;
    }
    fn.idom[0] = 0;
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t ri = 1; ri < rpo.size(); ++ri) {
            const BlockId b = rpo[ri];
            const IrBlock& blk = fn.blocks[b];
            BlockId newIdom = kInvalidBlock;
            for (BlockId p : blk.preds) {
                if (p >= n || rpoPos[p] < 0 || fn.idom[p] == kInvalidBlock) {
                    continue;
                }
                if (newIdom == kInvalidBlock) {
                    newIdom = p;
                } else {
                    newIdom = ssa_verify_detail::Intersect(fn.idom, rpoPos, p, newIdom);
                }
            }
            if (newIdom != kInvalidBlock && fn.idom[b] != newIdom) {
                fn.idom[b] = newIdom;
                changed = true;
            }
        }
    }
}

bool Dominates(const IrFunction& fn, BlockId a, BlockId b) noexcept {
    if (a == kInvalidBlock || b == kInvalidBlock || a >= fn.blocks.size() || b >= fn.blocks.size() ||
        fn.idom.size() != fn.blocks.size()) {
        return false;
    }
    if (fn.idom[a] == kInvalidBlock || fn.idom[b] == kInvalidBlock) {
        return false;
    }
    BlockId cur = b;
    for (std::size_t steps = 0; steps <= fn.blocks.size(); ++steps) {
        if (cur == a) {
            return true;
        }
        const BlockId next = fn.idom[cur];
        if (next == cur || next == kInvalidBlock) {
            return false;
        }
        cur = next;
    }
    return false;
}

bool VerifySsaFunction(IrFunction& fn, std::string& outError) {
    outError.clear();
    if (fn.blocks.empty()) {
        outError = "empty function";
        return false;
    }
    const std::size_t n = fn.blocks.size();
    ComputeDominators(fn);

    std::vector<std::pair<BlockId, BlockId>> succEdges;
    std::vector<std::pair<BlockId, BlockId>> predEdges;
    for (std::size_t bi = 0; bi < n; ++bi) {
        const IrBlock& blk = fn.blocks[bi];
        if (blk.id != static_cast<BlockId>(bi)) {
            outError = "block id mismatch at index " + std::to_string(bi);
            return false;
        }
        for (BlockId s : blk.succs) {
            if (s >= n) {
                outError = "out-of-range successor in block " + std::to_string(bi);
                return false;
            }
            succEdges.push_back({static_cast<BlockId>(bi), s});
        }
        for (BlockId p : blk.preds) {
            if (p >= n) {
                outError = "out-of-range predecessor in block " + std::to_string(bi);
                return false;
            }
            predEdges.push_back({p, static_cast<BlockId>(bi)});
        }
    }
    std::sort(succEdges.begin(), succEdges.end());
    std::sort(predEdges.begin(), predEdges.end());
    if (succEdges != predEdges) {
        outError = "asymmetric CFG preds/succs edges";
        return false;
    }

    struct DefInfo {
        BlockId block = kInvalidBlock;
        std::size_t instIndex = 0;
        IrType type = IrType::Void;
    };
    std::unordered_map<ValueId, DefInfo> defs;

    for (std::size_t bi = 0; bi < n; ++bi) {
        const IrBlock& blk = fn.blocks[bi];
        const bool reachable = (fn.idom[bi] != kInvalidBlock);
        if (reachable && blk.insts.empty()) {
            outError = "empty reachable block " + std::to_string(bi);
            return false;
        }
        bool seenNonPhi = false;
        bool seenTerminator = false;
        for (std::size_t ii = 0; ii < blk.insts.size(); ++ii) {
            const IrInst& inst = blk.insts[ii];
            if (inst.isDead) {
                continue;
            }
            if (seenTerminator) {
                outError = "instruction after terminator in block " + std::to_string(bi);
                return false;
            }
            if (inst.op == IrOp::Phi) {
                if (seenNonPhi) {
                    outError = "phi after non-phi in block " + std::to_string(bi);
                    return false;
                }
            } else {
                seenNonPhi = true;
            }
            if (IsTerminator(inst.op)) {
                seenTerminator = true;
            }
            if (inst.id != kInvalidValue) {
                if (defs.count(inst.id) != 0) {
                    outError = "duplicate value id " + std::to_string(inst.id);
                    return false;
                }
                defs[inst.id] = DefInfo{static_cast<BlockId>(bi), ii, inst.type};
            }
            if (reachable && IsTrappingOp(inst.op) && (!inst.hasFrameState || inst.frameState.bcIp == nullptr)) {
                outError = "trapping op missing frame state bcIp in block " + std::to_string(bi);
                return false;
            }
        }
        if (reachable && !seenTerminator) {
            outError = "reachable block " + std::to_string(bi) + " missing terminator";
            return false;
        }
    }

    for (std::size_t bi = 0; bi < n; ++bi) {
        if (fn.idom[bi] == kInvalidBlock) {
            continue;
        }
        const IrBlock& blk = fn.blocks[bi];
        for (std::size_t ii = 0; ii < blk.insts.size(); ++ii) {
            const IrInst& inst = blk.insts[ii];
            if (inst.isDead) {
                continue;
            }
            if (inst.op == IrOp::Phi) {
                if (inst.type == IrType::Void) {
                    outError = "void phi in block " + std::to_string(bi);
                    return false;
                }
                for (BlockId p : blk.preds) {
                    if (fn.idom[p] == kInvalidBlock) {
                        continue;
                    }
                    bool found = false;
                    for (const auto& [inBlk, inVal] : inst.phiIn) {
                        if (inBlk == p) {
                            found = true;
                            auto dit = defs.find(inVal);
                            if (dit == defs.end()) {
                                outError = "phi references undefined value " + std::to_string(inVal);
                                return false;
                            }
                            if (dit->second.type != inst.type) {
                                outError = "phi type mismatch in block " + std::to_string(bi);
                                return false;
                            }
                            if (!Dominates(fn, dit->second.block, p)) {
                                outError = "phi incoming value does not dominate pred " + std::to_string(p);
                                return false;
                            }
                            break;
                        }
                    }
                    if (!found) {
                        outError =
                            "phi missing reachable pred " + std::to_string(p) + " in block " + std::to_string(bi);
                        return false;
                    }
                }
                continue;
            }

            for (std::size_t ai = 0; ai < inst.args.size(); ++ai) {
                const ValueId arg = inst.args[ai];
                auto dit = defs.find(arg);
                if (dit == defs.end()) {
                    outError =
                        "operand references undefined value " + std::to_string(arg) + " in block " + std::to_string(bi);
                    return false;
                }
                if (dit->second.block == static_cast<BlockId>(bi)) {
                    if (dit->second.instIndex >= ii) {
                        outError = "operand used before definition in block " + std::to_string(bi);
                        return false;
                    }
                } else if (!Dominates(fn, dit->second.block, static_cast<BlockId>(bi))) {
                    outError = "operand does not dominate use in block " + std::to_string(bi);
                    return false;
                }
                if (!ssa_verify_detail::IsTypeValidForArg(inst.op, ai, dit->second.type)) {
                    outError = "operand type mismatch in block " + std::to_string(bi);
                    return false;
                }
            }
            if (inst.op == IrOp::Cmp && inst.args.size() == 2) {
                const IrType t0 = defs[inst.args[0]].type;
                const IrType t1 = defs[inst.args[1]].type;
                if (t0 != t1) {
                    outError = "cmp operand types differ in block " + std::to_string(bi);
                    return false;
                }
            }
        }
    }

    return true;
}

} // namespace hl::scripting::jit::ir
