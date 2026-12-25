#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <angelscript.h>

namespace hl::scripting::jit {

using PollStepsCallback = void (*)(asIScriptContext* ctx, asDWORD steps);

struct ArrayAccessLayout {
    std::string templateName;
    std::string templateNamespace;
    std::string indexMethod;
    asPWORD bufferOffset = 0;
    asPWORD countOffset = 0;
    asPWORD dataOffset = 0;

    bool IsValid() const noexcept {
        return !templateName.empty() && dataOffset > countOffset;
    }
};

enum class PodCtorKind { ZeroInit, Vec3XYZ, FillInt32, IntFloat };

struct PodCtorEntry {
    std::string typeName;
    PodCtorKind kind = PodCtorKind::ZeroInit;
    std::uint32_t sizeBytes = 0;
    std::int32_t fillValue = 0;
};

enum class EntVarsFieldKind { FloatGet, FloatSet, IntGet, IntSet, VecGet, VecSet };

struct EntVarsFieldEntry {
    std::string methodName;
    EntVarsFieldKind kind = EntVarsFieldKind::FloatGet;
    std::size_t rawOffset = 0;
};

struct EntVarsIntrinsicConfig {
    std::string typeName;
    bool unchecked = false;
    bool inlineRefcount = false;
    std::size_t rawPtrOffset = 0;
    std::size_t liveEpochPtrOffset = 0;
    std::size_t cachedEpochOffset = 0;
    std::size_t liveFreePtrOffset = 0;
    std::size_t liveSerialPtrOffset = 0;
    std::size_t cachedSerialOffset = 0;
    std::size_t isLoadingPtrOffset = 0;
    std::size_t refCountOffset = 0;
    std::vector<EntVarsFieldEntry> fields;

    bool IsValid() const noexcept {
        return !typeName.empty() && !fields.empty();
    }
};

struct JitConfig {
    bool eager = false;
    std::size_t hitsBeforeCompile = 250;
    bool registerLocals = true;
    bool directNativeCall = true;
    bool fastScriptReturn = true;
    bool arrayAccessFastPath = true;
    bool backedgeSuspendPoll = true;
    bool ignoreSuspend = false;
    bool vec3Intrinsic = true;
    bool mathIntrinsic = true;
    bool podCtorIntrinsic = true;
    bool scalarReplaceVec3 = true;
    bool hoistLoopGuards = true;
    bool inlineEntVarsRefcount = true;
    bool entVarsUnchecked = false;
    bool inlineSmallCallees = true;
    bool allowAvx2 = true;
    std::uint32_t backedgePollStride = 256;
    std::uint32_t entryPollSteps = 64;
    ArrayAccessLayout arrayAccess;
    std::vector<PodCtorEntry> podCtors;
    EntVarsIntrinsicConfig entVars;
};

struct JitCompilerStats {
    std::size_t compiledFunctions = 0;
    std::size_t releasedFunctions = 0;
    std::size_t fallbackFunctions = 0;
    std::size_t totalCodeBytes = 0;
    std::size_t activeCodeBytes = 0;
    std::size_t intrinsicHits = 0;
    std::size_t directNativeCalls = 0;
    std::size_t inlinedCallees = 0;
    std::size_t hoistedGuards = 0;
};

} // namespace hl::scripting::jit
