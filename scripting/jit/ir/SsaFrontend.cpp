#include "scripting/jit/ir/SsaIr.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit::ir {

namespace ssa_fe_detail {

struct ArrayCallInfo {
    bool isOpIndex = false;
    bool isLength = false;
    bool isFloat = false;
};

ArrayCallInfo ClassifyArrayCall(const asCScriptEngine* engine, const JitConfig& config, asDWORD funcId) {
    ArrayCallInfo out;
    if (engine == nullptr || !config.arrayAccessFastPath || !config.arrayAccess.IsValid() ||
        funcId >= engine->scriptFunctions.GetLength()) {
        return out;
    }
    const asCScriptFunction* fn = engine->scriptFunctions[funcId];
    if (fn == nullptr || fn->objectType == nullptr) {
        return out;
    }
    const char* tn = fn->objectType->GetName();
    if (tn == nullptr || config.arrayAccess.templateName != tn) {
        return out;
    }
    const asCObjectType* ot = fn->objectType;
    if (ot->templateSubTypes.GetLength() != 1) {
        return out;
    }
    const asCDataType& sub = ot->templateSubTypes[0];
    if (sub.IsObject() || sub.IsObjectHandle() || sub.IsReference() || sub.GetSizeInMemoryBytes() != 4) {
        return out;
    }
    const char* name = fn->GetName();
    if (name == nullptr) {
        return out;
    }
    if (config.arrayAccess.indexMethod == name && fn->parameterTypes.GetLength() == 1 && fn->returnType.IsReference()) {
        out.isOpIndex = true;
        out.isFloat = sub.IsFloatType();
        return out;
    }
    if (std::strcmp(name, "length") == 0 && fn->parameterTypes.GetLength() == 0 && fn->returnType.IsUnsignedType() &&
        fn->returnType.GetSizeInMemoryBytes() == 4) {
        out.isLength = true;
        return out;
    }
    return out;
}

bool IsSupportedOpcode(asEBCInstr op, const asCScriptEngine* engine, const JitConfig& config, const asDWORD* ip) {
    switch (op) {
    case asBC_JitEntry:
    case asBC_LABEL:
    case asBC_Block:
    case asBC_ObjInfo:
    case asBC_VarDecl:
    case asBC_LINE:
    case asBC_SUSPEND:
    case asBC_ClrHi:
    case asBC_RET:
    case asBC_JMP:
    case asBC_JZ:
    case asBC_JNZ:
    case asBC_JS:
    case asBC_JNS:
    case asBC_JP:
    case asBC_JNP:
    case asBC_JLowZ:
    case asBC_JLowNZ:
    case asBC_TZ:
    case asBC_TNZ:
    case asBC_TS:
    case asBC_TNS:
    case asBC_TP:
    case asBC_TNP:
    case asBC_SetV1:
    case asBC_SetV2:
    case asBC_SetV4:
    case asBC_CpyVtoV4:
    case asBC_CpyVtoR4:
    case asBC_CpyRtoV4:
    case asBC_IncVi:
    case asBC_DecVi:
    case asBC_NEGi:
    case asBC_NEGf:
    case asBC_BNOT:
    case asBC_NOT:
    case asBC_ADDi:
    case asBC_SUBi:
    case asBC_MULi:
    case asBC_DIVi:
    case asBC_MODi:
    case asBC_DIVu:
    case asBC_MODu:
    case asBC_BAND:
    case asBC_BOR:
    case asBC_BXOR:
    case asBC_BSLL:
    case asBC_BSRL:
    case asBC_BSRA:
    case asBC_ADDIi:
    case asBC_SUBIi:
    case asBC_MULIi:
    case asBC_ADDf:
    case asBC_SUBf:
    case asBC_MULf:
    case asBC_DIVf:
    case asBC_ADDIf:
    case asBC_SUBIf:
    case asBC_MULIf:
    case asBC_iTOf:
    case asBC_fTOi:
    case asBC_uTOf:
    case asBC_fTOu:
    case asBC_sbTOi:
    case asBC_swTOi:
    case asBC_ubTOi:
    case asBC_uwTOi:
    case asBC_iTOb:
    case asBC_iTOw:
    case asBC_CMPi:
    case asBC_CMPIi:
    case asBC_CMPu:
    case asBC_CMPIu:
    case asBC_CMPf:
    case asBC_CMPIf:
    case asBC_CmpPtr:
    case asBC_LoadThisR:
    case asBC_LoadRObjR:
    case asBC_RDR4:
    case asBC_WRTV4:
    case asBC_INCi:
    case asBC_DECi:
    case asBC_ChkNullV:
    case asBC_FREE:
    case asBC_PshVPtr:
    case asBC_PshV4:
    case asBC_PshC4:
    case asBC_ADDSi:
    case asBC_PopRPtr:
    case asBC_PopPtr:
        return true;
    case asBC_CALLSYS:
    case asBC_Thiscall1: {
        const ArrayCallInfo info = ClassifyArrayCall(engine, config, ReadBcDWordArg(ip, 1));
        return info.isOpIndex || info.isLength;
    }
    default:
        return false;
    }
}

bool IsBranchOp(asEBCInstr op) noexcept {
    switch (op) {
    case asBC_JMP:
    case asBC_JZ:
    case asBC_JNZ:
    case asBC_JS:
    case asBC_JNS:
    case asBC_JP:
    case asBC_JNP:
    case asBC_JLowZ:
    case asBC_JLowNZ:
        return true;
    default:
        return false;
    }
}

struct BraunBuilder {
    IrFunction& fn;
    std::unordered_map<BlockId, std::unordered_map<short, ValueId>> currentDef;
    std::unordered_set<BlockId> sealed;
    std::unordered_map<BlockId, std::vector<std::pair<short, ValueId>>> incompletePhis;
    std::unordered_map<ValueId, std::pair<BlockId, std::size_t>> valLoc;

    void AddEdge(BlockId from, BlockId to) {
        fn.blocks[from].succs.push_back(to);
        fn.blocks[to].preds.push_back(from);
    }

    ValueId EmitInst(BlockId blk, IrInst inst) {
        if (inst.type != IrType::Void && inst.id == kInvalidValue) {
            inst.id = fn.AllocValue();
        }
        const std::size_t idx = fn.blocks[blk].insts.size();
        const ValueId id = inst.id;
        fn.blocks[blk].insts.push_back(std::move(inst));
        if (id != kInvalidValue) {
            valLoc[id] = {blk, idx};
        }
        return id;
    }

    ValueId InsertPhiAtFront(BlockId blk, short slot, IrType type) {
        IrInst phi;
        phi.id = fn.AllocValue();
        phi.op = IrOp::Phi;
        phi.type = type;
        phi.imm = slot;
        auto& insts = fn.blocks[blk].insts;
        std::size_t insertPos = 0;
        while (insertPos < insts.size() && insts[insertPos].op == IrOp::Phi) {
            ++insertPos;
        }
        insts.insert(insts.begin() + static_cast<std::ptrdiff_t>(insertPos), std::move(phi));
        const ValueId id = insts[insertPos].id;
        valLoc[id] = {blk, insertPos};
        return id;
    }

    IrInst* FindInst(ValueId val) {
        auto it = valLoc.find(val);
        if (it == valLoc.end()) {
            return nullptr;
        }
        auto& insts = fn.blocks[it->second.first].insts;
        for (auto& ins : insts) {
            if (ins.id == val) {
                return &ins;
            }
        }
        return nullptr;
    }

    void WriteVar(short slot, BlockId blk, ValueId val) {
        currentDef[blk][slot] = val;
    }

    ValueId ReadVar(short slot, BlockId blk, IrType hintType) {
        auto bit = currentDef.find(blk);
        if (bit != currentDef.end()) {
            auto sit = bit->second.find(slot);
            if (sit != bit->second.end()) {
                return sit->second;
            }
        }
        return ReadVarRecursive(slot, blk, hintType);
    }

    ValueId ReadVarRecursive(short slot, BlockId blk, IrType hintType) {
        ValueId val = kInvalidValue;
        if (sealed.count(blk) == 0) {
            val = InsertPhiAtFront(blk, slot, hintType);
            incompletePhis[blk].push_back({slot, val});
        } else if (fn.blocks[blk].preds.size() == 1) {
            val = ReadVar(slot, fn.blocks[blk].preds[0], hintType);
        } else if (!fn.blocks[blk].preds.empty()) {
            val = InsertPhiAtFront(blk, slot, hintType);
            WriteVar(slot, blk, val);
            val = AddPhiOperands(slot, blk, val, hintType);
        } else {
            IrInst z;
            z.type = hintType;
            if (hintType == IrType::Ptr) {
                z.op = IrOp::ConstPtr;
                z.imm = 0;
            } else if (hintType == IrType::F32) {
                z.op = IrOp::ConstF32;
                z.imm = 0;
            } else {
                z.op = IrOp::ConstI32;
                z.imm = 0;
            }
            val = EmitInst(blk, std::move(z));
        }
        WriteVar(slot, blk, val);
        return val;
    }

