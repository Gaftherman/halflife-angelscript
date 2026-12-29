#include "scripting/jit/ir/SsaIr.h"

#include <algorithm>
#include <climits>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace hl::scripting::jit::ir {

namespace ssa_opt_detail {

struct ConstVal {
    bool isConst = false;
    IrType type = IrType::Void;
    std::int64_t imm = 0;
};

bool IsPureForGvn(IrOp op) noexcept {
    switch (op) {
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
    case IrOp::I32ToF32:
    case IrOp::U32ToF32:
    case IrOp::BitcastI32ToF32:
    case IrOp::BitcastF32ToI32:
    case IrOp::Sext8:
    case IrOp::Sext16:
    case IrOp::Zext8:
    case IrOp::Zext16:
    case IrOp::Cmp:
    case IrOp::Cmp3WayI32:
    case IrOp::Cmp3WayU32:
    case IrOp::ArrayDataLoad:
    case IrOp::ArrayLenLoad:
    case IrOp::NullCheck:
        return true;
    default:
        return false;
    }
}

void RewriteAllUses(IrFunction& fn, ValueId oldVal, ValueId newVal) {
    if (oldVal == newVal || oldVal == kInvalidValue || newVal == kInvalidValue) {
        return;
    }
    for (auto& blk : fn.blocks) {
        for (auto& ins : blk.insts) {
            if (ins.isDead) {
                continue;
            }
            for (ValueId& a : ins.args) {
                if (a == oldVal) {
                    a = newVal;
                }
            }
            for (auto& [pb, pv] : ins.phiIn) {
                (void)pb;
                if (pv == oldVal) {
                    pv = newVal;
                }
            }
            if (ins.hasFrameState) {
                for (auto& [slot, lv] : ins.frameState.liveSlots) {
                    (void)slot;
                    if (lv == oldVal) {
                        lv = newVal;
                    }
                }
            }
        }
    }
}

bool IsPowerOfTwoU32(std::uint32_t v, int& outShift) noexcept {
    if (v == 0u || (v & (v - 1u)) != 0u) {
        return false;
    }
    int sh = 0;
    while (v > 1u) {
        v >>= 1u;
        ++sh;
    }
    outShift = sh;
    return true;
}

void RunSimplifyTrivialPhis(IrFunction& fn) {
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto& blk : fn.blocks) {
            for (auto& ins : blk.insts) {
                if (ins.isDead || ins.op != IrOp::Phi) {
                    continue;
                }
                ValueId same = kInvalidValue;
                bool trivial = true;
                for (const auto& [pb, pv] : ins.phiIn) {
                    (void)pb;
                    if (pv == ins.id || pv == same) {
                        continue;
                    }
                    if (same != kInvalidValue) {
                        trivial = false;
                        break;
                    }
                    same = pv;
                }
                if (trivial && same != kInvalidValue && same != ins.id) {
                    RewriteAllUses(fn, ins.id, same);
                    ins.isDead = true;
                    changed = true;
                }
            }
        }
    }
}

void RunConstFoldAndAlgebraic(IrFunction& fn, SsaOptStats& stats) {
    std::unordered_map<ValueId, ConstVal> consts;
    std::unordered_map<ValueId, const IrInst*> defInst;
    for (auto& blk : fn.blocks) {
        for (auto& ins : blk.insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.id != kInvalidValue) {
                defInst[ins.id] = &ins;
            }
            if (ins.op == IrOp::ConstI32) {
                consts[ins.id] = {true, IrType::I32, ins.imm};
                continue;
            }
            if (ins.op == IrOp::ConstF32) {
                consts[ins.id] = {true, IrType::F32, ins.imm};
                continue;
            }
            if (ins.op == IrOp::ConstPtr) {
                consts[ins.id] = {true, IrType::Ptr, ins.imm};
                continue;
            }
            if ((ins.op == IrOp::BitcastI32ToF32 || ins.op == IrOp::BitcastF32ToI32) && ins.args.size() == 1) {
                auto cit = consts.find(ins.args[0]);
                if (cit != consts.end()) {
                    const IrType tgtType = (ins.op == IrOp::BitcastI32ToF32) ? IrType::F32 : IrType::I32;
                    ins.op = (tgtType == IrType::F32) ? IrOp::ConstF32 : IrOp::ConstI32;
                    ins.type = tgtType;
                    ins.imm = cit->second.imm;
                    ins.args.clear();
                    consts[ins.id] = {true, tgtType, ins.imm};
                    ++stats.constantsFolded;
                    continue;
                }
                auto dit = defInst.find(ins.args[0]);
                if (dit != defInst.end()) {
                    const IrOp invOp =
                        (ins.op == IrOp::BitcastI32ToF32) ? IrOp::BitcastF32ToI32 : IrOp::BitcastI32ToF32;
                    if (dit->second->op == invOp && dit->second->args.size() == 1) {
                        RewriteAllUses(fn, ins.id, dit->second->args[0]);
                        ins.isDead = true;
                        ++stats.algebraicSimplifications;
                        continue;
                    }
                }
            }
            if (ins.args.size() == 2) {
                auto c0 = consts.find(ins.args[0]);
                auto c1 = consts.find(ins.args[1]);
                if (c0 != consts.end() && c1 != consts.end() && c0->second.type == IrType::I32 &&
                    c1->second.type == IrType::I32) {
                    const std::int32_t a = static_cast<std::int32_t>(c0->second.imm);
                    const std::int32_t b = static_cast<std::int32_t>(c1->second.imm);
                    const std::uint32_t ua = static_cast<std::uint32_t>(a);
                    const std::uint32_t ub = static_cast<std::uint32_t>(b);
                    bool folded = true;
                    std::int32_t res = 0;
                    switch (ins.op) {
                    case IrOp::AddI32:
                        res = static_cast<std::int32_t>(ua + ub);
                        break;
                    case IrOp::SubI32:
                        res = static_cast<std::int32_t>(ua - ub);
                        break;
                    case IrOp::MulI32:
                        res = static_cast<std::int32_t>(ua * ub);
                        break;
                    case IrOp::AndI32:
                        res = static_cast<std::int32_t>(ua & ub);
                        break;
                    case IrOp::OrI32:
                        res = static_cast<std::int32_t>(ua | ub);
                        break;
                    case IrOp::XorI32:
                        res = static_cast<std::int32_t>(ua ^ ub);
                        break;
                    case IrOp::ShlI32:
                        res = static_cast<std::int32_t>(ua << (ub & 31u));
                        break;
                    case IrOp::ShrI32:
                        res = static_cast<std::int32_t>(ua >> (ub & 31u));
                        break;
                    case IrOp::SarI32:
                        res = a >> (ub & 31u);
                        break;
                    case IrOp::Cmp:
                        switch (ins.pred) {
                        case IrCmpPred::Eq:
                            res = (a == b) ? 1 : 0;
                            break;
                        case IrCmpPred::Ne:
                            res = (a != b) ? 1 : 0;
                            break;
                        case IrCmpPred::Slt:
                            res = (a < b) ? 1 : 0;
                            break;
                        case IrCmpPred::Sle:
                            res = (a <= b) ? 1 : 0;
                            break;
                        case IrCmpPred::Sgt:
                            res = (a > b) ? 1 : 0;
                            break;
                        case IrCmpPred::Sge:
                            res = (a >= b) ? 1 : 0;
                            break;
                        case IrCmpPred::Ult:
                            res = (ua < ub) ? 1 : 0;
                            break;
                        case IrCmpPred::Ule:
                            res = (ua <= ub) ? 1 : 0;
                            break;
                        case IrCmpPred::Ugt:
                            res = (ua > ub) ? 1 : 0;
                            break;
                        case IrCmpPred::Uge:
                            res = (ua >= ub) ? 1 : 0;
                            break;
                        default:
                            folded = false;
                            break;
                        }
                        break;
                    default:
                        folded = false;
                        break;
                    }
                    if (folded) {
                        ins.op = IrOp::ConstI32;
                        ins.args.clear();
                        ins.imm = res;
                        consts[ins.id] = {true, IrType::I32, res};
                        ++stats.constantsFolded;
                        continue;
                    }
                }
                if (c1 != consts.end() && c1->second.type == IrType::I32) {
                    const std::uint32_t ub = static_cast<std::uint32_t>(c1->second.imm);
                    if ((ins.op == IrOp::AddI32 || ins.op == IrOp::SubI32 || ins.op == IrOp::OrI32 ||
                         ins.op == IrOp::XorI32) &&
                        ub == 0u) {
                        RewriteAllUses(fn, ins.id, ins.args[0]);
                        ins.isDead = true;
                        ++stats.algebraicSimplifications;
                    } else if (ins.op == IrOp::MulI32 && ub == 1u) {
                        RewriteAllUses(fn, ins.id, ins.args[0]);
                        ins.isDead = true;
                        ++stats.algebraicSimplifications;
                    } else if ((ins.op == IrOp::MulI32 || ins.op == IrOp::AndI32) && ub == 0u) {
                        ins.op = IrOp::ConstI32;
                        ins.args.clear();
                        ins.imm = 0;
                        consts[ins.id] = {true, IrType::I32, 0};
                        ++stats.algebraicSimplifications;
                    } else if (ins.op == IrOp::AndI32 && ub == 0xFFFFFFFFu) {
                        RewriteAllUses(fn, ins.id, ins.args[0]);
                        ins.isDead = true;
                        ++stats.algebraicSimplifications;
                    } else if (ins.op == IrOp::XorI32 && ins.args[0] == ins.args[1]) {
                        ins.op = IrOp::ConstI32;
                        ins.args.clear();
                        ins.imm = 0;
                        consts[ins.id] = {true, IrType::I32, 0};
                        ++stats.algebraicSimplifications;
                    } else if (ins.op == IrOp::SubI32 && ins.args[0] == ins.args[1]) {
                        ins.op = IrOp::ConstI32;
                        ins.args.clear();
                        ins.imm = 0;
                        consts[ins.id] = {true, IrType::I32, 0};
                        ++stats.algebraicSimplifications;
                    }
                }
            }
        }
    }
}

