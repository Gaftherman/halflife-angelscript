#include "scripting/jit/BytecodeAnalysis.h"

#include <algorithm>
#include <unordered_set>

#include "scripting/jit/ContextLayout.h"

namespace hl::scripting::jit {

namespace jit_analysis_detail {

inline bool IsBranchOpcode(asEBCInstr op) noexcept {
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

inline bool IsCallOrAllocOpcode(asEBCInstr op) noexcept {
    switch (op) {
    case asBC_CALL:
    case asBC_CALLSYS:
    case asBC_CALLBND:
    case asBC_CALLINTF:
    case asBC_CallPtr:
    case asBC_Thiscall1:
    case asBC_ALLOC:
    case asBC_FREE:
    case asBC_REFCPY:
    case asBC_RefCpyV:
    case asBC_AllocMem:
        return true;
    default:
        return false;
    }
}

inline void RecordLocal(std::unordered_map<short, HotLocalInfo>& locals, short offset, LocalKind kind, bool addrTaken) {
    auto& info = locals[offset];
    info.offsetWords = offset;
    ++info.useCount;
    if (addrTaken) {
        info.addressTaken = true;
    }
    if (info.kind == LocalKind::Unknown) {
        info.kind = kind;
    } else if (kind != LocalKind::Unknown && info.kind != kind) {
        info.kind = LocalKind::Unknown;
    }
}

} // namespace jit_analysis_detail

bool AnalyzeBytecode(asIScriptFunction* func, const JitConfig& config, FunctionAnalysis& out) {
    out = FunctionAnalysis{};
    if (func == nullptr) {
        return false;
    }
    asUINT length = 0;
    const asDWORD* bc = func->GetByteCode(&length);
    if (bc == nullptr || length == 0) {
        return false;
    }
    out.totalWords = length;

    std::unordered_set<std::size_t> jumpTargets;
    std::size_t pos = 0;
    while (pos < length) {
        const asDWORD word = bc[pos];
        const auto op = static_cast<asEBCInstr>(word & 0xFFu);
        if (static_cast<unsigned>(op) >= static_cast<unsigned>(asBC_MAXBYTECODE)) {
            return false;
        }
        const int bcType = asBCInfo[op].type;
        const int size = asBCTypeSize[bcType];
        if (size <= 0 || pos + static_cast<std::size_t>(size) > length) {
            return false;
        }

        DecodedInst inst;
        inst.wordOffset = pos;
        inst.sizeWords = static_cast<std::uint8_t>(size);
        inst.opcode = op;

        if (op == asBC_JitEntry) {
            inst.hasJitEntry = true;
            JitEntryInfo entry;
            entry.instIndex = out.insts.size();
            entry.wordOffset = pos;
            entry.jitArg = static_cast<asPWORD>(out.jitEntries.size() + 1);
            inst.jitEntryArg = entry.jitArg;
            out.jitEntries.push_back(entry);
        }

        if (op == asBC_TryBlock) {
            out.hasTryCatch = true;
        }

        if (jit_analysis_detail::IsCallOrAllocOpcode(op)) {
            out.hasCallsOrAllocs = true;
            out.isLeaf = false;
        }

        if (jit_analysis_detail::IsBranchOpcode(op)) {
            const int rel = ReadBcIntArg(bc + pos, 1);
            const std::int64_t target = static_cast<std::int64_t>(pos) + size + rel;
            if (target >= 0 && target < static_cast<std::int64_t>(length)) {
                const auto uTarget = static_cast<std::size_t>(target);
                jumpTargets.insert(uTarget);
                if (uTarget <= pos) {
                    inst.isBackedge = true;
                    out.hasBackedges = true;
                }
            }
        } else if (op == asBC_JMPP) {
            // Mark every following JMP inside the jump table as a target.
            std::size_t tablePos = pos + size;
            while (tablePos < length) {
                const auto tblOp = static_cast<asEBCInstr>(bc[tablePos] & 0xFFu);
                if (tblOp != asBC_JMP) {
                    break;
                }
                jumpTargets.insert(tablePos);
                const int rel = ReadBcIntArg(bc + tablePos, 1);
                const std::int64_t tblTarget = static_cast<std::int64_t>(tablePos) + 2 + rel;
                if (tblTarget >= 0 && tblTarget < static_cast<std::int64_t>(length)) {
                    jumpTargets.insert(static_cast<std::size_t>(tblTarget));
                }
                tablePos += 2;
            }
        }

        switch (op) {
        case asBC_PSF:
        case asBC_PshVPtr:
        case asBC_VAR:
        case asBC_GETOBJ:
        case asBC_GETOBJREF:
        case asBC_GETREF:
        case asBC_LOADOBJ:
        case asBC_STOREOBJ:
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg0(bc + pos), LocalKind::Unknown, true);
            break;
        case asBC_SetV4:
        case asBC_PshV4:
        case asBC_CpyRtoV4:
        case asBC_CpyVtoR4:
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg0(bc + pos), LocalKind::Unknown, false);
            break;
        case asBC_IncVi:
        case asBC_DecVi:
        case asBC_CMPIi:
        case asBC_CMPIu:
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg0(bc + pos), LocalKind::Int32, false);
            break;
        case asBC_CMPIf:
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg0(bc + pos), LocalKind::Float32, false);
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
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg0(bc + pos), LocalKind::Int32, false);
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg1(bc + pos), LocalKind::Int32, false);
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg2(bc + pos), LocalKind::Int32, false);
            break;
        case asBC_ADDf:
        case asBC_SUBf:
        case asBC_MULf:
        case asBC_DIVf:
        case asBC_MODf:
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg0(bc + pos), LocalKind::Float32, false);
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg1(bc + pos), LocalKind::Float32, false);
            jit_analysis_detail::RecordLocal(out.locals, ReadBcSWordArg2(bc + pos), LocalKind::Float32, false);
            break;
        default:
            break;
        }

        out.wordOffsetToInst[pos] = out.insts.size();
        out.insts.push_back(inst);
        pos += static_cast<std::size_t>(size);
    }

    for (const std::size_t target : jumpTargets) {
        const auto it = out.wordOffsetToInst.find(target);
        if (it != out.wordOffsetToInst.end()) {
            out.insts[it->second].isJumpTarget = true;
        }
    }

    for (std::size_t i = 0; i < out.insts.size(); ++i) {
        if (!out.insts[i].isBackedge) {
            continue;
        }
        const int rel = ReadBcIntArg(bc + out.insts[i].wordOffset, 1);
        const std::int64_t targetWord =
            static_cast<std::int64_t>(out.insts[i].wordOffset) + out.insts[i].sizeWords + rel;
        const auto it = targetWord >= 0 ? out.wordOffsetToInst.find(static_cast<std::size_t>(targetWord))
                                        : out.wordOffsetToInst.end();
        if (it != out.wordOffsetToInst.end()) {
            out.insts[it->second].isLoopHeader = true;
            LoopRegion loop;
            loop.headerIndex = it->second;
            loop.backedgeIndex = i;
            loop.isPure = true;
            for (std::size_t k = loop.headerIndex; k <= loop.backedgeIndex; ++k) {
                if (jit_analysis_detail::IsCallOrAllocOpcode(out.insts[k].opcode)) {
                    loop.isPure = false;
                    break;
                }
            }
            out.loops.push_back(loop);
        }
    }

    if (config.registerLocals) {
        std::vector<HotLocalInfo> sorted;
        sorted.reserve(out.locals.size());
        for (const auto& kv : out.locals) {
            if (!kv.second.addressTaken && kv.second.useCount >= 2 &&
                (kv.second.kind == LocalKind::Int32 || kv.second.kind == LocalKind::Float32)) {
                sorted.push_back(kv.second);
            }
        }
        std::sort(sorted.begin(), sorted.end(),
                  [](const HotLocalInfo& a, const HotLocalInfo& b) { return a.useCount > b.useCount; });
        for (const auto& info : sorted) {
            if (info.kind == LocalKind::Int32 && out.promotedIntLocals.size() < 4) {
                out.promotedIntLocals.push_back(info.offsetWords);
            } else if (info.kind == LocalKind::Float32 && out.promotedFloatLocals.size() < 4) {
                out.promotedFloatLocals.push_back(info.offsetWords);
            }
        }
    }

    return true;
}

} // namespace hl::scripting::jit
