#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <angelscript.h>

#include "scripting/jit/JitConfig.h"

namespace hl::scripting::jit {

struct JitEntryInfo {
    std::size_t instIndex = 0;
    std::size_t wordOffset = 0;
    asPWORD jitArg = 0;
};

struct DecodedInst {
    std::size_t wordOffset = 0;
    std::uint8_t sizeWords = 0;
    asEBCInstr opcode = asBC_PopPtr;
    bool isJumpTarget = false;
    bool isBackedge = false;
    bool isLoopHeader = false;
    bool hasJitEntry = false;
    asPWORD jitEntryArg = 0;
};

enum class LocalKind : std::uint8_t { Unknown = 0, Int32, Float32, Int64, Float64, Ptr };

struct HotLocalInfo {
    short offsetWords = 0;
    std::uint32_t useCount = 0;
    LocalKind kind = LocalKind::Unknown;
    bool addressTaken = false;
};

struct LoopRegion {
    std::size_t headerIndex = 0;
    std::size_t backedgeIndex = 0;
    bool isPure = false;
    std::vector<short> hoistedEntVarsOffsets;
};

struct FunctionAnalysis {
    std::vector<DecodedInst> insts;
    std::unordered_map<std::size_t, std::size_t> wordOffsetToInst;
    std::vector<JitEntryInfo> jitEntries;
    std::unordered_map<short, HotLocalInfo> locals;
    std::vector<short> promotedIntLocals;
    std::vector<short> promotedFloatLocals;
    std::vector<LoopRegion> loops;
    bool hasCallsOrAllocs = false;
    bool hasBackedges = false;
    bool hasTryCatch = false;
    bool isLeaf = true;
    std::uint32_t totalWords = 0;
};

bool AnalyzeBytecode(asIScriptFunction* func, const JitConfig& config, FunctionAnalysis& out);

} // namespace hl::scripting::jit