struct GvnKey {
    IrOp op = IrOp::ConstI32;
    IrType type = IrType::Void;
    IrCmpPred pred = IrCmpPred::Eq;
    std::int64_t imm = 0;
    std::uint32_t aux = 0;
    std::vector<ValueId> args;

    bool operator==(const GvnKey& o) const noexcept {
        return op == o.op && type == o.type && pred == o.pred && imm == o.imm && aux == o.aux && args == o.args;
    }
};

struct GvnKeyHash {
    std::size_t operator()(const GvnKey& k) const noexcept {
        std::size_t h = static_cast<std::size_t>(k.op) * 1315423911u;
        h ^= static_cast<std::size_t>(k.type) * 2654435761u;
        h ^= static_cast<std::size_t>(k.pred) << 7;
        h ^= static_cast<std::size_t>(k.imm) + 0x9e3779b9u + (h << 6) + (h >> 2);
        h ^= static_cast<std::size_t>(k.aux) + 0x9e3779b9u + (h << 6) + (h >> 2);
        for (ValueId a : k.args) {
            h ^= static_cast<std::size_t>(a) + 0x9e3779b9u + (h << 6) + (h >> 2);
        }
        return h;
    }
};

void RunGvn(IrFunction& fn, SsaOptStats& stats) {
    ComputeDominators(fn);
    const std::size_t n = fn.blocks.size();
    std::vector<std::vector<BlockId>> domChildren(n);
    for (std::size_t b = 1; b < n; ++b) {
        if (fn.idom[b] != kInvalidBlock && fn.idom[b] < n) {
            domChildren[fn.idom[b]].push_back(static_cast<BlockId>(b));
        }
    }
    std::unordered_map<GvnKey, ValueId, GvnKeyHash> table;
    auto dfs = [&](auto&& self, BlockId b) -> void {
        std::vector<GvnKey> pushed;
        std::vector<std::pair<GvnKey, ValueId>> savedErased;
        for (auto& ins : fn.blocks[b].insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.op == IrOp::FreeSlot) {
                for (auto it = table.begin(); it != table.end();) {
                    if (it->first.op == IrOp::ArrayDataLoad || it->first.op == IrOp::ArrayLenLoad) {
                        savedErased.push_back(*it);
                        it = table.erase(it);
                    } else {
                        ++it;
                    }
                }
                continue;
            }
            if (!IsPureForGvn(ins.op)) {
                continue;
            }
            if (ins.op == IrOp::NullCheck && fn.hasCalls) {
                continue;
            }
            if ((ins.op == IrOp::ArrayDataLoad || ins.op == IrOp::ArrayLenLoad) && fn.hasCalls) {
                continue;
            }
            GvnKey key;
            key.op = ins.op;
            key.type = ins.type;
            key.pred = ins.pred;
            key.imm = ins.imm;
            key.aux = ins.aux;
            key.args = ins.args;
            if ((ins.op == IrOp::AddI32 || ins.op == IrOp::MulI32 || ins.op == IrOp::AndI32 || ins.op == IrOp::OrI32 ||
                 ins.op == IrOp::XorI32) &&
                key.args.size() == 2 && key.args[0] > key.args[1]) {
                std::swap(key.args[0], key.args[1]);
            }
            auto it = table.find(key);
            if (it != table.end()) {
                if (ins.id != kInvalidValue) {
                    RewriteAllUses(fn, ins.id, it->second);
                    ins.isDead = true;
                    ++stats.gvnReplacements;
                }
            } else if (ins.id != kInvalidValue) {
                table.emplace(key, ins.id);
                pushed.push_back(std::move(key));
            }
        }
        for (BlockId c : domChildren[b]) {
            self(self, c);
        }
        for (const auto& k : pushed) {
            table.erase(k);
        }
        for (auto it = savedErased.rbegin(); it != savedErased.rend(); ++it) {
            table[it->first] = it->second;
        }
    };
    if (n > 0 && fn.idom[0] != kInvalidBlock) {
        dfs(dfs, 0);
    }
}