    ValueId AddPhiOperands(short slot, BlockId blk, ValueId phiId, IrType hintType) {
        std::vector<std::pair<BlockId, ValueId>> ops;
        ops.reserve(fn.blocks[blk].preds.size());
        for (BlockId p : fn.blocks[blk].preds) {
            ops.push_back({p, ReadVar(slot, p, hintType)});
        }
        if (IrInst* phi = FindInst(phiId)) {
            phi->phiIn = std::move(ops);
        }
        return TryRemoveTrivialPhi(phiId);
    }

    ValueId TryRemoveTrivialPhi(ValueId phiId) {
        IrInst* phi = FindInst(phiId);
        if (phi == nullptr || phi->op != IrOp::Phi || phi->isDead) {
            return phiId;
        }
        ValueId same = kInvalidValue;
        for (const auto& [pred, val] : phi->phiIn) {
            (void)pred;
            if (val == same || val == phiId) {
                continue;
            }
            if (same != kInvalidValue) {
                return phiId;
            }
            same = val;
        }
        if (same == kInvalidValue) {
            return phiId;
        }
        phi->isDead = true;
        // Rewrite references in currentDef and instructions cleanly.
        for (auto& [b, map] : currentDef) {
            (void)b;
            for (auto& [s, v] : map) {
                if (v == phiId) {
                    v = same;
                }
            }
        }
        for (auto& b : fn.blocks) {
            for (auto& ins : b.insts) {
                if (ins.isDead) {
                    continue;
                }
                for (ValueId& a : ins.args) {
                    if (a == phiId) {
                        a = same;
                    }
                }
                for (auto& [pb, pv] : ins.phiIn) {
                    (void)pb;
                    if (pv == phiId) {
                        pv = same;
                    }
                }
            }
        }
        return same;
    }

    void SealBlock(BlockId blk) {
        if (!sealed.insert(blk).second) {
            return;
        }
        auto it = incompletePhis.find(blk);
        if (it == incompletePhis.end()) {
            return;
        }
        auto phis = std::move(it->second);
        incompletePhis.erase(it);
        for (const auto& [slot, phiId] : phis) {
            IrType ty = IrType::I32;
            if (auto st = fn.slotTypes.find(slot); st != fn.slotTypes.end()) {
                ty = st->second;
            }
            AddPhiOperands(slot, blk, phiId, ty);
        }
    }
};

struct VirtualStackItem {
    enum class Kind : std::uint8_t { PtrSlot = 0, ValI32, ValF32 };
    Kind kind = Kind::ValI32;
    short slot = 0;
    ValueId val = kInvalidValue;
};

struct PendingFieldRef {
    bool valid = false;
    ValueId basePtr = kInvalidValue;
    std::int32_t offset = 0;
    bool isArrayElem = false;
    ValueId arrData = kInvalidValue;
    ValueId arrLen = kInvalidValue;
    ValueId arrIdx = kInvalidValue;
    bool arrIsFloat = false;
    const asDWORD* bcIp = nullptr;
};

} // namespace ssa_fe_detail

