#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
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

struct Vec3IntrinsicConfig {
    std::string typeName;
    std::uint32_t sizeBytes = 0;
    std::size_t xOffset = 0;
    std::size_t yOffset = 4;
    std::size_t zOffset = 8;

    bool IsValid() const noexcept {
        return !typeName.empty() && sizeBytes >= 12;
    }
};

enum class MathIntrinsicKind : std::uint8_t {
    SqrtClampZeroF32 = 0,
    SqrtF64,
    FabsF32,
    SinF32,
    CosF32,
    Atan2F32,
    FloorF32,
    CeilF32
};

struct MathIntrinsicEntry {
    std::string name;
    asPWORD funcPtr = 0;
    MathIntrinsicKind kind = MathIntrinsicKind::SqrtClampZeroF32;
};

enum class PodCtorKind : std::uint8_t { ZeroInit = 0, Vec3XYZ, FillInt32, FirstWordAndZero, IntFloat };

struct PodCtorEntry {
    std::string typeName;
    PodCtorKind kind = PodCtorKind::ZeroInit;
    std::uint32_t sizeBytes = 0;
    std::int32_t fillValue = 0;
};

enum class EntVarsFieldKind : std::uint8_t { FloatGet = 0, FloatSet, IntGet, IntSet, VecGet, VecSet };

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

namespace NativeEffectFlags {
inline constexpr std::uint32_t kNone = 0u;
inline constexpr std::uint32_t kNoThrow = 1u << 0;
inline constexpr std::uint32_t kNoContextObserve = 1u << 1;
inline constexpr std::uint32_t kNoReentry = 1u << 2;
inline constexpr std::uint32_t kNoMemoryWrites = 1u << 3;
inline constexpr std::uint32_t kNoLifetimeChanges = 1u << 4;
inline constexpr std::uint32_t kNoEntityDestroy = 1u << 5;
inline constexpr std::uint32_t kThinCallSafe = kNoThrow | kNoContextObserve | kNoReentry | kNoLifetimeChanges;
} // namespace NativeEffectFlags

struct JitConfig {
    bool eager = false;
    bool eagerTier2 = false;
    std::size_t hitsBeforeCompile = 4;
    std::size_t tier2EntryThreshold = 16;
    std::size_t tier2BackedgeThreshold = 64;
    bool enableTieredOsr = true;
    bool registerLocals = true;
    bool directNativeCall = true;
    bool directNativeNoThrow = false;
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
    bool enableThinEntry = false;
    bool thinAllowCalls = false;
    bool enablePolyInline = false;
    bool enableZeroBookkeepingNative = false;
    bool enableArrayLicm = false;
    bool enableRefcountElision = false;
    bool adaptiveAuto = false;
    bool useSsaTier2 = false;
    bool ssaAutoProfitable = false;
    std::uint32_t adaptiveGuardMissThreshold = 16;
    std::uint32_t adaptiveGuardWindowFrames = 16;
    std::uint32_t adaptiveCooldownFrames = 60;
    bool allowAvx2 = true;
    std::uint32_t backedgePollStride = 256;
    std::uint32_t entryPollSteps = 64;
    ArrayAccessLayout arrayAccess;
    Vec3IntrinsicConfig vec3;
    std::vector<MathIntrinsicEntry> mathIntrinsics;
    std::vector<PodCtorEntry> podCtors;
    std::vector<asPWORD> pureNoEntityDestroyFuncs;
    std::unordered_map<int, std::uint32_t> nativeEffectFlags;
    EntVarsIntrinsicConfig entVars;
};

struct JitCompilerStats {
    std::size_t compiledFunctions = 0;
    std::size_t tier1Functions = 0;
    std::size_t tier2Functions = 0;
    std::size_t osrUpgrades = 0;
    std::size_t releasedFunctions = 0;
    std::size_t fallbackFunctions = 0;
    std::size_t totalCodeBytes = 0;
    std::size_t activeCodeBytes = 0;
    std::size_t intrinsicHits = 0;
    std::size_t directNativeCalls = 0;
    std::size_t directJitCalls = 0;
    std::size_t picSites = 0;
    std::size_t inlinedCallees = 0;
    std::size_t hoistedGuards = 0;
    std::size_t fastEntries = 0;
    std::uint64_t compileUs = 0;
    std::uint64_t thinEntries = 0;
    std::uint64_t thinMisses = 0;
    std::uint64_t guardExits = 0;
    std::size_t autoPromotions = 0;
    std::size_t autoDemotions = 0;
    std::size_t retiredFunctions = 0;
    std::size_t retiredCodeBytes = 0;
};

} // namespace hl::scripting::jit