struct NaturalLoop {
    BlockId header = kInvalidBlock;
    BlockId preheader = kInvalidBlock;
    BlockId latch = kInvalidBlock;
    std::unordered_set<BlockId> body;
};

std::vector<NaturalLoop> FindNaturalLoops(IrFunction& fn) {
    ComputeDominators(fn);
    std::vector<NaturalLoop> loops;
    const std::size_t n = fn.blocks.size();
    for (std::size_t b = 0; b < n; ++b) {
        if (fn.idom[b] == kInvalidBlock) {
            continue;
        }
        for (BlockId s : fn.blocks[b].succs) {
            if (Dominates(fn, s, static_cast<BlockId>(b))) {
                NaturalLoop lp;
                lp.header = s;
                lp.latch = static_cast<BlockId>(b);
                lp.body.insert(s);
                std::vector<BlockId> work;
                if (lp.body.insert(lp.latch).second) {
                    work.push_back(lp.latch);
                }
                while (!work.empty()) {
                    const BlockId cur = work.back();
                    work.pop_back();
                    for (BlockId p : fn.blocks[cur].preds) {
                        if (lp.body.insert(p).second) {
                            work.push_back(p);
                        }
                    }
                }
                // Identify unique outside predecessor as preheader if present.
                BlockId outsidePred = kInvalidBlock;
                int outsideCount = 0;
                for (BlockId p : fn.blocks[s].preds) {
                    if (lp.body.count(p) == 0) {
                        outsidePred = p;
                        ++outsideCount;
                    }
                }
                if (outsideCount == 1) {
                    lp.preheader = outsidePred;
                }
                loops.push_back(std::move(lp));
            }
        }
    }
    return loops;
}

void EnsureLoopPreheaders(IrFunction& fn) {
    for (int iter = 0; iter < 8; ++iter) {
        auto loops = FindNaturalLoops(fn);
        bool inserted = false;
        std::unordered_set<BlockId> handledHeaders;
        for (const auto& lp : loops) {
            if (lp.header == 0 || handledHeaders.count(lp.header) != 0) {
                continue;
            }
            std::unordered_set<BlockId> loopBody;
            for (const auto& other : loops) {
                if (other.header == lp.header) {
                    loopBody.insert(other.body.begin(), other.body.end());
                }
            }
            std::vector<BlockId> outsidePreds;
            std::vector<BlockId> insidePreds;
            for (BlockId p : fn.blocks[lp.header].preds) {
                if (loopBody.count(p) != 0) {
                    insidePreds.push_back(p);
                } else {
                    outsidePreds.push_back(p);
                }
            }
            if (outsidePreds.size() <= 1) {
                continue;
            }
            handledHeaders.insert(lp.header);
            const BlockId preId = static_cast<BlockId>(fn.blocks.size());
            IrBlock pre;
            pre.id = preId;
            pre.preds = outsidePreds;
            pre.succs = {lp.header};
            pre.bcStartIdx = fn.blocks[lp.header].bcStartIdx;
            for (BlockId p : outsidePreds) {
                for (BlockId& s : fn.blocks[p].succs) {
                    if (s == lp.header) {
                        s = preId;
                    }
                }
            }
            std::unordered_set<BlockId> outsideSet(outsidePreds.begin(), outsidePreds.end());
            IrBlock& hdr = fn.blocks[lp.header];
            for (auto& ins : hdr.insts) {
                if (ins.isDead) {
                    continue;
                }
                if (ins.op != IrOp::Phi) {
                    break;
                }
                std::vector<std::pair<BlockId, ValueId>> inLoop;
                std::vector<std::pair<BlockId, ValueId>> outLoop;
                for (const auto& pv : ins.phiIn) {
                    if (outsideSet.count(pv.first) != 0) {
                        outLoop.push_back(pv);
                    } else {
                        inLoop.push_back(pv);
                    }
                }
                if (outLoop.empty()) {
                    continue;
                }
                bool allSame = true;
                const ValueId firstVal = outLoop[0].second;
                for (std::size_t k = 1; k < outLoop.size(); ++k) {
                    if (outLoop[k].second != firstVal) {
                        allSame = false;
                        break;
                    }
                }
                ValueId preVal = firstVal;
                if (!allSame) {
                    IrInst prePhi;
                    prePhi.id = fn.AllocValue();
                    prePhi.op = IrOp::Phi;
                    prePhi.type = ins.type;
                    prePhi.imm = ins.imm;
                    prePhi.phiIn = std::move(outLoop);
                    preVal = prePhi.id;
                    pre.insts.push_back(std::move(prePhi));
                }
                inLoop.push_back({preId, preVal});
                ins.phiIn = std::move(inLoop);
            }
            IrInst jmp;
            jmp.op = IrOp::Jump;
            jmp.type = IrType::Void;
            pre.insts.push_back(std::move(jmp));
            hdr.preds = std::move(insidePreds);
            hdr.preds.push_back(preId);
            fn.blocks.push_back(std::move(pre));
            inserted = true;
        }
        if (!inserted) {
            break;
        }
    }
    ComputeDominators(fn);
}