bool BuildSsaFromBytecode(asIScriptFunction* func, const asDWORD* bc, const FunctionAnalysis& analysis,
                          const JitConfig& config, IrFunction& outFn) {
    outFn = IrFunction{};
    if (func == nullptr || bc == nullptr || analysis.insts.empty() || analysis.hasTryCatch ||
        analysis.jitEntries.empty() || analysis.jitEntries.size() > 64) {
        return false;
    }
    auto* impl = static_cast<asCScriptFunction*>(func);
    auto* engine = static_cast<asCScriptEngine*>(func->GetEngine());
    if (impl->scriptData == nullptr || impl->DoesReturnOnStack()) {
        return false;
    }
    const asCDataType& rt = impl->returnType;
    if (rt.IsObject() || rt.IsObjectHandle() || rt.IsReference() || rt.IsDoubleType() ||
        (rt.GetTokenType() != ttVoid && rt.GetSizeInMemoryBytes() != 4)) {
        return false;
    }
    outFn.func = func;
    outFn.bc = bc;
    outFn.isVoidReturn = (rt.GetTokenType() == ttVoid);

    for (std::size_t i = 0; i < analysis.insts.size(); ++i) {
        const auto& inst = analysis.insts[i];
        if (!ssa_fe_detail::IsSupportedOpcode(inst.opcode, engine, config, bc + inst.wordOffset)) {
            return false;
        }
    }

    // Track static slot types; mixed I32/F32 scalar slots canonicalize to I32 with explicit bitcasts.
    std::unordered_set<short> slotSet;
    std::unordered_set<short> mixedScalarSlots;
    auto recordSlotType = [&](short slot, IrType ty) -> bool {
        slotSet.insert(slot);
        auto it = outFn.slotTypes.find(slot);
        if (it == outFn.slotTypes.end()) {
            outFn.slotTypes[slot] = ty;
            return true;
        }
        if (it->second == ty) {
            return true;
        }
        if ((it->second == IrType::I32 && ty == IrType::F32) || (it->second == IrType::F32 && ty == IrType::I32)) {
            it->second = IrType::I32;
            mixedScalarSlots.insert(slot);
            return true;
        }
        return false;
    };

    const bool hasObj = (impl->objectType != nullptr);
    if (hasObj) {
        if (!recordSlotType(0, IrType::Ptr)) {
            return false;
        }
    }
    int paramWord = hasObj ? kPtrWords : 0;
    for (asUINT pi = 0; pi < impl->parameterTypes.GetLength(); ++pi) {
        const asCDataType& pt = impl->parameterTypes[pi];
        const short slot = static_cast<short>(-paramWord);
        if (pt.IsObjectHandle() || pt.IsReference()) {
            if (!recordSlotType(slot, IrType::Ptr)) {
                return false;
            }
            paramWord += kPtrWords;
        } else if (pt.IsFloatType()) {
            if (!recordSlotType(slot, IrType::F32)) {
                return false;
            }
            paramWord += 1;
        } else if (pt.GetSizeInMemoryBytes() == 4 && !pt.IsObject()) {
            if (!recordSlotType(slot, IrType::I32)) {
                return false;
            }
            paramWord += 1;
        } else {
            return false;
        }
    }

    std::unordered_set<short> intSlots;
    std::unordered_set<short> floatSlots;
    std::unordered_set<short> convInPlaceSlots;
    for (const auto& inst : analysis.insts) {
        const asDWORD* ip = bc + inst.wordOffset;
        switch (inst.opcode) {
        case asBC_ADDi:
        case asBC_SUBi:
        case asBC_MULi:
        case asBC_DIVi:
        case asBC_MODi:
        case asBC_DIVu:
        case asBC_MODu:
        case asBC_BAND:
        case asBC_BOR:
        case asBC_BXOR:
        case asBC_BSLL:
        case asBC_BSRL:
        case asBC_BSRA:
            intSlots.insert(ReadBcSWordArg0(ip));
            intSlots.insert(ReadBcSWordArg1(ip));
            intSlots.insert(ReadBcSWordArg2(ip));
            break;
        case asBC_ADDIi:
        case asBC_SUBIi:
        case asBC_MULIi:
            intSlots.insert(ReadBcSWordArg0(ip));
            intSlots.insert(ReadBcSWordArg1(ip));
            break;
        case asBC_CMPi:
        case asBC_CMPu:
            intSlots.insert(ReadBcSWordArg0(ip));
            intSlots.insert(ReadBcSWordArg1(ip));
            break;
        case asBC_IncVi:
        case asBC_DecVi:
        case asBC_NEGi:
        case asBC_BNOT:
        case asBC_NOT:
        case asBC_CMPIi:
        case asBC_CMPIu:
        case asBC_SetV1:
        case asBC_SetV2:
        case asBC_sbTOi:
        case asBC_swTOi:
        case asBC_ubTOi:
        case asBC_uwTOi:
        case asBC_iTOb:
        case asBC_iTOw:
            intSlots.insert(ReadBcSWordArg0(ip));
            break;
        case asBC_ADDf:
        case asBC_SUBf:
        case asBC_MULf:
        case asBC_DIVf:
            floatSlots.insert(ReadBcSWordArg0(ip));
            floatSlots.insert(ReadBcSWordArg1(ip));
            floatSlots.insert(ReadBcSWordArg2(ip));
            break;
        case asBC_ADDIf:
        case asBC_SUBIf:
        case asBC_MULIf:
        case asBC_CMPf:
            floatSlots.insert(ReadBcSWordArg0(ip));
            floatSlots.insert(ReadBcSWordArg1(ip));
            break;
        case asBC_NEGf:
        case asBC_CMPIf:
            floatSlots.insert(ReadBcSWordArg0(ip));
            break;
        case asBC_iTOf:
        case asBC_fTOi:
        case asBC_uTOf:
        case asBC_fTOu:
            convInPlaceSlots.insert(ReadBcSWordArg0(ip));
            break;
        case asBC_LoadRObjR:
        case asBC_PshVPtr:
        case asBC_ChkNullV:
        case asBC_FREE:
            if (!recordSlotType(ReadBcSWordArg0(ip), IrType::Ptr)) {
                return false;
            }
            break;
        case asBC_CmpPtr:
            if (!recordSlotType(ReadBcSWordArg0(ip), IrType::Ptr) ||
                !recordSlotType(ReadBcSWordArg1(ip), IrType::Ptr)) {
                return false;
            }
            break;
        default:
            break;
        }
    }
    if (!convInPlaceSlots.empty()) {
        // In-place int<->float slots require value-level type tracking; keep fallback clean for now.
        return false;
    }
    for (short s : intSlots) {
        if (!recordSlotType(s, IrType::I32)) {
            return false;
        }
    }
    for (short s : floatSlots) {
        if (!recordSlotType(s, IrType::F32)) {
            return false;
        }
    }
    // Propagate types across CpyVtoV4 and RDR4/WRTV4 from opIndex/LoadThisR.
    bool propChanged = true;
    while (propChanged) {
        propChanged = false;
        for (std::size_t i = 0; i < analysis.insts.size(); ++i) {
            const auto& inst = analysis.insts[i];
            const asDWORD* ip = bc + inst.wordOffset;
            if (inst.opcode == asBC_CpyVtoV4) {
                const short d = ReadBcSWordArg0(ip);
                const short s = ReadBcSWordArg1(ip);
                auto dit = outFn.slotTypes.find(d);
                auto sit = outFn.slotTypes.find(s);
                if (dit != outFn.slotTypes.end() && sit != outFn.slotTypes.end()) {
                    if (dit->second != sit->second && (dit->second == IrType::Ptr || sit->second == IrType::Ptr)) {
                        return false;
                    }
                    continue;
                }
                if (dit == outFn.slotTypes.end() && sit != outFn.slotTypes.end()) {
                    outFn.slotTypes[d] = sit->second;
                    slotSet.insert(d);
                    propChanged = true;
                } else if (sit == outFn.slotTypes.end() && dit != outFn.slotTypes.end()) {
                    outFn.slotTypes[s] = dit->second;
                    slotSet.insert(s);
                    propChanged = true;
                }
            } else if ((inst.opcode == asBC_CALLSYS || inst.opcode == asBC_Thiscall1)) {
                const auto ac = ssa_fe_detail::ClassifyArrayCall(engine, config, ReadBcDWordArg(ip, 1));
                if (ac.isOpIndex && i + 1 < analysis.insts.size() && analysis.insts[i + 1].opcode == asBC_RDR4) {
                    const short dst = ReadBcSWordArg0(bc + analysis.insts[i + 1].wordOffset);
                    const IrType ty = ac.isFloat ? IrType::F32 : IrType::I32;
                    if (!recordSlotType(dst, ty)) {
                        return false;
                    }
                } else if (ac.isLength && i + 1 < analysis.insts.size() &&
                           analysis.insts[i + 1].opcode == asBC_CpyRtoV4) {
                    const short dst = ReadBcSWordArg0(bc + analysis.insts[i + 1].wordOffset);
                    if (!recordSlotType(dst, IrType::I32)) {
                        return false;
                    }
                }
            } else if (inst.opcode == asBC_CpyRtoV4 && i > 0) {
                const auto prevOp = analysis.insts[i - 1].opcode;
                if (prevOp == asBC_CMPi || prevOp == asBC_CMPIi || prevOp == asBC_CMPu || prevOp == asBC_CMPIu ||
                    prevOp == asBC_CMPf || prevOp == asBC_CMPIf || prevOp == asBC_CmpPtr) {
                    if (!recordSlotType(ReadBcSWordArg0(ip), IrType::I32)) {
                        return false;
                    }
                }
            } else if (inst.opcode == asBC_SetV4 || inst.opcode == asBC_RDR4 || inst.opcode == asBC_WRTV4 ||
                       inst.opcode == asBC_PshV4 || inst.opcode == asBC_CpyVtoR4 || inst.opcode == asBC_CpyRtoV4) {
                const short s = ReadBcSWordArg0(ip);
                if (outFn.slotTypes.find(s) == outFn.slotTypes.end()) {
                    outFn.slotTypes[s] = IrType::I32;
                    slotSet.insert(s);
                    propChanged = true;
                }
            }
        }
    }
    for (const auto& [s, ty] : outFn.slotTypes) {
        if (ty == IrType::Ptr && s != 0) {
            // Check pointer slot isn't aliased with a scalar slot on x64.
            if constexpr (kPtrWords == 2) {
                if (outFn.slotTypes.count(static_cast<short>(s - 1)) != 0) {
                    return false;
                }
            }
        }
    }
    outFn.trackedSlots.assign(slotSet.begin(), slotSet.end());
    std::sort(outFn.trackedSlots.begin(), outFn.trackedSlots.end());

    // Filter OSR entries to entry point plus backedge loop headers when OSR is active.
    if (analysis.jitEntries.empty()) {
        return false;
    }
    std::unordered_set<std::size_t> backedgeTargetInsts;
    for (std::size_t i = 0; i < analysis.insts.size(); ++i) {
        const auto& inst = analysis.insts[i];
        if (!inst.isBackedge || !ssa_fe_detail::IsBranchOp(inst.opcode)) {
            continue;
        }
        const int rel = ReadBcIntArg(bc + inst.wordOffset, 1);
        const std::int64_t tw = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
        if (tw >= 0) {
            auto tit = analysis.wordOffsetToInst.find(static_cast<std::size_t>(tw));
            if (tit != analysis.wordOffsetToInst.end()) {
                backedgeTargetInsts.insert(tit->second);
            }
        }
    }
    std::vector<JitEntryInfo> activeOsrEntries;
    activeOsrEntries.push_back(analysis.jitEntries[0]);
    std::unordered_set<std::size_t> activeOsrInsts;
    activeOsrInsts.insert(analysis.jitEntries[0].instIndex);
    if (config.adaptiveAuto || config.enableTieredOsr) {
        for (std::size_t k = 1; k < analysis.jitEntries.size(); ++k) {
            const auto& je = analysis.jitEntries[k];
            if (backedgeTargetInsts.count(je.instIndex) != 0 && activeOsrInsts.insert(je.instIndex).second) {
                activeOsrEntries.push_back(je);
            }
        }
    }

    // Identify bytecode block start instruction indices.
    std::vector<bool> isLeader(analysis.insts.size(), false);
    isLeader[0] = true;
    for (std::size_t i = 0; i < analysis.insts.size(); ++i) {
        const auto& inst = analysis.insts[i];
        if (inst.isJumpTarget || activeOsrInsts.count(i) != 0) {
            isLeader[i] = true;
        }
        if (ssa_fe_detail::IsBranchOp(inst.opcode) || inst.opcode == asBC_RET) {
            if (i + 1 < analysis.insts.size()) {
                isLeader[i + 1] = true;
            }
        }
    }

    std::unordered_map<std::size_t, BlockId> instToBlock;
    auto newBlock = [&](std::size_t bcIdx) -> BlockId {
        const BlockId id = static_cast<BlockId>(outFn.blocks.size());
        IrBlock blk;
        blk.id = id;
        blk.bcStartIdx = bcIdx;
        outFn.blocks.push_back(std::move(blk));
        return id;
    };

    const bool multiOsr = (activeOsrEntries.size() > 1);
    const BlockId dispatchBlk = multiOsr ? newBlock(0) : kInvalidBlock;

    std::vector<std::size_t> leaderInsts;
    for (std::size_t i = 0; i < analysis.insts.size(); ++i) {
        if (isLeader[i]) {
            leaderInsts.push_back(i);
        }
    }
    std::vector<BlockId> codeBlocks;
    codeBlocks.reserve(leaderInsts.size());
    for (std::size_t li : leaderInsts) {
        const BlockId bid = newBlock(li);
        instToBlock[li] = bid;
        codeBlocks.push_back(bid);
    }

    // Create entry trampoline blocks for OSR dispatch if multiple entries exist.
    std::unordered_map<BlockId, asPWORD> targetOsrArg;
    for (const auto& je : activeOsrEntries) {
        auto it = instToBlock.find(je.instIndex);
        if (it == instToBlock.end()) {
            return false;
        }
        targetOsrArg[it->second] = je.jitArg;
    }

    ssa_fe_detail::BraunBuilder bb{outFn};

    auto emitEntryLoads = [&](BlockId blk, bool loadAllLocals) {
        for (short s : outFn.trackedSlots) {
            const IrType ty = outFn.slotTypes[s];
            const bool isArgOrThis = (s <= 0);
            if (!loadAllLocals && !isArgOrThis) {
                IrInst z;
                z.type = ty;
                if (ty == IrType::Ptr) {
                    z.op = IrOp::ConstPtr;
                } else if (ty == IrType::F32) {
                    z.op = IrOp::ConstF32;
                } else {
                    z.op = IrOp::ConstI32;
                }
                bb.WriteVar(s, blk, bb.EmitInst(blk, std::move(z)));
                continue;
            }
            IrInst ld;
            ld.type = ty;
            ld.op = (ty == IrType::Ptr) ? IrOp::LoadSlotPtr : IrOp::LoadSlot32;
            ld.imm = s;
            bb.WriteVar(s, blk, bb.EmitInst(blk, std::move(ld)));
        }
    };

    if (multiOsr) {
        IrInst disp;
        disp.op = IrOp::OsrDispatch;
        disp.type = IrType::Void;
        for (std::size_t k = 0; k < activeOsrEntries.size(); ++k) {
            const auto& je = activeOsrEntries[k];
            const BlockId tgt = instToBlock[je.instIndex];
            const BlockId tramp = newBlock(je.instIndex);
            outFn.blocks[tramp].osrJitArg = je.jitArg;
            bb.AddEdge(dispatchBlk, tramp);
            emitEntryLoads(tramp, k != 0);
            IrInst jmp;
            jmp.op = IrOp::Jump;
            jmp.type = IrType::Void;
            bb.EmitInst(tramp, std::move(jmp));
            bb.AddEdge(tramp, tgt);
            bb.SealBlock(tramp);
            disp.osrTargets.push_back({je.jitArg, tramp});
        }
        bb.EmitInst(dispatchBlk, std::move(disp));
        bb.SealBlock(dispatchBlk);
    } else {
        const BlockId entryBlk = codeBlocks[0];
        outFn.blocks[entryBlk].osrJitArg = activeOsrEntries[0].jitArg;
        emitEntryLoads(entryBlk, false);
        bb.SealBlock(entryBlk);
    }

    // Pre-build predecessor counts and backward scalar slot liveness per block.
    std::unordered_map<BlockId, std::size_t> expectedPreds;
    std::vector<std::vector<BlockId>> bcSuccs(leaderInsts.size());
    std::vector<std::unordered_set<short>> bcUse(leaderInsts.size());
    std::vector<std::unordered_set<short>> bcDef(leaderInsts.size());
    auto recordReadWrite = [&](std::size_t instIdx, std::vector<short>& reads, std::vector<short>& writes) {
        const auto& inst = analysis.insts[instIdx];
        const asDWORD* ip = bc + inst.wordOffset;
        switch (inst.opcode) {
        case asBC_SetV1:
        case asBC_SetV2:
        case asBC_SetV4:
        case asBC_CpyRtoV4:
        case asBC_RDR4:
            writes.push_back(ReadBcSWordArg0(ip));
            break;
        case asBC_CpyVtoV4:
            writes.push_back(ReadBcSWordArg0(ip));
            reads.push_back(ReadBcSWordArg1(ip));
            break;
        case asBC_CpyVtoR4:
        case asBC_WRTV4:
        case asBC_PshV4:
        case asBC_PshVPtr:
        case asBC_ChkNullV:
        case asBC_CMPIi:
        case asBC_CMPIu:
        case asBC_CMPIf:
            reads.push_back(ReadBcSWordArg0(ip));
            break;
        case asBC_LoadThisR:
            reads.push_back(0);
            break;
        case asBC_LoadRObjR:
            reads.push_back(ReadBcSWordArg0(ip));
            break;
        case asBC_FREE:
            reads.push_back(ReadBcSWordArg0(ip));
            writes.push_back(ReadBcSWordArg0(ip));
            break;
        case asBC_IncVi:
        case asBC_DecVi:
        case asBC_NEGi:
        case asBC_NEGf:
        case asBC_BNOT:
        case asBC_NOT:
        case asBC_sbTOi:
        case asBC_swTOi:
        case asBC_ubTOi:
        case asBC_uwTOi:
        case asBC_iTOb:
        case asBC_iTOw:
            reads.push_back(ReadBcSWordArg0(ip));
            writes.push_back(ReadBcSWordArg0(ip));
            break;
        case asBC_ADDi:
        case asBC_SUBi:
        case asBC_MULi:
        case asBC_DIVi:
        case asBC_MODi:
        case asBC_DIVu:
        case asBC_MODu:
        case asBC_BAND:
        case asBC_BOR:
        case asBC_BXOR:
        case asBC_BSLL:
        case asBC_BSRL:
        case asBC_BSRA:
        case asBC_ADDf:
        case asBC_SUBf:
        case asBC_MULf:
        case asBC_DIVf:
            writes.push_back(ReadBcSWordArg0(ip));
            reads.push_back(ReadBcSWordArg1(ip));
            reads.push_back(ReadBcSWordArg2(ip));
            break;
        case asBC_ADDIi:
        case asBC_SUBIi:
        case asBC_MULIi:
        case asBC_ADDIf:
        case asBC_SUBIf:
        case asBC_MULIf:
            writes.push_back(ReadBcSWordArg0(ip));
            reads.push_back(ReadBcSWordArg1(ip));
            break;
        case asBC_CMPi:
        case asBC_CMPu:
        case asBC_CMPf:
        case asBC_CmpPtr:
            reads.push_back(ReadBcSWordArg0(ip));
            reads.push_back(ReadBcSWordArg1(ip));
            break;
        default:
            break;
        }
    };
    std::unordered_map<BlockId, std::size_t> blockToBcBi;
    for (std::size_t bi = 0; bi < leaderInsts.size(); ++bi) {
        const std::size_t start = leaderInsts[bi];
        const std::size_t end = (bi + 1 < leaderInsts.size()) ? leaderInsts[bi + 1] : analysis.insts.size();
        const BlockId bid = codeBlocks[bi];
        blockToBcBi[bid] = bi;
        if (multiOsr && targetOsrArg.count(bid) != 0) {
            expectedPreds[bid] += 1;
        }
        bool terminated = false;
        std::size_t termIdx = end;
        for (std::size_t i = start; i < end; ++i) {
            const auto& inst = analysis.insts[i];
            if (inst.opcode == asBC_RET) {
                terminated = true;
                termIdx = i + 1;
                break;
            }
            if (ssa_fe_detail::IsBranchOp(inst.opcode)) {
                const int rel = ReadBcIntArg(bc + inst.wordOffset, 1);
                const std::int64_t tw = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
                auto tit = analysis.wordOffsetToInst.find(static_cast<std::size_t>(tw));
                if (tit == analysis.wordOffsetToInst.end()) {
                    return false;
                }
                auto bit = instToBlock.find(tit->second);
                if (bit == instToBlock.end()) {
                    return false;
                }
                expectedPreds[bit->second] += 1;
                bcSuccs[bi].push_back(bit->second);
                if (inst.opcode == asBC_JMP) {
                    terminated = true;
                    termIdx = i + 1;
                    break;
                }
            }
        }
        if (!terminated && bi + 1 < leaderInsts.size()) {
            expectedPreds[codeBlocks[bi + 1]] += 1;
            bcSuccs[bi].push_back(codeBlocks[bi + 1]);
        }
        std::vector<short> reads;
        std::vector<short> writes;
        for (std::size_t i = start; i < termIdx; ++i) {
            reads.clear();
            writes.clear();
            recordReadWrite(i, reads, writes);
            for (short r : reads) {
                if (bcDef[bi].count(r) == 0) {
                    bcUse[bi].insert(r);
                }
            }
            for (short w : writes) {
                bcDef[bi].insert(w);
            }
        }
    }
    std::vector<std::unordered_set<short>> liveIn(leaderInsts.size());
    std::vector<std::unordered_set<short>> liveOut(leaderInsts.size());
    bool liveChanged = true;
    while (liveChanged) {
        liveChanged = false;
        for (std::size_t bi = leaderInsts.size(); bi-- > 0;) {
            std::unordered_set<short> newOut;
            for (BlockId sb : bcSuccs[bi]) {
                auto sit = blockToBcBi.find(sb);
                if (sit != blockToBcBi.end()) {
                    newOut.insert(liveIn[sit->second].begin(), liveIn[sit->second].end());
                }
            }
            std::unordered_set<short> newIn = bcUse[bi];
            for (short s : newOut) {
                if (bcDef[bi].count(s) == 0) {
                    newIn.insert(s);
                }
            }
            if (newOut != liveOut[bi] || newIn != liveIn[bi]) {
                liveOut[bi] = std::move(newOut);
                liveIn[bi] = std::move(newIn);
                liveChanged = true;
            }
        }
    }

    // Lower each bytecode basic block.
    for (std::size_t bi = 0; bi < leaderInsts.size(); ++bi) {
        const std::size_t start = leaderInsts[bi];
        const std::size_t end = (bi + 1 < leaderInsts.size()) ? leaderInsts[bi + 1] : analysis.insts.size();
        const BlockId curBlk = codeBlocks[bi];
        std::vector<std::unordered_set<short>> liveBefore(end - start);
        {
            std::unordered_set<short> curLive = liveOut[bi];
            std::vector<short> reads;
            std::vector<short> writes;
            for (std::size_t i = end; i-- > start;) {
                reads.clear();
                writes.clear();
                recordReadWrite(i, reads, writes);
                for (short w : writes) {
                    curLive.erase(w);
                }
                for (short r : reads) {
                    curLive.insert(r);
                }
                liveBefore[i - start] = curLive;
            }
        }

        auto snapshotFrameState = [&](const asDWORD* ip, std::size_t instIdx) -> FrameState {
            FrameState fs;
            fs.bcIp = ip;
            const auto& liveSet = liveBefore[instIdx - start];
            for (short s : outFn.trackedSlots) {
                const IrType st = outFn.slotTypes[s];
                // Keep all pointer slots unconditionally for VM unwind/FREE safety; prune dead scalars only.
                if (st != IrType::Ptr && liveSet.count(s) == 0) {
                    continue;
                }
                auto bit = bb.currentDef.find(curBlk);
                if (bit != bb.currentDef.end()) {
                    auto sit = bit->second.find(s);
                    if (sit != bit->second.end()) {
                        fs.liveSlots.push_back({s, sit->second});
                        continue;
                    }
                }
                // Only include defs already visible in sealed preds to avoid speculative phis.
                if (bb.sealed.count(curBlk) != 0) {
                    fs.liveSlots.push_back({s, bb.ReadVar(s, curBlk, st)});
                }
            }
            return fs;
        };

        auto emitConstI32 = [&](std::int32_t v) -> ValueId {
            IrInst c;
            c.op = IrOp::ConstI32;
            c.type = IrType::I32;
            c.imm = v;
            return bb.EmitInst(curBlk, std::move(c));
        };
        auto emitConstF32 = [&](asDWORD bits) -> ValueId {
            IrInst c;
            c.op = IrOp::ConstF32;
            c.type = IrType::F32;
            c.imm = static_cast<std::int64_t>(bits);
            return bb.EmitInst(curBlk, std::move(c));
        };
        auto emitConstPtr = [&](asPWORD p) -> ValueId {
            IrInst c;
            c.op = IrOp::ConstPtr;
            c.type = IrType::Ptr;
            c.imm = static_cast<std::int64_t>(p);
            return bb.EmitInst(curBlk, std::move(c));
        };
        auto emitNullCheck = [&](ValueId ptr, const asDWORD* ip, std::size_t instIdx) -> ValueId {
            IrInst nc;
            nc.op = IrOp::NullCheck;
            nc.type = IrType::Ptr;
            nc.args = {ptr};
            nc.hasFrameState = true;
            nc.frameState = snapshotFrameState(ip, instIdx);
            return bb.EmitInst(curBlk, std::move(nc));
        };
        auto readSlotTyped = [&](short slot, IrType wantType) -> ValueId {
            const IrType slotType = outFn.slotTypes[slot];
            ValueId v = bb.ReadVar(slot, curBlk, slotType);
            if (slotType == wantType) {
                return v;
            }
            if (slotType == IrType::I32 && wantType == IrType::F32) {
                IrInst bcInst;
                bcInst.op = IrOp::BitcastI32ToF32;
                bcInst.type = IrType::F32;
                bcInst.args = {v};
                return bb.EmitInst(curBlk, std::move(bcInst));
            }
            if (slotType == IrType::F32 && wantType == IrType::I32) {
                IrInst bcInst;
                bcInst.op = IrOp::BitcastF32ToI32;
                bcInst.type = IrType::I32;
                bcInst.args = {v};
                return bb.EmitInst(curBlk, std::move(bcInst));
            }
            return v;
        };
        auto writeSlotTyped = [&](short slot, ValueId val, IrType valType) -> bool {
            const IrType slotType = outFn.slotTypes[slot];
            if (slotType == valType) {
                bb.WriteVar(slot, curBlk, val);
                return true;
            }
            if (valType == IrType::F32 && slotType == IrType::I32) {
                IrInst bcInst;
                bcInst.op = IrOp::BitcastF32ToI32;
                bcInst.type = IrType::I32;
                bcInst.args = {val};
                bb.WriteVar(slot, curBlk, bb.EmitInst(curBlk, std::move(bcInst)));
                return true;
            }
            if (valType == IrType::I32 && slotType == IrType::F32) {
                IrInst bcInst;
                bcInst.op = IrOp::BitcastI32ToF32;
                bcInst.type = IrType::F32;
                bcInst.args = {val};
                bb.WriteVar(slot, curBlk, bb.EmitInst(curBlk, std::move(bcInst)));
                return true;
            }
            return false;
        };

        std::vector<ssa_fe_detail::VirtualStackItem> vStack;
        ssa_fe_detail::PendingFieldRef pendingRef;
        ValueId vreg = kInvalidValue;
        IrType vregType = IrType::Void;
        bool cmpPending = false;
        IrOp cmpKind = IrOp::Cmp3WayI32;
        ValueId cmpLhs = kInvalidValue;
        ValueId cmpRhs = kInvalidValue;
        bool terminated = false;

        auto makePred = [&](IrOp kind, asEBCInstr branchOrTest) -> IrCmpPred {
            const bool isEq = (branchOrTest == asBC_JZ || branchOrTest == asBC_JLowZ || branchOrTest == asBC_TZ);
            const bool isNe = (branchOrTest == asBC_JNZ || branchOrTest == asBC_JLowNZ || branchOrTest == asBC_TNZ);
            const bool isLt = (branchOrTest == asBC_JS || branchOrTest == asBC_TS);
            const bool isGe = (branchOrTest == asBC_JNS || branchOrTest == asBC_TNS);
            const bool isGt = (branchOrTest == asBC_JP || branchOrTest == asBC_TP);
            if (kind == IrOp::Cmp3WayF32) {
                if (isEq) {
                    return IrCmpPred::Feq;
                }
                if (isNe) {
                    return IrCmpPred::Fne;
                }
                if (isLt) {
                    return IrCmpPred::Flt;
                }
                if (isGe) {
                    return IrCmpPred::Fge;
                }
                if (isGt) {
                    return IrCmpPred::Fgt;
                }
                return IrCmpPred::Fle;
            }
            if (kind == IrOp::Cmp3WayU32) {
                if (isEq) {
                    return IrCmpPred::Eq;
                }
                if (isNe) {
                    return IrCmpPred::Ne;
                }
                if (isLt) {
                    return IrCmpPred::Ult;
                }
                if (isGe) {
                    return IrCmpPred::Uge;
                }
                if (isGt) {
                    return IrCmpPred::Ugt;
                }
                return IrCmpPred::Ule;
            }
            if (isEq) {
                return IrCmpPred::Eq;
            }
            if (isNe) {
                return IrCmpPred::Ne;
            }
            if (isLt) {
                return IrCmpPred::Slt;
            }
            if (isGe) {
                return IrCmpPred::Sge;
            }
            if (isGt) {
                return IrCmpPred::Sgt;
            }
            return IrCmpPred::Sle;
        };

        auto emitBranchCondValue = [&](asEBCInstr op) -> ValueId {
            if (cmpPending) {
                IrInst c;
                c.op = IrOp::Cmp;
                c.type = IrType::I32;
                c.pred = makePred(cmpKind, op);
                c.args = {cmpLhs, cmpRhs};
                cmpPending = false;
                return bb.EmitInst(curBlk, std::move(c));
            }
            if (vreg == kInvalidValue) {
                return kInvalidValue;
            }
            ValueId rhs = emitConstI32(0);
            IrInst c;
            c.op = IrOp::Cmp;
            c.type = IrType::I32;
            c.pred = makePred(IrOp::Cmp3WayI32, op);
            c.args = {vreg, rhs};
            return bb.EmitInst(curBlk, std::move(c));
        };

        for (std::size_t i = start; i < end; ++i) {
            const auto& inst = analysis.insts[i];
            const asDWORD* ip = bc + inst.wordOffset;
            if (inst.isBackedge && !config.ignoreSuspend && config.backedgeSuspendPoll) {
                IrInst sp;
                sp.op = IrOp::SuspendPoll;
                sp.type = IrType::Void;
                sp.imm = static_cast<std::int64_t>(config.backedgePollStride);
                sp.hasFrameState = true;
                sp.frameState = snapshotFrameState(ip, i);
                bb.EmitInst(curBlk, std::move(sp));
            }
            switch (inst.opcode) {
            case asBC_JitEntry:
            case asBC_LABEL:
            case asBC_Block:
            case asBC_ObjInfo:
            case asBC_VarDecl:
            case asBC_LINE:
            case asBC_SUSPEND:
                if (!config.ignoreSuspend && !config.backedgeSuspendPoll) {
                    return false;
                }
                break;
            case asBC_ClrHi:
                break;
            case asBC_SetV1:
                bb.WriteVar(ReadBcSWordArg0(ip), curBlk,
                            emitConstI32(static_cast<std::int32_t>(ReadBcDWordArg(ip, 1) & 0xFFu)));
                break;
            case asBC_SetV2:
                bb.WriteVar(ReadBcSWordArg0(ip), curBlk,
                            emitConstI32(static_cast<std::int32_t>(ReadBcDWordArg(ip, 1) & 0xFFFFu)));
                break;
            case asBC_SetV4: {
                const short dst = ReadBcSWordArg0(ip);
                const IrType ty = outFn.slotTypes[dst];
                const asDWORD bits = ReadBcDWordArg(ip, 1);
                bb.WriteVar(dst, curBlk, ty == IrType::F32 ? emitConstF32(bits) : emitConstI32(static_cast<int>(bits)));
                break;
            }
            case asBC_CpyVtoV4: {
                const short d = ReadBcSWordArg0(ip);
                const short s = ReadBcSWordArg1(ip);
                const IrType st = outFn.slotTypes[s];
                if (!writeSlotTyped(d, bb.ReadVar(s, curBlk, st), st)) {
                    return false;
                }
                break;
            }
            case asBC_CpyVtoR4: {
                const short s = ReadBcSWordArg0(ip);
                vregType = outFn.slotTypes[s];
                vreg = bb.ReadVar(s, curBlk, vregType);
                cmpPending = false;
                pendingRef.valid = false;
                break;
            }
            case asBC_CpyRtoV4: {
                const short d = ReadBcSWordArg0(ip);
                if (cmpPending) {
                    IrInst c;
                    c.op = cmpKind;
                    c.type = IrType::I32;
                    c.args = {cmpLhs, cmpRhs};
                    vreg = bb.EmitInst(curBlk, std::move(c));
                    vregType = IrType::I32;
                    cmpPending = false;
                }
                if (vreg == kInvalidValue || !writeSlotTyped(d, vreg, vregType)) {
                    return false;
                }
                break;
            }
            case asBC_IncVi:
            case asBC_DecVi: {
                const short s = ReadBcSWordArg0(ip);
                ValueId cur = readSlotTyped(s, IrType::I32);
                ValueId one = emitConstI32(1);
                IrInst op;
                op.op = (inst.opcode == asBC_IncVi) ? IrOp::AddI32 : IrOp::SubI32;
                op.type = IrType::I32;
                op.args = {cur, one};
                writeSlotTyped(s, bb.EmitInst(curBlk, std::move(op)), IrType::I32);
                break;
            }
            case asBC_NEGi:
            case asBC_BNOT:
            case asBC_sbTOi:
            case asBC_swTOi:
            case asBC_ubTOi:
            case asBC_uwTOi:
            case asBC_iTOb:
            case asBC_iTOw: {
                const short s = ReadBcSWordArg0(ip);
                IrInst op;
                op.type = IrType::I32;
                if (inst.opcode == asBC_NEGi) {
                    op.op = IrOp::NegI32;
                } else if (inst.opcode == asBC_BNOT) {
                    op.op = IrOp::NotI32;
                } else if (inst.opcode == asBC_sbTOi) {
                    op.op = IrOp::Sext8;
                } else if (inst.opcode == asBC_swTOi) {
                    op.op = IrOp::Sext16;
                } else if (inst.opcode == asBC_ubTOi || inst.opcode == asBC_iTOb) {
                    op.op = IrOp::Zext8;
                } else {
                    op.op = IrOp::Zext16;
                }
                op.args = {readSlotTyped(s, IrType::I32)};
                writeSlotTyped(s, bb.EmitInst(curBlk, std::move(op)), IrType::I32);
                break;
            }
            case asBC_NOT: {
                const short s = ReadBcSWordArg0(ip);
                ValueId z = emitConstI32(0);
                IrInst op;
                op.op = IrOp::Cmp;
                op.type = IrType::I32;
                op.pred = IrCmpPred::Eq;
                op.args = {readSlotTyped(s, IrType::I32), z};
                writeSlotTyped(s, bb.EmitInst(curBlk, std::move(op)), IrType::I32);
                break;
            }
            case asBC_NEGf: {
                const short s = ReadBcSWordArg0(ip);
                IrInst op;
                op.op = IrOp::NegF32;
                op.type = IrType::F32;
                op.args = {readSlotTyped(s, IrType::F32)};
                writeSlotTyped(s, bb.EmitInst(curBlk, std::move(op)), IrType::F32);
                break;
            }
            case asBC_ADDi:
            case asBC_SUBi:
            case asBC_MULi:
            case asBC_DIVi:
            case asBC_MODi:
            case asBC_DIVu:
            case asBC_MODu:
            case asBC_BAND:
            case asBC_BOR:
            case asBC_BXOR:
            case asBC_BSLL:
            case asBC_BSRL:
            case asBC_BSRA: {
                const short d = ReadBcSWordArg0(ip);
                const short l = ReadBcSWordArg1(ip);
                const short r = ReadBcSWordArg2(ip);
                IrInst op;
                op.type = IrType::I32;
                switch (inst.opcode) {
                case asBC_ADDi:
                    op.op = IrOp::AddI32;
                    break;
                case asBC_SUBi:
                    op.op = IrOp::SubI32;
                    break;
                case asBC_MULi:
                    op.op = IrOp::MulI32;
                    break;
                case asBC_DIVi:
                    op.op = IrOp::DivI32;
                    break;
                case asBC_MODi:
                    op.op = IrOp::ModI32;
                    break;
                case asBC_DIVu:
                    op.op = IrOp::DivU32;
                    break;
                case asBC_MODu:
                    op.op = IrOp::ModU32;
                    break;
                case asBC_BAND:
                    op.op = IrOp::AndI32;
                    break;
                case asBC_BOR:
                    op.op = IrOp::OrI32;
                    break;
                case asBC_BXOR:
                    op.op = IrOp::XorI32;
                    break;
                case asBC_BSLL:
                    op.op = IrOp::ShlI32;
                    break;
                case asBC_BSRL:
                    op.op = IrOp::ShrI32;
                    break;
                default:
                    op.op = IrOp::SarI32;
                    break;
                }
                op.args = {readSlotTyped(l, IrType::I32), readSlotTyped(r, IrType::I32)};
                if (IsTrappingOp(op.op)) {
                    op.hasFrameState = true;
                    op.frameState = snapshotFrameState(ip, i);
                }
                writeSlotTyped(d, bb.EmitInst(curBlk, std::move(op)), IrType::I32);
                break;
            }
            case asBC_ADDIi:
            case asBC_SUBIi:
            case asBC_MULIi: {
                const short d = ReadBcSWordArg0(ip);
                const short l = ReadBcSWordArg1(ip);
                ValueId rv = emitConstI32(ReadBcIntArg(ip, 2));
                IrInst op;
                op.type = IrType::I32;
                op.op = (inst.opcode == asBC_ADDIi) ? IrOp::AddI32
                                                    : (inst.opcode == asBC_SUBIi ? IrOp::SubI32 : IrOp::MulI32);
                op.args = {readSlotTyped(l, IrType::I32), rv};
                writeSlotTyped(d, bb.EmitInst(curBlk, std::move(op)), IrType::I32);
                break;
            }
            case asBC_ADDf:
            case asBC_SUBf:
            case asBC_MULf:
            case asBC_DIVf: {
                const short d = ReadBcSWordArg0(ip);
                const short l = ReadBcSWordArg1(ip);
                const short r = ReadBcSWordArg2(ip);
                IrInst op;
                op.type = IrType::F32;
                op.op = (inst.opcode == asBC_ADDf)
                            ? IrOp::AddF32
                            : (inst.opcode == asBC_SUBf ? IrOp::SubF32
                                                        : (inst.opcode == asBC_MULf ? IrOp::MulF32 : IrOp::DivF32));
                op.args = {readSlotTyped(l, IrType::F32), readSlotTyped(r, IrType::F32)};
                writeSlotTyped(d, bb.EmitInst(curBlk, std::move(op)), IrType::F32);
                break;
            }
            case asBC_ADDIf:
            case asBC_SUBIf:
            case asBC_MULIf: {
                const short d = ReadBcSWordArg0(ip);
                const short l = ReadBcSWordArg1(ip);
                ValueId rv = emitConstF32(ReadBcDWordArg(ip, 2));
                IrInst op;
                op.type = IrType::F32;
                op.op = (inst.opcode == asBC_ADDIf) ? IrOp::AddF32
                                                    : (inst.opcode == asBC_SUBIf ? IrOp::SubF32 : IrOp::MulF32);
                op.args = {readSlotTyped(l, IrType::F32), rv};
                writeSlotTyped(d, bb.EmitInst(curBlk, std::move(op)), IrType::F32);
                break;
            }
            case asBC_CMPi:
            case asBC_CMPIi:
            case asBC_CMPu:
            case asBC_CMPIu: {
                const bool isU = (inst.opcode == asBC_CMPu || inst.opcode == asBC_CMPIu);
                const bool isImm = (inst.opcode == asBC_CMPIi || inst.opcode == asBC_CMPIu);
                cmpLhs = readSlotTyped(ReadBcSWordArg0(ip), IrType::I32);
                cmpRhs = isImm ? emitConstI32(ReadBcIntArg(ip, 1)) : readSlotTyped(ReadBcSWordArg1(ip), IrType::I32);
                cmpKind = isU ? IrOp::Cmp3WayU32 : IrOp::Cmp3WayI32;
                cmpPending = true;
                pendingRef.valid = false;
                break;
            }
            case asBC_CMPf:
            case asBC_CMPIf: {
                cmpLhs = readSlotTyped(ReadBcSWordArg0(ip), IrType::F32);
                cmpRhs = (inst.opcode == asBC_CMPIf) ? emitConstF32(ReadBcDWordArg(ip, 1))
                                                     : readSlotTyped(ReadBcSWordArg1(ip), IrType::F32);
                cmpKind = IrOp::Cmp3WayF32;
                cmpPending = true;
                pendingRef.valid = false;
                break;
            }
            case asBC_CmpPtr: {
                cmpLhs = bb.ReadVar(ReadBcSWordArg0(ip), curBlk, IrType::Ptr);
                cmpRhs = bb.ReadVar(ReadBcSWordArg1(ip), curBlk, IrType::Ptr);
                cmpKind = IrOp::Cmp3WayU32;
                cmpPending = true;
                pendingRef.valid = false;
                break;
            }
            case asBC_TZ:
            case asBC_TNZ:
            case asBC_TS:
            case asBC_TNS:
            case asBC_TP:
            case asBC_TNP: {
                ValueId b = emitBranchCondValue(inst.opcode);
                if (b == kInvalidValue) {
                    return false;
                }
                vreg = b;
                vregType = IrType::I32;
                break;
            }
            case asBC_ChkNullV: {
                ValueId p = bb.ReadVar(ReadBcSWordArg0(ip), curBlk, IrType::Ptr);
                emitNullCheck(p, ip, i);
                break;
            }
            case asBC_LoadThisR: {
                ValueId p = emitNullCheck(bb.ReadVar(0, curBlk, IrType::Ptr), ip, i);
                pendingRef = ssa_fe_detail::PendingFieldRef{};
                pendingRef.valid = true;
                pendingRef.basePtr = p;
                pendingRef.offset = static_cast<std::int32_t>(ReadBcSWordArg0(ip));
                pendingRef.bcIp = ip;
                cmpPending = false;
                break;
            }
            case asBC_FREE: {
                const short varOff = ReadBcSWordArg0(ip);
                const asPWORD objTypePtr = ReadBcPtrArg(ip, 1);
                IrInst fr;
                fr.op = IrOp::FreeSlot;
                fr.type = IrType::Void;
                fr.args = {bb.ReadVar(varOff, curBlk, IrType::Ptr)};
                fr.imm = varOff;
                fr.ptrImm = objTypePtr;
                fr.hasFrameState = true;
                fr.frameState = snapshotFrameState(ip, i);
                bb.EmitInst(curBlk, std::move(fr));
                bb.WriteVar(varOff, curBlk, emitConstPtr(0));
                break;
            }
            case asBC_LoadRObjR: {
                ValueId p = emitNullCheck(bb.ReadVar(ReadBcSWordArg0(ip), curBlk, IrType::Ptr), ip, i);
                pendingRef = ssa_fe_detail::PendingFieldRef{};
                pendingRef.valid = true;
                pendingRef.basePtr = p;
                pendingRef.offset = static_cast<std::int32_t>(ReadBcSWordArg1(ip));
                pendingRef.bcIp = ip;
                cmpPending = false;
                break;
            }
            case asBC_PshVPtr: {
                const short s = ReadBcSWordArg0(ip);
                // Fuse PshVPtr + ADDSi* + PopRPtr directly into pendingRef.
                std::size_t scan = i + 1;
                std::int64_t totalOff = 0;
                std::size_t addSiCount = 0;
                while (scan < end && analysis.insts[scan].opcode == asBC_ADDSi) {
                    const std::int32_t off =
                        static_cast<std::int32_t>(ReadBcSWordArg0(bc + analysis.insts[scan].wordOffset));
                    if (off < 0 || totalOff + off > INT32_MAX) {
                        return false;
                    }
                    totalOff += off;
                    ++addSiCount;
                    ++scan;
                }
                if (addSiCount >= 1 && scan < end && analysis.insts[scan].opcode == asBC_PopRPtr) {
                    ValueId p = emitNullCheck(bb.ReadVar(s, curBlk, IrType::Ptr), ip, i);
                    pendingRef = ssa_fe_detail::PendingFieldRef{};
                    pendingRef.valid = true;
                    pendingRef.basePtr = p;
                    pendingRef.offset = static_cast<std::int32_t>(totalOff);
                    pendingRef.bcIp = ip;
                    cmpPending = false;
                    i = scan;
                    break;
                }
                vStack.push_back({ssa_fe_detail::VirtualStackItem::Kind::PtrSlot, s, kInvalidValue});
                break;
            }
            case asBC_PshV4: {
                const short s = ReadBcSWordArg0(ip);
                const IrType ty = outFn.slotTypes[s];
                vStack.push_back({ty == IrType::F32 ? ssa_fe_detail::VirtualStackItem::Kind::ValF32
                                                    : ssa_fe_detail::VirtualStackItem::Kind::ValI32,
                                  s, bb.ReadVar(s, curBlk, ty)});
                break;
            }
            case asBC_PshC4:
                vStack.push_back({ssa_fe_detail::VirtualStackItem::Kind::ValI32, 0,
                                  emitConstI32(static_cast<int>(ReadBcDWordArg(ip, 1)))});
                break;
            case asBC_PopPtr:
                if (!vStack.empty()) {
                    vStack.pop_back();
                }
                break;
            case asBC_CALLSYS:
            case asBC_Thiscall1: {
                const auto ac = ssa_fe_detail::ClassifyArrayCall(engine, config, ReadBcDWordArg(ip, 1));
                if (ac.isLength && vStack.size() >= 1 &&
                    vStack.back().kind == ssa_fe_detail::VirtualStackItem::Kind::PtrSlot) {
                    const short arrSlot = vStack.back().slot;
                    vStack.pop_back();
                    ValueId arrPtr = emitNullCheck(bb.ReadVar(arrSlot, curBlk, IrType::Ptr), ip, i);
                    IrInst ldLen;
                    ldLen.op = IrOp::ArrayLenLoad;
                    ldLen.type = IrType::I32;
                    ldLen.args = {arrPtr};
                    vreg = bb.EmitInst(curBlk, std::move(ldLen));
                    vregType = IrType::I32;
                    cmpPending = false;
                    pendingRef.valid = false;
                    break;
                }
                if (ac.isOpIndex && vStack.size() >= 2 &&
                    vStack.back().kind == ssa_fe_detail::VirtualStackItem::Kind::PtrSlot &&
                    vStack[vStack.size() - 2].kind == ssa_fe_detail::VirtualStackItem::Kind::ValI32) {
                    const short arrSlot = vStack.back().slot;
                    const ValueId idxVal = vStack[vStack.size() - 2].val;
                    vStack.resize(vStack.size() - 2);
                    ValueId arrPtr = emitNullCheck(bb.ReadVar(arrSlot, curBlk, IrType::Ptr), ip, i);
                    IrInst ldData;
                    ldData.op = IrOp::ArrayDataLoad;
                    ldData.type = IrType::Ptr;
                    ldData.args = {arrPtr};
                    const ValueId dataPtr = bb.EmitInst(curBlk, std::move(ldData));
                    IrInst ldLen;
                    ldLen.op = IrOp::ArrayLenLoad;
                    ldLen.type = IrType::I32;
                    ldLen.args = {arrPtr};
                    const ValueId lenVal = bb.EmitInst(curBlk, std::move(ldLen));
                    IrInst bcInst;
                    bcInst.op = IrOp::BoundsCheck;
                    bcInst.type = IrType::Void;
                    bcInst.args = {idxVal, lenVal};
                    bcInst.hasFrameState = true;
                    bcInst.frameState = snapshotFrameState(ip, i);
                    bb.EmitInst(curBlk, std::move(bcInst));
                    pendingRef = ssa_fe_detail::PendingFieldRef{};
                    pendingRef.valid = true;
                    pendingRef.isArrayElem = true;
                    pendingRef.arrData = dataPtr;
                    pendingRef.arrLen = lenVal;
                    pendingRef.arrIdx = idxVal;
                    pendingRef.arrIsFloat = ac.isFloat;
                    pendingRef.bcIp = ip;
                    cmpPending = false;
                    break;
                }
                return false;
            }
            case asBC_RDR4: {
                if (!pendingRef.valid) {
                    return false;
                }
                const short dst = ReadBcSWordArg0(ip);
                const IrType ty =
                    pendingRef.isArrayElem ? (pendingRef.arrIsFloat ? IrType::F32 : IrType::I32) : outFn.slotTypes[dst];
                IrInst ld;
                ld.type = ty;
                if (pendingRef.isArrayElem) {
                    ld.op = IrOp::LoadElem32;
                    ld.args = {pendingRef.arrData, pendingRef.arrIdx};
                    ld.aux = 4u;
                } else {
                    ld.op = IrOp::LoadField32;
                    ld.args = {pendingRef.basePtr};
                    ld.aux = static_cast<std::uint32_t>(pendingRef.offset);
                }
                if (!writeSlotTyped(dst, bb.EmitInst(curBlk, std::move(ld)), ty)) {
                    return false;
                }
                break;
            }
            case asBC_WRTV4: {
                if (!pendingRef.valid) {
                    return false;
                }
                const short src = ReadBcSWordArg0(ip);
                const IrType ty =
                    pendingRef.isArrayElem ? (pendingRef.arrIsFloat ? IrType::F32 : IrType::I32) : outFn.slotTypes[src];
                ValueId val = readSlotTyped(src, ty);
                IrInst st;
                st.type = IrType::Void;
                if (pendingRef.isArrayElem) {
                    st.op = IrOp::StoreElem32;
                    st.args = {pendingRef.arrData, pendingRef.arrIdx, val};
                    st.aux = 4u;
                } else {
                    st.op = IrOp::StoreField32;
                    st.args = {pendingRef.basePtr, val};
                    st.aux = static_cast<std::uint32_t>(pendingRef.offset);
                }
                bb.EmitInst(curBlk, std::move(st));
                break;
            }
            case asBC_INCi:
            case asBC_DECi: {
                if (!pendingRef.valid) {
                    return false;
                }
                IrInst ld;
                ld.type = IrType::I32;
                if (pendingRef.isArrayElem) {
                    ld.op = IrOp::LoadElem32;
                    ld.args = {pendingRef.arrData, pendingRef.arrIdx};
                    ld.aux = 4u;
                } else {
                    ld.op = IrOp::LoadField32;
                    ld.args = {pendingRef.basePtr};
                    ld.aux = static_cast<std::uint32_t>(pendingRef.offset);
                }
                const ValueId oldVal = bb.EmitInst(curBlk, std::move(ld));
                const ValueId one = emitConstI32(1);
                IrInst add;
                add.op = (inst.opcode == asBC_INCi) ? IrOp::AddI32 : IrOp::SubI32;
                add.type = IrType::I32;
                add.args = {oldVal, one};
                const ValueId newVal = bb.EmitInst(curBlk, std::move(add));
                IrInst st;
                st.type = IrType::Void;
                if (pendingRef.isArrayElem) {
                    st.op = IrOp::StoreElem32;
                    st.args = {pendingRef.arrData, pendingRef.arrIdx, newVal};
                    st.aux = 4u;
                } else {
                    st.op = IrOp::StoreField32;
                    st.args = {pendingRef.basePtr, newVal};
                    st.aux = static_cast<std::uint32_t>(pendingRef.offset);
                }
                bb.EmitInst(curBlk, std::move(st));
                break;
            }
            case asBC_JMP: {
                const int rel = ReadBcIntArg(ip, 1);
                const std::int64_t tw = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
                const BlockId tgt = instToBlock[analysis.wordOffsetToInst.at(static_cast<std::size_t>(tw))];
                IrInst jmp;
                jmp.op = IrOp::Jump;
                jmp.type = IrType::Void;
                bb.EmitInst(curBlk, std::move(jmp));
                bb.AddEdge(curBlk, tgt);
                if (outFn.blocks[tgt].preds.size() == expectedPreds[tgt]) {
                    bb.SealBlock(tgt);
                }
                terminated = true;
                break;
            }
            case asBC_JZ:
            case asBC_JNZ:
            case asBC_JS:
            case asBC_JNS:
            case asBC_JP:
            case asBC_JNP:
            case asBC_JLowZ:
            case asBC_JLowNZ: {
                const int rel = ReadBcIntArg(ip, 1);
                const std::int64_t tw = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
                const BlockId trueTgt = instToBlock[analysis.wordOffsetToInst.at(static_cast<std::size_t>(tw))];
                const BlockId falseTgt = (bi + 1 < leaderInsts.size()) ? codeBlocks[bi + 1] : kInvalidBlock;
                if (falseTgt == kInvalidBlock) {
                    return false;
                }
                ValueId cond = emitBranchCondValue(inst.opcode);
                if (cond == kInvalidValue) {
                    return false;
                }
                IrInst br;
                br.op = IrOp::BranchCond;
                br.type = IrType::Void;
                br.args = {cond};
                bb.EmitInst(curBlk, std::move(br));
                bb.AddEdge(curBlk, trueTgt);
                bb.AddEdge(curBlk, falseTgt);
                if (outFn.blocks[trueTgt].preds.size() == expectedPreds[trueTgt]) {
                    bb.SealBlock(trueTgt);
                }
                if (outFn.blocks[falseTgt].preds.size() == expectedPreds[falseTgt]) {
                    bb.SealBlock(falseTgt);
                }
                terminated = true;
                break;
            }
            case asBC_RET: {
                IrInst ret;
                ret.op = IrOp::Return;
                ret.type = IrType::Void;
                if (!outFn.isVoidReturn) {
                    if (cmpPending) {
                        IrInst c;
                        c.op = cmpKind;
                        c.type = IrType::I32;
                        c.args = {cmpLhs, cmpRhs};
                        vreg = bb.EmitInst(curBlk, std::move(c));
                        vregType = IrType::I32;
                        cmpPending = false;
                    }
                    if (vreg == kInvalidValue) {
                        return false;
                    }
                    ret.args = {vreg};
                }
                bb.EmitInst(curBlk, std::move(ret));
                terminated = true;
                break;
            }
            default:
                return false;
            }
            if (terminated) {
                break;
            }
        }
        if (!terminated) {
            if (bi + 1 < leaderInsts.size()) {
                const BlockId nextBlk = codeBlocks[bi + 1];
                IrInst jmp;
                jmp.op = IrOp::Jump;
                jmp.type = IrType::Void;
                bb.EmitInst(curBlk, std::move(jmp));
                bb.AddEdge(curBlk, nextBlk);
                if (outFn.blocks[nextBlk].preds.size() == expectedPreds[nextBlk]) {
                    bb.SealBlock(nextBlk);
                }
            } else {
                IrInst ret;
                ret.op = IrOp::Return;
                ret.type = IrType::Void;
                bb.EmitInst(curBlk, std::move(ret));
            }
        }
    }

    // Seal any remaining loop headers after backedges are connected.
    for (BlockId bid : codeBlocks) {
        bb.SealBlock(bid);
    }

    std::string err;
    return VerifySsaFunction(outFn, err);
}

} // namespace hl::scripting::jit::ir