void RunLicm(IrFunction& fn, SsaOptStats& stats) {
    if (fn.hasCalls) {
        return;
    }
    auto loops = FindNaturalLoops(fn);
    std::unordered_map<ValueId, BlockId> defBlock;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (!ins.isDead && ins.id != kInvalidValue) {
                defBlock[ins.id] = blk.id;
            }
        }
    }
    for (const auto& lp : loops) {
        if (lp.preheader == kInvalidBlock) {
            continue;
        }
        // Only hoist into a preheader whose sole successor is the loop header.
        if (fn.blocks[lp.preheader].succs.size() != 1 || fn.blocks[lp.preheader].succs[0] != lp.header) {
            continue;
        }
        bool hasFreeInLoop = false;
        for (BlockId b : lp.body) {
            for (const auto& ins : fn.blocks[b].insts) {
                if (!ins.isDead && ins.op == IrOp::FreeSlot) {
                    hasFreeInLoop = true;
                    break;
                }
            }
            if (hasFreeInLoop) {
                break;
            }
        }
        if (hasFreeInLoop) {
            continue;
        }
        std::unordered_map<ValueId, ValueId> headerPhiToPreVal;
        for (const auto& ins : fn.blocks[lp.header].insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.op != IrOp::Phi) {
                break;
            }
            for (const auto& [pb, pv] : ins.phiIn) {
                if (pb == lp.preheader) {
                    headerPhiToPreVal[ins.id] = pv;
                    break;
                }
            }
        }
        bool changed = true;
        while (changed) {
            changed = false;
            for (BlockId b : lp.body) {
                auto& insts = fn.blocks[b].insts;
                for (auto& ins : insts) {
                    if (ins.isDead || !IsPureForGvn(ins.op)) {
                        continue;
                    }
                    bool invariant = true;
                    for (ValueId a : ins.args) {
                        auto it = defBlock.find(a);
                        if (it == defBlock.end() || lp.body.count(it->second) != 0) {
                            invariant = false;
                            break;
                        }
                    }
                    if (!invariant) {
                        continue;
                    }
                    if (ins.op == IrOp::NullCheck) {
                        if (b != lp.header) {
                            continue;
                        }
                        if (ins.hasFrameState) {
                            bool fsOk = true;
                            FrameState rewFs;
                            rewFs.bcIp = ins.frameState.bcIp;
                            for (const auto& [slot, lv] : ins.frameState.liveSlots) {
                                auto hit = headerPhiToPreVal.find(lv);
                                if (hit != headerPhiToPreVal.end()) {
                                    rewFs.liveSlots.push_back({slot, hit->second});
                                    continue;
                                }
                                auto dit = defBlock.find(lv);
                                if (dit != defBlock.end() && lp.body.count(dit->second) == 0) {
                                    rewFs.liveSlots.push_back({slot, lv});
                                    continue;
                                }
                                fsOk = false;
                                break;
                            }
                            if (!fsOk) {
                                continue;
                            }
                            ins.frameState = std::move(rewFs);
                        }
                    }
                    auto& preInsts = fn.blocks[lp.preheader].insts;
                    const std::size_t insertPos = preInsts.empty() ? 0 : (preInsts.size() - 1);
                    IrInst moved = std::move(ins);
                    ins.isDead = true;
                    if (moved.id != kInvalidValue) {
                        defBlock[moved.id] = lp.preheader;
                    }
                    preInsts.insert(preInsts.begin() + static_cast<std::ptrdiff_t>(insertPos), std::move(moved));
                    ++stats.licmHoisted;
                    changed = true;
                }
            }
        }
    }
}

void RunIvBoundsCheckElim(IrFunction& fn, SsaOptStats& stats) {
    auto loops = FindNaturalLoops(fn);
    std::unordered_map<ValueId, const IrInst*> defInst;
    auto rebuildDefs = [&]() {
        defInst.clear();
        for (const auto& blk : fn.blocks) {
            for (const auto& ins : blk.insts) {
                if (!ins.isDead && ins.id != kInvalidValue) {
                    defInst[ins.id] = &ins;
                }
            }
        }
    };
    rebuildDefs();

    for (const auto& lp : loops) {
        if (lp.preheader == kInvalidBlock) {
            continue;
        }
        const IrBlock& hdr = fn.blocks[lp.header];
        // Require header to end with BranchCond(Cmp(Slt|Ult, iv, limit)).
        const IrInst* term = nullptr;
        for (auto it = hdr.insts.rbegin(); it != hdr.insts.rend(); ++it) {
            if (!it->isDead) {
                term = &(*it);
                break;
            }
        }
        if (term == nullptr || term->op != IrOp::BranchCond || term->args.size() != 1 || hdr.succs.size() != 2) {
            continue;
        }
        auto cmpIt = defInst.find(term->args[0]);
        if (cmpIt == defInst.end() || cmpIt->second->op != IrOp::Cmp || cmpIt->second->args.size() != 2) {
            continue;
        }
        const IrCmpPred pred = cmpIt->second->pred;
        const bool trueIsBody = (lp.body.count(hdr.succs[0]) != 0 && lp.body.count(hdr.succs[1]) == 0);
        const bool falseIsBody = (lp.body.count(hdr.succs[1]) != 0 && lp.body.count(hdr.succs[0]) == 0);
        BlockId bodyEntry = kInvalidBlock;
        bool isUnsignedPred = false;
        if (trueIsBody && (pred == IrCmpPred::Slt || pred == IrCmpPred::Ult)) {
            bodyEntry = hdr.succs[0];
            isUnsignedPred = (pred == IrCmpPred::Ult);
        } else if (falseIsBody && (pred == IrCmpPred::Sge || pred == IrCmpPred::Uge)) {
            bodyEntry = hdr.succs[1];
            isUnsignedPred = (pred == IrCmpPred::Uge);
        } else {
            continue;
        }
        const ValueId ivVal = cmpIt->second->args[0];
        const ValueId limitVal = cmpIt->second->args[1];

        if (!isUnsignedPred) {
            // Signed comparisons require ArrayLenLoad (>= 0) plus canonical non-negative +1 IV.
            auto limIt = defInst.find(limitVal);
            if (limIt == defInst.end() || limIt->second->op != IrOp::ArrayLenLoad) {
                continue;
            }
            auto ivIt = defInst.find(ivVal);
            if (ivIt == defInst.end() || ivIt->second->op != IrOp::Phi || ivIt->second->phiIn.size() != 2) {
                continue;
            }
            ValueId initVal = kInvalidValue;
            ValueId stepVal = kInvalidValue;
            for (const auto& [pb, pv] : ivIt->second->phiIn) {
                if (pb == lp.preheader) {
                    initVal = pv;
                } else if (pb == lp.latch) {
                    stepVal = pv;
                }
            }
            if (initVal == kInvalidValue || stepVal == kInvalidValue) {
                continue;
            }
            auto initIt = defInst.find(initVal);
            if (initIt == defInst.end() || initIt->second->op != IrOp::ConstI32 || initIt->second->imm < 0) {
                continue;
            }
            auto stepIt = defInst.find(stepVal);
            if (stepIt == defInst.end() || stepIt->second->op != IrOp::AddI32 || stepIt->second->args.size() != 2) {
                continue;
            }
            ValueId rhs = kInvalidValue;
            if (stepIt->second->args[0] == ivVal) {
                rhs = stepIt->second->args[1];
            } else if (stepIt->second->args[1] == ivVal) {
                rhs = stepIt->second->args[0];
            } else {
                continue;
            }
            auto rhsIt = defInst.find(rhs);
            if (rhsIt == defInst.end() || rhsIt->second->op != IrOp::ConstI32 || rhsIt->second->imm != 1) {
                continue;
            }
        }

        for (BlockId b : lp.body) {
            if (b != bodyEntry && !Dominates(fn, bodyEntry, b)) {
                continue;
            }
            for (auto& ins : fn.blocks[b].insts) {
                if (!ins.isDead && ins.op == IrOp::BoundsCheck && ins.args.size() == 2 && ins.args[0] == ivVal &&
                    ins.args[1] == limitVal) {
                    ins.isDead = true;
                    ++stats.boundsChecksEliminated;
                }
            }
        }
    }
}

void RunLoopReductionPlan(IrFunction& fn, SsaOptStats& stats) {
    fn.reductionLoops.clear();
    if (fn.hasCalls) {
        return;
    }
    auto loops = FindNaturalLoops(fn);
    std::unordered_map<ValueId, const IrInst*> defInst;
    std::unordered_map<ValueId, BlockId> defBlock;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (!ins.isDead && ins.id != kInvalidValue) {
                defInst[ins.id] = &ins;
                defBlock[ins.id] = blk.id;
            }
        }
    }
    auto isReductionOp = [](IrOp op) noexcept {
        return op == IrOp::AddI32 || op == IrOp::XorI32 || op == IrOp::OrI32 || op == IrOp::AndI32 ||
               op == IrOp::AddF32;
    };

    for (const auto& lp : loops) {
        if (lp.preheader == kInvalidBlock || lp.body.size() != 2) {
            continue;
        }
        const BlockId hdrId = lp.header;
        const BlockId bodyId = lp.latch;
        if (hdrId == bodyId || lp.body.count(bodyId) == 0) {
            continue;
        }
        const IrBlock& pre = fn.blocks[lp.preheader];
        const IrBlock& hdr = fn.blocks[hdrId];
        const IrBlock& body = fn.blocks[bodyId];
        if (pre.succs.size() != 1 || pre.succs[0] != hdrId || body.succs.size() != 1 || body.succs[0] != hdrId ||
            hdr.succs.size() != 2) {
            continue;
        }

        const IrInst* term = nullptr;
        for (auto it = hdr.insts.rbegin(); it != hdr.insts.rend(); ++it) {
            if (!it->isDead) {
                term = &(*it);
                break;
            }
        }
        if (term == nullptr || term->op != IrOp::BranchCond || term->args.size() != 1) {
            continue;
        }
        auto cmpIt = defInst.find(term->args[0]);
        if (cmpIt == defInst.end() || cmpIt->second->op != IrOp::Cmp || cmpIt->second->args.size() != 2) {
            continue;
        }
        const IrCmpPred pred = cmpIt->second->pred;
        const bool trueIsBody = (hdr.succs[0] == bodyId && lp.body.count(hdr.succs[1]) == 0);
        const bool falseIsBody = (hdr.succs[1] == bodyId && lp.body.count(hdr.succs[0]) == 0);
        bool isSignedPred = false;
        if (trueIsBody && (pred == IrCmpPred::Ult || pred == IrCmpPred::Slt)) {
            isSignedPred = (pred == IrCmpPred::Slt);
        } else if (falseIsBody && (pred == IrCmpPred::Uge || pred == IrCmpPred::Sge)) {
            isSignedPred = (pred == IrCmpPred::Sge);
        } else {
            continue;
        }
        const ValueId ivPhiId = cmpIt->second->args[0];
        const ValueId lenValId = cmpIt->second->args[1];
        auto lenDefIt = defInst.find(lenValId);
        auto lenBlkIt = defBlock.find(lenValId);
        if (lenDefIt == defInst.end() || lenDefIt->second->op != IrOp::ArrayLenLoad || lenBlkIt == defBlock.end() ||
            lp.body.count(lenBlkIt->second) != 0) {
            continue;
        }

        // Require header to contain exactly two live Phis (iv, acc), optional SuspendPoll, optional Cmp, and
        // BranchCond.
        std::vector<const IrInst*> hdrPhis;
        const IrInst* hdrPoll = nullptr;
        bool hdrClean = true;
        for (const auto& ins : hdr.insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.op == IrOp::Phi) {
                hdrPhis.push_back(&ins);
            } else if (ins.op == IrOp::SuspendPoll && hdrPoll == nullptr && ins.hasFrameState) {
                hdrPoll = &ins;
            } else if (&ins != cmpIt->second && &ins != term) {
                hdrClean = false;
                break;
            }
        }
        if (!hdrClean || hdrPhis.size() != 2) {
            continue;
        }
        const IrInst* ivPhi =
            (hdrPhis[0]->id == ivPhiId) ? hdrPhis[0] : (hdrPhis[1]->id == ivPhiId ? hdrPhis[1] : nullptr);
        const IrInst* accPhi = (hdrPhis[0] == ivPhi) ? hdrPhis[1] : hdrPhis[0];
        if (ivPhi == nullptr || accPhi == nullptr || ivPhi->phiIn.size() != 2 || accPhi->phiIn.size() != 2) {
            continue;
        }

        auto getPhiIncoming = [&](const IrInst* phi, BlockId predId) -> ValueId {
            for (const auto& [pb, pv] : phi->phiIn) {
                if (pb == predId) {
                    return pv;
                }
            }
            return kInvalidValue;
        };
        const ValueId ivInit = getPhiIncoming(ivPhi, lp.preheader);
        const ValueId ivNext = getPhiIncoming(ivPhi, bodyId);
        const ValueId accInit = getPhiIncoming(accPhi, lp.preheader);
        const ValueId accNext = getPhiIncoming(accPhi, bodyId);
        if (ivInit == kInvalidValue || ivNext == kInvalidValue || accInit == kInvalidValue ||
            accNext == kInvalidValue) {
            continue;
        }
        if (isSignedPred) {
            auto initIt = defInst.find(ivInit);
            if (initIt == defInst.end() || initIt->second->op != IrOp::ConstI32 || initIt->second->imm < 0) {
                continue;
            }
        }

        // Verify ivNext = AddI32(ivPhi, 1).
        auto ivStepIt = defInst.find(ivNext);
        if (ivStepIt == defInst.end() || ivStepIt->second->op != IrOp::AddI32 || ivStepIt->second->args.size() != 2) {
            continue;
        }
        ValueId stepConst = kInvalidValue;
        if (ivStepIt->second->args[0] == ivPhiId) {
            stepConst = ivStepIt->second->args[1];
        } else if (ivStepIt->second->args[1] == ivPhiId) {
            stepConst = ivStepIt->second->args[0];
        } else {
            continue;
        }
        auto scIt = defInst.find(stepConst);
        if (scIt == defInst.end() || scIt->second->op != IrOp::ConstI32 || scIt->second->imm != 1) {
            continue;
        }

        // Verify accNext = reduceOp(accPhi, LoadElem32(dataPtr, ivPhi)).
        auto accStepIt = defInst.find(accNext);
        if (accStepIt == defInst.end() || !isReductionOp(accStepIt->second->op) ||
            accStepIt->second->args.size() != 2) {
            continue;
        }
        ValueId elemVal = kInvalidValue;
        if (accStepIt->second->args[0] == accPhi->id) {
            elemVal = accStepIt->second->args[1];
        } else if (accStepIt->second->args[1] == accPhi->id) {
            elemVal = accStepIt->second->args[0];
        } else {
            continue;
        }
        auto elemIt = defInst.find(elemVal);
        if (elemIt == defInst.end() || elemIt->second->op != IrOp::LoadElem32 || elemIt->second->args.size() != 2 ||
            elemIt->second->args[1] != ivPhiId) {
            continue;
        }
        const ValueId dataPtrId = elemIt->second->args[0];
        auto dpDefIt = defInst.find(dataPtrId);
        auto dpBlkIt = defBlock.find(dataPtrId);
        if (dpDefIt == defInst.end() || dpDefIt->second->op != IrOp::ArrayDataLoad || dpBlkIt == defBlock.end() ||
            lp.body.count(dpBlkIt->second) != 0) {
            continue;
        }
        if (accPhi->type == IrType::F32 && accStepIt->second->op != IrOp::AddF32) {
            continue;
        }
        if (accPhi->type == IrType::I32 && accStepIt->second->op == IrOp::AddF32) {
            continue;
        }

        // Verify body contains only loadElem, reduceOp, ivStep, stepConst, optional SuspendPoll, and Jump.
        bool bodyClean = true;
        bool hasPoll = false;
        FrameState pollFs;
        auto acceptPoll = [&](const IrInst& pIns) -> bool {
            if (hasPoll || !pIns.hasFrameState) {
                return false;
            }
            hasPoll = true;
            pollFs = pIns.frameState;
            // Rewrite body-local post-step values to loop-header values for clean pre-step poll sync.
            for (auto& [slot, lv] : pollFs.liveSlots) {
                if (lv == ivNext) {
                    lv = ivPhiId;
                } else if (lv == accNext) {
                    lv = accPhi->id;
                } else {
                    auto lbit = defBlock.find(lv);
                    if (lbit == defBlock.end() || lp.body.count(lbit->second) != 0) {
                        if (lv != ivPhiId && lv != accPhi->id) {
                            return false;
                        }
                    }
                }
            }
            return true;
        };
        if (hdrPoll != nullptr && !acceptPoll(*hdrPoll)) {
            continue;
        }
        for (const auto& ins : body.insts) {
            if (ins.isDead) {
                continue;
            }
            if (&ins == elemIt->second || &ins == accStepIt->second || &ins == ivStepIt->second ||
                &ins == scIt->second || ins.op == IrOp::Jump) {
                continue;
            }
            if (ins.op == IrOp::SuspendPoll && acceptPoll(ins)) {
                continue;
            }
            bodyClean = false;
            break;
        }
        if (!bodyClean) {
            continue;
        }
        SsaReductionLoop rl;
        rl.preheader = lp.preheader;
        rl.header = hdrId;
        rl.body = bodyId;
        rl.dataPtr = dataPtrId;
        rl.lenVal = lenValId;
        rl.ivPhi = ivPhiId;
        rl.accPhi = accPhi->id;
        rl.reduceOp = accStepIt->second->op;
        rl.hasSuspendPoll = hasPoll;
        rl.pollFrameState = std::move(pollFs);
        rl.ivSlot = static_cast<short>(ivPhi->imm);
        rl.accSlot = static_cast<short>(accPhi->imm);
        fn.reductionLoops.push_back(std::move(rl));
        ++stats.unrolledLoops;
    }
}

void RunScalarUnrollPlan(IrFunction& fn, SsaOptStats& stats) {
    fn.unrolledScalarLoops.clear();
    if (fn.hasCalls) {
        return;
    }
    std::unordered_set<BlockId> reductionHeaders;
    for (const auto& rl : fn.reductionLoops) {
        reductionHeaders.insert(rl.header);
    }
    auto loops = FindNaturalLoops(fn);
    std::unordered_map<ValueId, const IrInst*> defInst;
    std::unordered_map<ValueId, BlockId> defBlock;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (!ins.isDead && ins.id != kInvalidValue) {
                defInst[ins.id] = &ins;
                defBlock[ins.id] = blk.id;
            }
        }
    }
    auto isAllowedBodyOp = [&](const IrInst& ins) noexcept {
        switch (ins.op) {
        case IrOp::ConstI32:
        case IrOp::ConstF32:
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
        case IrOp::Sext8:
        case IrOp::Sext16:
        case IrOp::Zext8:
        case IrOp::Zext16:
        case IrOp::BitcastI32ToF32:
        case IrOp::BitcastF32ToI32:
        case IrOp::AddF32:
        case IrOp::SubF32:
        case IrOp::MulF32:
        case IrOp::DivF32:
        case IrOp::NegF32:
        case IrOp::Cmp:
            return true;
        case IrOp::DivI32:
        case IrOp::ModI32: {
            if (ins.args.size() != 2) {
                return false;
            }
            auto cit = defInst.find(ins.args[1]);
            if (cit == defInst.end() || cit->second->op != IrOp::ConstI32) {
                return false;
            }
            const std::int32_t d = static_cast<std::int32_t>(cit->second->imm);
            return d != 0 && d != 1 && d != -1 && d != INT_MIN;
        }
        case IrOp::DivU32:
        case IrOp::ModU32: {
            if (ins.args.size() != 2) {
                return false;
            }
            auto cit = defInst.find(ins.args[1]);
            if (cit == defInst.end() || cit->second->op != IrOp::ConstI32) {
                return false;
            }
            return static_cast<std::uint32_t>(cit->second->imm) != 0u;
        }
        default:
            return false;
        }
    };

    for (const auto& lp : loops) {
        if (lp.preheader == kInvalidBlock || lp.body.size() != 2 || reductionHeaders.count(lp.header) != 0) {
            continue;
        }
        const BlockId hdrId = lp.header;
        const BlockId bodyId = lp.latch;
        if (hdrId == bodyId || lp.body.count(bodyId) == 0) {
            continue;
        }
        const IrBlock& pre = fn.blocks[lp.preheader];
        const IrBlock& hdr = fn.blocks[hdrId];
        const IrBlock& body = fn.blocks[bodyId];
        if (pre.succs.size() != 1 || pre.succs[0] != hdrId || body.succs.size() != 1 || body.succs[0] != hdrId ||
            hdr.succs.size() != 2) {
            continue;
        }
        const IrInst* term = nullptr;
        for (auto it = hdr.insts.rbegin(); it != hdr.insts.rend(); ++it) {
            if (!it->isDead) {
                term = &(*it);
                break;
            }
        }
        if (term == nullptr || term->op != IrOp::BranchCond || term->args.size() != 1) {
            continue;
        }
        auto cmpIt = defInst.find(term->args[0]);
        if (cmpIt == defInst.end() || cmpIt->second->op != IrOp::Cmp || cmpIt->second->args.size() != 2) {
            continue;
        }
        const IrCmpPred pred = cmpIt->second->pred;
        const bool trueIsBody = (hdr.succs[0] == bodyId && lp.body.count(hdr.succs[1]) == 0);
        const bool falseIsBody = (hdr.succs[1] == bodyId && lp.body.count(hdr.succs[0]) == 0);
        bool isUnsignedPred = false;
        if (trueIsBody && (pred == IrCmpPred::Ult || pred == IrCmpPred::Slt)) {
            isUnsignedPred = (pred == IrCmpPred::Ult);
        } else if (falseIsBody && (pred == IrCmpPred::Uge || pred == IrCmpPred::Sge)) {
            isUnsignedPred = (pred == IrCmpPred::Uge);
        } else {
            continue;
        }
        const ValueId ivPhiId = cmpIt->second->args[0];
        const ValueId limitValId = cmpIt->second->args[1];
        auto limBlkIt = defBlock.find(limitValId);
        if (limBlkIt == defBlock.end() || lp.body.count(limBlkIt->second) != 0) {
            continue;
        }
        auto limDefIt = defInst.find(limitValId);
        if (limDefIt == defInst.end() || limDefIt->second->type != IrType::I32) {
            continue;
        }

        std::vector<const IrInst*> hdrPhis;
        const IrInst* hdrPoll = nullptr;
        bool hdrClean = true;
        for (const auto& ins : hdr.insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.op == IrOp::Phi) {
                if (ins.type != IrType::I32 && ins.type != IrType::F32) {
                    hdrClean = false;
                    break;
                }
                hdrPhis.push_back(&ins);
            } else if (ins.op == IrOp::SuspendPoll && hdrPoll == nullptr && ins.hasFrameState) {
                hdrPoll = &ins;
            } else if (&ins != cmpIt->second && &ins != term) {
                hdrClean = false;
                break;
            }
        }
        if (!hdrClean || hdrPhis.empty() || hdrPhis.size() > 6) {
            continue;
        }
        auto getPhiIncoming = [&](const IrInst* phi, BlockId predId) -> ValueId {
            for (const auto& [pb, pv] : phi->phiIn) {
                if (pb == predId) {
                    return pv;
                }
            }
            return kInvalidValue;
        };
        const IrInst* ivPhi = nullptr;
        for (const IrInst* phi : hdrPhis) {
            if (phi->id == ivPhiId) {
                ivPhi = phi;
                break;
            }
        }
        if (ivPhi == nullptr || ivPhi->phiIn.size() != 2 || ivPhi->type != IrType::I32) {
            continue;
        }
        const ValueId ivInit = getPhiIncoming(ivPhi, lp.preheader);
        const ValueId ivNext = getPhiIncoming(ivPhi, bodyId);
        if (ivInit == kInvalidValue || ivNext == kInvalidValue) {
            continue;
        }
        if (!isUnsignedPred) {
            auto initIt = defInst.find(ivInit);
            if (initIt == defInst.end() || initIt->second->op != IrOp::ConstI32 || initIt->second->imm < 0) {
                continue;
            }
        }
        auto ivStepIt = defInst.find(ivNext);
        if (ivStepIt == defInst.end() || ivStepIt->second->op != IrOp::AddI32 || ivStepIt->second->args.size() != 2) {
            continue;
        }
        ValueId stepConst = kInvalidValue;
        if (ivStepIt->second->args[0] == ivPhiId) {
            stepConst = ivStepIt->second->args[1];
        } else if (ivStepIt->second->args[1] == ivPhiId) {
            stepConst = ivStepIt->second->args[0];
        } else {
            continue;
        }
        auto scIt = defInst.find(stepConst);
        if (scIt == defInst.end() || scIt->second->op != IrOp::ConstI32 || scIt->second->imm != 1) {
            continue;
        }

        std::vector<std::pair<ValueId, ValueId>> carriedPhiNext;
        std::unordered_map<ValueId, ValueId> nextToPhi;
        bool phiOk = true;
        for (const IrInst* phi : hdrPhis) {
            if (phi->phiIn.size() != 2) {
                phiOk = false;
                break;
            }
            const ValueId nxt = getPhiIncoming(phi, bodyId);
            if (nxt == kInvalidValue) {
                phiOk = false;
                break;
            }
            carriedPhiNext.push_back({phi->id, nxt});
            nextToPhi[nxt] = phi->id;
        }
        if (!phiOk) {
            continue;
        }

        bool hasPoll = false;
        FrameState pollFs;
        auto acceptPoll = [&](const IrInst& pIns) -> bool {
            if (hasPoll || !pIns.hasFrameState) {
                return false;
            }
            hasPoll = true;
            pollFs = pIns.frameState;
            for (auto& [slot, lv] : pollFs.liveSlots) {
                auto ntIt = nextToPhi.find(lv);
                if (ntIt != nextToPhi.end()) {
                    lv = ntIt->second;
                    continue;
                }
                auto lbit = defBlock.find(lv);
                if (lbit == defBlock.end() || lp.body.count(lbit->second) != 0) {
                    bool isHdrPhi = false;
                    for (const IrInst* phi : hdrPhis) {
                        if (phi->id == lv) {
                            isHdrPhi = true;
                            break;
                        }
                    }
                    if (!isHdrPhi) {
                        return false;
                    }
                }
            }
            return true;
        };
        if (hdrPoll != nullptr && !acceptPoll(*hdrPoll)) {
            continue;
        }

        std::vector<std::size_t> bodyOpIndices;
        bool bodyOk = true;
        std::unordered_set<ValueId> bodyVals;
        for (std::size_t bi = 0; bi < body.insts.size(); ++bi) {
            const IrInst& ins = body.insts[bi];
            if (ins.isDead || ins.op == IrOp::Jump) {
                continue;
            }
            if (ins.op == IrOp::SuspendPoll) {
                if (!acceptPoll(ins)) {
                    bodyOk = false;
                    break;
                }
                continue;
            }
            if (!isAllowedBodyOp(ins)) {
                bodyOk = false;
                break;
            }
            if (ins.id != kInvalidValue) {
                bodyVals.insert(ins.id);
            }
            if (ins.op != IrOp::ConstI32 && ins.op != IrOp::ConstF32) {
                bodyOpIndices.push_back(bi);
            }
        }
        if (!bodyOk || bodyOpIndices.empty() || bodyOpIndices.size() > 24) {
            continue;
        }
        // Reject if any body-computed value escapes outside the loop body except via header phis.
        bool escapes = false;
        for (const auto& blk : fn.blocks) {
            if (blk.id == bodyId || blk.id == hdrId) {
                continue;
            }
            for (const auto& ins : blk.insts) {
                if (ins.isDead) {
                    continue;
                }
                for (ValueId a : ins.args) {
                    if (bodyVals.count(a) != 0) {
                        escapes = true;
                        break;
                    }
                }
                if (escapes) {
                    break;
                }
                for (const auto& [pb, pv] : ins.phiIn) {
                    (void)pb;
                    if (bodyVals.count(pv) != 0) {
                        escapes = true;
                        break;
                    }
                }
                if (escapes) {
                    break;
                }
            }
            if (escapes) {
                break;
            }
        }
        if (escapes) {
            continue;
        }
        // Detect a single associative integer accumulator phi safe to split across lanes (never AddF32).
        ValueId accPhiId = kInvalidValue;
        ValueId accNextId = kInvalidValue;
        IrOp accReduceOp = IrOp::AddI32;
        if (carriedPhiNext.size() == 2) {
            for (const auto& [phiId, nxtId] : carriedPhiNext) {
                if (phiId == ivPhiId) {
                    continue;
                }
                auto pIt = defInst.find(phiId);
                auto nIt = defInst.find(nxtId);
                if (pIt == defInst.end() || nIt == defInst.end() || pIt->second->type != IrType::I32) {
                    break;
                }
                const IrOp rop = nIt->second->op;
                if (rop != IrOp::AddI32 && rop != IrOp::XorI32 && rop != IrOp::OrI32 && rop != IrOp::AndI32) {
                    break;
                }
                if (nIt->second->args.size() != 2 || (nIt->second->args[0] != phiId && nIt->second->args[1] != phiId) ||
                    (nIt->second->args[0] == phiId && nIt->second->args[1] == phiId)) {
                    break;
                }
                bool usedElsewhereInBody = false;
                for (std::size_t bi : bodyOpIndices) {
                    const IrInst& bIns = body.insts[bi];
                    if (bIns.id == nxtId) {
                        continue;
                    }
                    for (ValueId a : bIns.args) {
                        if (a == phiId) {
                            usedElsewhereInBody = true;
                            break;
                        }
                    }
                    if (usedElsewhereInBody) {
                        break;
                    }
                }
                if (!usedElsewhereInBody) {
                    accPhiId = phiId;
                    accNextId = nxtId;
                    accReduceOp = rop;
                }
                break;
            }
        }
        SsaScalarUnrollLoop ul;
        ul.preheader = lp.preheader;
        ul.header = hdrId;
        ul.body = bodyId;
        ul.ivPhi = ivPhiId;
        ul.limitVal = limitValId;
        ul.ivNext = ivNext;
        ul.accPhi = accPhiId;
        ul.accNext = accNextId;
        ul.accOp = accReduceOp;
        ul.isUnsignedPred = isUnsignedPred;
        ul.hasSuspendPoll = hasPoll;
        ul.pollFrameState = std::move(pollFs);
        ul.carriedPhiNext = std::move(carriedPhiNext);
        ul.bodyOpIndices = std::move(bodyOpIndices);
        fn.unrolledScalarLoops.push_back(std::move(ul));
        ++stats.scalarUnrolledLoops;
    }
}

void RunDce(IrFunction& fn, SsaOptStats& stats) {
    std::unordered_set<ValueId> live;
    std::vector<ValueId> work;
    auto mark = [&](ValueId v) {
        if (v != kInvalidValue && live.insert(v).second) {
            work.push_back(v);
        }
    };
    auto isRoot = [](IrOp op) noexcept {
        return IsTerminator(op) || IsTrappingOp(op) || op == IrOp::StoreSlot32 || op == IrOp::StoreSlotPtr ||
               op == IrOp::StoreField32 || op == IrOp::StoreElem32;
    };

    std::unordered_map<ValueId, const IrInst*> defMap;
    for (const auto& blk : fn.blocks) {
        for (const auto& ins : blk.insts) {
            if (ins.isDead) {
                continue;
            }
            if (ins.id != kInvalidValue) {
                defMap[ins.id] = &ins;
            }
            if (isRoot(ins.op)) {
                mark(ins.id);
                for (ValueId a : ins.args) {
                    mark(a);
                }
                if (ins.hasFrameState) {
                    for (const auto& [slot, lv] : ins.frameState.liveSlots) {
                        (void)slot;
                        mark(lv);
                    }
                }
            }
        }
    }
    while (!work.empty()) {
        const ValueId v = work.back();
        work.pop_back();
        auto it = defMap.find(v);
        if (it == defMap.end()) {
            continue;
        }
        const IrInst* ins = it->second;
        for (ValueId a : ins->args) {
            mark(a);
        }
        for (const auto& [pb, pv] : ins->phiIn) {
            (void)pb;
            mark(pv);
        }
    }
    for (auto& blk : fn.blocks) {
        for (auto& ins : blk.insts) {
            if (!ins.isDead && !isRoot(ins.op) && (ins.id == kInvalidValue || live.count(ins.id) == 0)) {
                ins.isDead = true;
                ++stats.deadInstsRemoved;
            }
        }
    }
}

} // namespace ssa_opt_detail

void RunSsaOptPasses(IrFunction& fn, const JitConfig& config, SsaOptStats* outStats) {
    (void)config;
    SsaOptStats local;
    SsaOptStats& stats = (outStats != nullptr) ? *outStats : local;
    ssa_opt_detail::RunSimplifyTrivialPhis(fn);
    ssa_opt_detail::RunConstFoldAndAlgebraic(fn, stats);
    ssa_opt_detail::EnsureLoopPreheaders(fn);
    ssa_opt_detail::RunSimplifyTrivialPhis(fn);
    ssa_opt_detail::RunGvn(fn, stats);
    ssa_opt_detail::RunLicm(fn, stats);
    ssa_opt_detail::RunGvn(fn, stats);
    ssa_opt_detail::RunIvBoundsCheckElim(fn, stats);
    ssa_opt_detail::RunDce(fn, stats);
    ssa_opt_detail::RunSimplifyTrivialPhis(fn);
    ssa_opt_detail::RunLoopReductionPlan(fn, stats);
    ssa_opt_detail::RunScalarUnrollPlan(fn, stats);
}

bool IsSsaProfitable(const IrFunction& fn, const SsaOptStats& stats, const FunctionAnalysis& analysis) noexcept {
    (void)analysis;
    if (fn.hasCalls) {
        return false;
    }
    return !fn.reductionLoops.empty() || !fn.unrolledScalarLoops.empty() || stats.boundsChecksEliminated > 0 ||
           stats.licmHoisted > 0;
}

} // namespace hl::scripting::jit::ir
