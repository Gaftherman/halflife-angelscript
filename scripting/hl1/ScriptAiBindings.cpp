#include "scripting/hl1/ScriptAiBindings.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <scriptarray/scriptarray.h>

#include "scripting/hl1/EntityHandle.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptBindings.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptRuntime.h"
#include "scripting/hl1/ScriptScheduleRegistry.h"

namespace hl::scripting {

namespace ai_bindings_detail {

void ConstructTask(void* mem) {
    new (mem) TaskValue();
}
void CopyConstructTask(const TaskValue& other, void* mem) {
    new (mem) TaskValue(other);
}
void ConstructTaskArgs(int iTask, float flData, void* mem) {
    new (mem) TaskValue{iTask, flData};
}

void ConstructTraceResult(void* mem) {
    new (mem) ScriptTraceResult();
}
void CopyConstructTraceResult(const ScriptTraceResult& other, void* mem) {
    new (mem) ScriptTraceResult(other);
}

void ConstructMonsterEvent(void* mem) {
    new (mem) ScriptMonsterEvent();
}
void CopyConstructMonsterEvent(const ScriptMonsterEvent& other, void* mem) {
    new (mem) ScriptMonsterEvent(other);
}
void DestructMonsterEvent(ScriptMonsterEvent* mem) {
    mem->~ScriptMonsterEvent();
}
ScriptMonsterEvent& AssignMonsterEvent(const ScriptMonsterEvent& other, ScriptMonsterEvent* self) {
    *self = other;
    return *self;
}

void ConstructSoundInfo(void* mem) {
    new (mem) ScriptSoundInfo();
}
void CopyConstructSoundInfo(const ScriptSoundInfo& other, void* mem) {
    new (mem) ScriptSoundInfo(other);
}

void ConstructItemInfo(void* mem) {
    new (mem) ScriptItemInfo();
}
void CopyConstructItemInfo(const ScriptItemInfo& other, void* mem) {
    new (mem) ScriptItemInfo(other);
}
void DestructItemInfo(ScriptItemInfo* mem) {
    mem->~ScriptItemInfo();
}
ScriptItemInfo& AssignItemInfo(const ScriptItemInfo& other, ScriptItemInfo* self) {
    *self = other;
    return *self;
}

ScriptRuntime* GetActiveRuntime() noexcept {
    if (void* tls = ScriptContextPool::GetActiveUserRuntime()) {
        return static_cast<ScriptRuntime*>(tls);
    }
    asIScriptContext* ctx = asGetActiveContext();
    if (ctx == nullptr) {
        return nullptr;
    }
    asIScriptEngine* engine = ctx->GetEngine();
    if (engine == nullptr) {
        return nullptr;
    }
    return static_cast<ScriptRuntime*>(engine->GetUserData(kScriptRuntimeUserDataId));
}

EntityHandle UnpackHandle(const void* raw) noexcept {
    EntityHandle h{};
    if (raw != nullptr) {
        std::memcpy(&h, raw, sizeof(h));
    }
    return h;
}

int CheckRc(int rc, const char* context, std::string& outError) {
    if (rc < 0) {
        outError = std::string(context) + " failed with code " + std::to_string(rc);
    }
    return rc;
}

struct ScopedNamespace {
    asIScriptEngine& engine;
    explicit ScopedNamespace(asIScriptEngine& e, const char* ns) : engine(e) {
        engine.SetDefaultNamespace(ns);
    }
    ~ScopedNamespace() {
        engine.SetDefaultNamespace("");
    }
};

struct ScopedAccessMask {
    asIScriptEngine& engine;
    asDWORD prev;
    ScopedAccessMask(asIScriptEngine& e, asDWORD mask) : engine(e), prev(e.SetDefaultAccessMask(mask)) {}
    ~ScopedAccessMask() {
        engine.SetDefaultAccessMask(prev);
    }
};

bool RejectLoadMutation(ScriptRuntime& rt, const char* op) {
    if (!rt.GetContextPool().IsCurrentModuleLoading()) {
        return false;
    }
    rt.GetHost().LogWarning(std::string("[hl_as][load-guard] Blocked mutating host call during load: ") + op);
    return true;
}

ScriptTraceResult ToScriptTrace(ScriptRuntime& rt, const TraceResultValue& tr) {
    ScriptTraceResult out;
    out.fAllSolid = tr.fAllSolid;
    out.fStartSolid = tr.fStartSolid;
    out.fInOpen = tr.fInOpen;
    out.fInWater = tr.fInWater;
    out.flFraction = tr.flFraction;
    out.vecEndPos = tr.vecEndPos;
    out.vecPlaneNormal = tr.vecPlaneNormal;
    out.pHit = tr.hitEdictIndex >= 0 ? rt.MakeEntityHandle(tr.hitEdictIndex) : EntityHandle::Invalid();
    out.iHitgroup = tr.iHitgroup;
    return out;
}

TraceResultValue FromScriptTrace(ScriptRuntime& rt, const ScriptTraceResult& tr) {
    TraceResultValue out;
    out.fAllSolid = tr.fAllSolid;
    out.fStartSolid = tr.fStartSolid;
    out.fInOpen = tr.fInOpen;
    out.fInWater = tr.fInWater;
    out.flFraction = tr.flFraction;
    out.vecEndPos = tr.vecEndPos;
    out.vecPlaneNormal = tr.vecPlaneNormal;
    out.hitEdictIndex = tr.pHit.IsEmpty() ? -1 : rt.ResolveEntityHandle(tr.pHit);
    out.iHitgroup = tr.iHitgroup;
    return out;
}

int EnginePrecacheModel(const std::string& path) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().PrecacheModel(path) : 0;
}
int EnginePrecacheSound(const std::string& path) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().PrecacheSound(path) : 0;
}
void EngineSetModel(const void* h, const std::string& model) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "SET_MODEL"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().SetEntityModel(idx, model);
}
void EngineSetSize(const void* h, const Vec3Value& mins, const Vec3Value& maxs) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "UTIL_SetSize"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().SetEntitySize(idx, mins, maxs);
}
void EngineSetOrigin(const void* h, const Vec3Value& origin) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "UTIL_SetOrigin"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().SetEntityOrigin(idx, origin);
}
void EngineEmitSound(const void* h, int channel, const std::string& sample, float vol, float attn, int flags,
                     int pitch) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "EMIT_SOUND"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().EmitSound(idx, channel, sample, vol, attn, flags, pitch);
}
void EnginePlaySentence(const void* h, const std::string& group, float vol, float attn, int flags, int pitch) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "PLAY_SENTENCE"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().PlaySentence(idx, group, vol, attn, flags, pitch);
}
void EngineInsertSound(int type, const Vec3Value& origin, int volume, float duration) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "InsertSound"))
        return;
    rt->GetHost().InsertSound(type, origin, volume, duration);
}
int EngineRandomLong(int low, int high) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().RandomLong(low, high) : low;
}
float EngineRandomFloat(float low, float high) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().RandomFloat(low, high) : low;
}
void EngineMakeVectors(const Vec3Value& angles) {
    if (ScriptRuntime* rt = GetActiveRuntime())
        rt->GetHost().MakeVectors(angles);
}
void EngineMakeAimVectors(const Vec3Value& angles) {
    if (ScriptRuntime* rt = GetActiveRuntime())
        rt->GetHost().MakeAimVectors(angles);
}
float EngineVecToYaw(const Vec3Value& dir) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().VecToYaw(dir) : 0.0f;
}
Vec3Value EngineVectorAngles(const Vec3Value& dir) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().VectorAngles(dir) : Vec3Value{};
}
void EngineTraceLine(const Vec3Value& start, const Vec3Value& end, int igmon, const void* ignoreH,
                     ScriptTraceResult& out) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        out = ScriptTraceResult{};
        return;
    }
    const EntityHandle h = UnpackHandle(ignoreH);
    const int idx = h.IsEmpty() ? -1 : rt->ResolveEntityHandle(h);
    out = ToScriptTrace(*rt, rt->GetHost().TraceLine(start, end, igmon, idx));
}
void EngineTraceHull(const Vec3Value& start, const Vec3Value& end, int igmon, int hull, const void* ignoreH,
                     ScriptTraceResult& out) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        out = ScriptTraceResult{};
        return;
    }
    const EntityHandle h = UnpackHandle(ignoreH);
    const int idx = h.IsEmpty() ? -1 : rt->ResolveEntityHandle(h);
    out = ToScriptTrace(*rt, rt->GetHost().TraceHull(start, end, igmon, hull, idx));
}
Vec3Value EngineVecCheckThrow(const void* h, const Vec3Value& src, const Vec3Value& spot, float speed, float gravMul) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return Vec3Value{};
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().VecCheckThrow(idx, src, spot, speed, gravMul) : Vec3Value{};
}
Vec3Value EngineVecCheckToss(const void* h, const Vec3Value& src, const Vec3Value& spot, float gravMul) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return Vec3Value{};
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().VecCheckToss(idx, src, spot, gravMul) : Vec3Value{};
}
int EngineDropToFloor(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "DROP_TO_FLOOR"))
        return 0;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().DropToFloor(idx) : 0;
}
EntityHandle EngineDropItem(const void* h, const std::string& itemClass, const Vec3Value& pos, const Vec3Value& ang) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "DropItem"))
        return EntityHandle::Invalid();
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx < 0)
        return EntityHandle::Invalid();
    const int dropped = rt->GetHost().DropItem(idx, itemClass, pos, ang);
    return dropped >= 0 ? rt->MakeEntityHandle(dropped) : EntityHandle::Invalid();
}
void EngineBloodDrips(const Vec3Value& origin, const Vec3Value& dir, int color, int amount) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "UTIL_BloodDrips"))
        rt->GetHost().BloodDrips(origin, dir, color, amount);
}
void EngineRicochet(const Vec3Value& pos, float scale) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "UTIL_Ricochet"))
        rt->GetHost().Ricochet(pos, scale);
}
void EngineEjectBrass(const Vec3Value& origin, const Vec3Value& velocity, float rotation, int modelIdx, int soundType) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "EjectBrass"))
        rt->GetHost().EjectBrass(origin, velocity, rotation, modelIdx, soundType);
}
void EngineClearMultiDamage() {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "ClearMultiDamage"))
        rt->GetHost().ClearMultiDamage();
}
void EngineApplyMultiDamage(ScriptEntVars* inf, ScriptEntVars* atk) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "ApplyMultiDamage")) {
        const int infIdx = inf != nullptr ? rt->ResolveEntityHandle(inf->GetHandle()) : -1;
        const int atkIdx = atk != nullptr ? rt->ResolveEntityHandle(atk->GetHandle()) : -1;
        rt->GetHost().ApplyMultiDamage(infIdx, atkIdx);
    }
    if (inf != nullptr)
        inf->Release();
    if (atk != nullptr)
        atk->Release();
}
EntityHandle EngineShootTimedGrenade(const void* ownerH, const Vec3Value& src, const Vec3Value& vel, float time) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "ShootTimedGrenade"))
        return EntityHandle::Invalid();
    const int idx = rt->ResolveEntityHandle(UnpackHandle(ownerH));
    const int g = rt->GetHost().ShootTimedGrenade(idx, src, vel, time);
    return g >= 0 ? rt->MakeEntityHandle(g) : EntityHandle::Invalid();
}
EntityHandle EngineShootContactGrenade(const void* ownerH, const Vec3Value& src, const Vec3Value& vel) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "ShootContactGrenade"))
        return EntityHandle::Invalid();
    const int idx = rt->ResolveEntityHandle(UnpackHandle(ownerH));
    const int g = rt->GetHost().ShootContactGrenade(idx, src, vel);
    return g >= 0 ? rt->MakeEntityHandle(g) : EntityHandle::Invalid();
}
float EngineGetSkillFloat(const std::string& name) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().GetSkillFloat(name) : 0.0f;
}

int AiRegisterSchedule(const std::string& name, CScriptArray* tasksArr, int interruptMask, int soundMask) {
    ScriptRuntime* rt = GetActiveRuntime();
    int result = -1;
    if (rt != nullptr && tasksArr != nullptr) {
        std::vector<ScriptTask> tasks;
        const asUINT len = tasksArr->GetSize();
        tasks.reserve(len);
        for (asUINT i = 0; i < len; ++i) {
            const auto* t = static_cast<const TaskValue*>(tasksArr->At(i));
            if (t != nullptr) {
                tasks.push_back(ScriptTask{t->iTask, t->flData});
            }
        }
        std::string err;
        const std::uint64_t modId = rt->GetContextPool().GetCurrentModuleId();
        const bool isLoading = rt->GetContextPool().IsCurrentModuleLoading();
        result =
            rt->GetScheduleRegistry().RegisterSchedule(modId, isLoading, name, tasks, interruptMask, soundMask, err);
        if (result < 0 && !err.empty()) {
            rt->GetHost().LogError("[hl_as][ai] RegisterSchedule failed: " + err);
        }
    }
    if (tasksArr != nullptr) {
        tasksArr->Release();
    }
    return result;
}

void AiGetBestSound(const void* h, ScriptSoundInfo& out) {
    out = ScriptSoundInfo{};
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx < 0)
        return;
    const SoundInfoValue s = rt->GetHost().GetBestSound(idx);
    out.valid = s.valid;
    out.origin = s.origin;
    out.type = s.type;
    out.volume = s.volume;
}

void NativeEntityFireBullets(const void* h, asUINT shots, const Vec3Value& src, const Vec3Value& dir,
                             const Vec3Value& spread, float dist, int bulletType, int tracerFreq, int dmg,
                             ScriptEntVars* atk) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseEntity::FireBullets")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        const int atkIdx = atk != nullptr ? rt->ResolveEntityHandle(atk->GetHandle()) : -1;
        if (idx >= 0) {
            rt->GetHost().EntityFireBullets(idx, shots, src, dir, spread, dist, bulletType, tracerFreq, dmg, atkIdx);
        }
    }
    if (atk != nullptr)
        atk->Release();
}
Vec3Value NativeEntityCenter(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().EntityCenter(idx) : Vec3Value{};
}
Vec3Value NativeEntityEyePosition(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().EntityEyePosition(idx) : Vec3Value{};
}
bool NativeEntityFVisibleVec(const void* h, const Vec3Value& origin) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().EntityFVisibleVec(idx, origin);
}
bool NativeEntityFInViewConeVec(const void* h, const Vec3Value& origin) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().EntityFInViewConeVec(idx, origin);
}

void NativeAnimSetBodygroup(const void* h, int group, int val) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseAnimating::SetBodygroup")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().AnimSetBodygroup(idx, group, val);
    }
}
int NativeAnimGetBodygroup(const void* h, int group) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().AnimGetBodygroup(idx, group) : 0;
}
void NativeAnimGetAttachment(const void* h, int attachment, Vec3Value& origin, Vec3Value& angles) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().AnimGetAttachment(idx, attachment, origin, angles);
}
int NativeAnimLookupActivity(const void* h, int act) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().AnimLookupActivity(idx, act) : -1;
}
void NativeAnimResetSequenceInfo(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseAnimating::ResetSequenceInfo")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().AnimResetSequenceInfo(idx);
    }
}
float NativeAnimSetBoneController(const void* h, int ctrl, float val) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBaseAnimating::SetBoneController")) {
        return 0.0f;
    }
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().AnimSetBoneController(idx, ctrl, val) : 0.0f;
}

void NativeMonsterInit(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "MonsterInit")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterInit(idx);
    }
}
void NativeMonsterInitDead(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "MonsterInitDead")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterInitDead(idx);
    }
}
bool NativeMonsterHasConditions(const void* h, int c) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().MonsterHasConditions(idx, c);
}
void NativeMonsterSetConditions(const void* h, int c) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::SetConditions")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterSetConditions(idx, c);
    }
}
void NativeMonsterClearConditions(const void* h, int c) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::ClearConditions")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterClearConditions(idx, c);
    }
}
bool NativeMonsterHasMemory(const void* h, int m) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().MonsterHasMemory(idx, m);
}
void NativeMonsterRemember(const void* h, int m) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::Remember")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterRemember(idx, m);
    }
}
void NativeMonsterForget(const void* h, int m) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::Forget")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterForget(idx, m);
    }
}
void NativeMonsterTaskComplete(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::TaskComplete")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterTaskComplete(idx);
    }
}
void NativeMonsterTaskFail(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::TaskFail")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterTaskFail(idx);
    }
}
void NativeMonsterChangeSchedule(const void* h, int schedId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::ChangeSchedule")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterChangeSchedule(idx, schedId);
    }
}
int NativeMonsterGetIdealState(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().MonsterGetIdealState(idx) : 0;
}
void NativeMonsterSetIdealState(const void* h, int st) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::SetIdealState")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterSetIdealState(idx, st);
    }
}
bool NativeMonsterMovementIsComplete(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx < 0 || rt->GetHost().MonsterMovementIsComplete(idx);
}
void NativeMonsterRouteClear(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::RouteClear")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterRouteClear(idx);
    }
}
bool NativeMonsterFRouteClear(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx < 0 || rt->GetHost().MonsterFRouteClear(idx);
}
void NativeMonsterMakeIdealYaw(const void* h, const Vec3Value& target) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::MakeIdealYaw")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterMakeIdealYaw(idx, target);
    }
}
float NativeMonsterChangeYaw(const void* h, int speed) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBaseMonster::ChangeYaw")) {
        return 0.0f;
    }
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().MonsterChangeYaw(idx, speed) : 0.0f;
}
bool NativeMonsterFacingIdeal(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().MonsterFacingIdeal(idx);
}
void NativeMonsterSpawnBlood(const void* h, const Vec3Value& spot, int color, float dmg) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::SpawnBlood")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterSpawnBlood(idx, spot, color, dmg);
    }
}
void NativeMonsterGetCurrentTask(const void* h, TaskValue& out) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    out = idx >= 0 ? rt->GetHost().MonsterGetCurrentTask(idx) : TaskValue{};
}
bool NativeMonsterHasEnemy(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().MonsterHasEnemy(idx);
}
EntityHandle NativeMonsterGetEnemy(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx < 0)
        return EntityHandle::Invalid();
    const int e = rt->GetHost().MonsterGetEnemy(idx);
    return e >= 0 ? rt->MakeEntityHandle(e) : EntityHandle::Invalid();
}
Vec3Value NativeMonsterGetEnemyLKP(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().MonsterGetEnemyLKP(idx) : Vec3Value{};
}
void NativeMonsterSetEnemyLKP(const void* h, const Vec3Value& pos) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseMonster::SetEnemyLKP")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().MonsterSetEnemyLKP(idx, pos);
    }
}

int NativeCallBaseIRelationship(const void* h, const void* targetH) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    const int tidx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(targetH)) : -1;
    return (idx >= 0 && tidx >= 0) ? rt->GetHost().CallBaseIRelationship(idx, tidx) : 0;
}
void NativeCallBaseTraceAttack(const void* h, ScriptEntVars* atk, float dmg, const Vec3Value& dir,
                               ScriptTraceResult& tr, int bits) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        const int atkIdx = atk != nullptr ? rt->ResolveEntityHandle(atk->GetHandle()) : -1;
        if (idx >= 0) {
            rt->GetHost().CallBaseTraceAttack(idx, atkIdx, dmg, dir, FromScriptTrace(*rt, tr), bits);
        }
    }
    if (atk != nullptr)
        atk->Release();
}
void NativeCallBaseStartTask(const void* h, const TaskValue& task) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().CallBaseStartTask(idx, task);
}
void NativeCallBaseRunTask(const void* h, const TaskValue& task) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().CallBaseRunTask(idx, task);
}
void NativeCallBaseHandleAnimEvent(const void* h, const ScriptMonsterEvent& evt) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().CallBaseHandleAnimEvent(idx, MonsterEventValue{evt.eventId, evt.options});
}
void NativeCallBaseSetActivity(const void* h, int act) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().CallBaseSetActivity(idx, act);
}
int NativeCallBaseGetSchedule(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().CallBaseGetSchedule(idx) : 0;
}
int NativeCallBaseGetScheduleOfType(const void* h, int st) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().CallBaseGetScheduleOfType(idx, st) : 0;
}
void NativeCallBasePrescheduleThink(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().CallBasePrescheduleThink(idx);
}
void NativeCallBaseGibMonster(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().CallBaseGibMonster(idx);
}
bool NativeCallBaseFCanCheckAttacks(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().CallBaseFCanCheckAttacks(idx);
}
bool NativeCallBaseCheckMeleeAttack1(const void* h, float dot, float dist) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().CallBaseCheckMeleeAttack1(idx, dot, dist);
}
bool NativeCallBaseCheckRangeAttack1(const void* h, float dot, float dist) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().CallBaseCheckRangeAttack1(idx, dot, dist);
}
bool NativeCallBaseCheckRangeAttack2(const void* h, float dot, float dist) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().CallBaseCheckRangeAttack2(idx, dot, dist);
}
int NativeCallBaseISoundMask(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().CallBaseISoundMask(idx) : 0;
}
void NativeCallBaseSetYawSpeed(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().CallBaseSetYawSpeed(idx);
}

bool NativeSquadInSquad(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().SquadInSquad(idx);
}
bool NativeSquadIsLeader(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().SquadIsLeader(idx);
}
bool NativeSquadOccupySlot(const void* h, int slot) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CSquadMonster::OccupySlot")) {
        return false;
    }
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 && rt->GetHost().SquadOccupySlot(idx, slot);
}
void NativeSquadVacateSlot(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CSquadMonster::VacateSlot")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().SquadVacateSlot(idx);
    }
}
bool NativeSquadNoFriendlyFire(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx < 0 || rt->GetHost().SquadNoFriendlyFire(idx);
}
int NativeSquadCount(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().SquadCount(idx) : 0;
}
int NativeSquadRecruit(const void* h, int radius, int maxMembers) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CSquadMonster::SquadRecruit")) {
        return 0;
    }
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().SquadRecruit(idx, radius, maxMembers) : 0;
}
EntityHandle NativeSquadMyLeader(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx < 0)
        return EntityHandle::Invalid();
    const int l = rt->GetHost().SquadMyLeader(idx);
    return l >= 0 ? rt->MakeEntityHandle(l) : EntityHandle::Invalid();
}
EntityHandle NativeSquadMember(const void* h, int m) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx < 0)
        return EntityHandle::Invalid();
    const int l = rt->GetHost().SquadMember(idx, m);
    return l >= 0 ? rt->MakeEntityHandle(l) : EntityHandle::Invalid();
}
int EngineTakeDamage(const void* targetH, ScriptEntVars* inf, ScriptEntVars* atk, float dmg, int bits) {
    int rc = 0;
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseEntity::TakeDamage")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(targetH));
        const int infIdx = inf != nullptr ? rt->ResolveEntityHandle(inf->GetHandle()) : -1;
        const int atkIdx = atk != nullptr ? rt->ResolveEntityHandle(atk->GetHandle()) : -1;
        if (idx >= 0) {
            rc = rt->GetHost().EntityTakeDamage(idx, infIdx, atkIdx, dmg, bits);
        }
    }
    if (inf != nullptr)
        inf->Release();
    if (atk != nullptr)
        atk->Release();
    return rc;
}
void EngineTraceAttack(const void* targetH, ScriptEntVars* atk, float dmg, const Vec3Value& dir,
                       const ScriptTraceResult& tr, int bits) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBaseEntity::TraceAttack")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(targetH));
        const int atkIdx = atk != nullptr ? rt->ResolveEntityHandle(atk->GetHandle()) : -1;
        if (idx >= 0) {
            rt->GetHost().EntityTraceAttack(idx, atkIdx, dmg, dir, FromScriptTrace(*rt, tr), bits);
        }
    }
    if (atk != nullptr)
        atk->Release();
}
asUINT EnginePrecacheEvent(int type, const std::string& path) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().PrecacheEvent(type, path) : 0u;
}
void EnginePlaybackEvent(int flags, const void* invokerH, asUINT eventIdx, float delay, const Vec3Value& origin,
                         const Vec3Value& angles, float fp1, float fp2, int ip1, int ip2, int bp1, int bp2) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "PLAYBACK_EVENT_FULL")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(invokerH));
        if (idx >= 0) {
            rt->GetHost().PlaybackEvent(flags, idx, eventIdx, delay, origin, angles, fp1, fp2, ip1, ip2, bp1, bp2);
        }
    }
}
void EngineDecalGunshot(const ScriptTraceResult& tr, int bulletType) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "DecalGunshot")) {
        rt->GetHost().DecalGunshot(FromScriptTrace(*rt, tr), bulletType);
    }
}
float EngineTextureTypePlaySound(const ScriptTraceResult& tr, const Vec3Value& src, const Vec3Value& end,
                                 int bulletType) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "TEXTURETYPE_PlaySound"))
        return 0.0f;
    return rt->GetHost().TextureTypePlaySound(FromScriptTrace(*rt, tr), src, end, bulletType);
}
float EngineWeaponTimeBase() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().GetWeaponTimeBase() : 0.0f;
}
bool EngineIsMultiplayer() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetHost().IsMultiplayer();
}
bool EngineIsEntityBSPModel(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().IsEntityBSPModel(idx);
}
int EngineGetEntityClassify(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().GetEntityClassify(idx) : 0;
}
bool EngineIsEntityAlive(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().IsEntityAlive(idx);
}
bool NativeCallBaseKeyValue(const void* h, const std::string& k, const std::string& v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBaseEntity::KeyValue"))
        return false;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 && rt->GetHost().CallBaseKeyValue(idx, k, v);
}
void NativeWeaponFallInit(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerItem::FallInit")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponFallInit(idx);
    }
}
EntityHandle NativeWeaponGetPlayer(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx < 0)
        return EntityHandle::Invalid();
    const int p = rt->GetHost().WeaponGetPlayer(idx);
    return p >= 0 ? rt->MakeEntityHandle(p) : EntityHandle::Invalid();
}
bool NativeWeaponDefaultDeploy(const void* h, const std::string& vm, const std::string& wm, int anim,
                               const std::string& ext, int skiplocal, int body) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBasePlayerWeapon::DefaultDeploy"))
        return false;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 && rt->GetHost().WeaponDefaultDeploy(idx, vm, wm, anim, ext, skiplocal, body);
}
bool NativeWeaponDefaultReload(const void* h, int clipSize, int anim, float delay, int body) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBasePlayerWeapon::DefaultReload"))
        return false;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 && rt->GetHost().WeaponDefaultReload(idx, clipSize, anim, delay, body);
}
void NativeWeaponSendAnim(const void* h, int anim, int skiplocal, int body) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::SendWeaponAnim")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSendAnim(idx, anim, skiplocal, body);
    }
}
float NativeWeaponGetNextAttackDelay(const void* h, float delay) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().WeaponGetNextAttackDelay(idx, delay) : delay;
}
bool NativeWeaponCallBaseDeploy(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().WeaponCallBaseDeploy(idx);
}
void NativeWeaponCallBaseHolster(const void* h, int skiplocal) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().WeaponCallBaseHolster(idx, skiplocal);
}
bool NativeWeaponCallBaseCanHolster(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx < 0 || rt->GetHost().WeaponCallBaseCanHolster(idx);
}
void NativeWeaponCallBasePrimaryAttack(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().WeaponCallBasePrimaryAttack(idx);
}
void NativeWeaponCallBaseSecondaryAttack(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().WeaponCallBaseSecondaryAttack(idx);
}
void NativeWeaponCallBaseReload(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().WeaponCallBaseReload(idx);
}
void NativeWeaponCallBaseWeaponIdle(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().WeaponCallBaseWeaponIdle(idx);
}
void NativeWeaponCallBaseItemPostFrame(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    if (idx >= 0)
        rt->GetHost().WeaponCallBaseItemPostFrame(idx);
}
bool NativeWeaponCallBaseAddToPlayer(const void* h, const void* playerH) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    const int pidx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(playerH)) : -1;
    return (idx >= 0 && pidx >= 0) && rt->GetHost().WeaponCallBaseAddToPlayer(idx, pidx);
}
bool NativeWeaponCallBaseUseDecrement(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().WeaponCallBaseUseDecrement(idx);
}
void NativePlayerSetAnimation(const void* h, int anim) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayer::SetAnimation")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().PlayerSetAnimation(idx, anim);
    }
}
Vec3Value NativePlayerGetGunPosition(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetGunPosition(idx) : Vec3Value{};
}
void NativePlayerSetNextAttack(const void* h, float delay) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayer::SetNextAttack")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().PlayerSetNextAttack(idx, delay);
    }
}
void NativePlayerSetWeaponVolume(const void* h, int volume) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayer::SetWeaponVolume")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().PlayerSetWeaponVolume(idx, volume);
    }
}
void NativePlayerAddPunchAngle(const void* h, const Vec3Value& delta) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayer::AddPunchAngle")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().PlayerAddPunchAngle(idx, delta);
    }
}

void NativeSquadCopyEnemy(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CSquadMonster::SquadCopyEnemy")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().SquadCopyEnemy(idx);
    }
}

struct PlayerAmmoArrayValue {
    EntityHandle owner;
};

void ConstructPlayerAmmoArray(void* mem) {
    new (mem) PlayerAmmoArrayValue();
}
void CopyConstructPlayerAmmoArray(const PlayerAmmoArrayValue& other, void* mem) {
    new (mem) PlayerAmmoArrayValue(other);
}
int PlayerAmmoGetAt(const PlayerAmmoArrayValue* self, int idx) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || self == nullptr)
        return 0;
    const int entIdx = rt->ResolveEntityHandle(self->owner);
    return entIdx >= 0 ? rt->GetHost().PlayerGetAmmo(entIdx, idx) : 0;
}
void PlayerAmmoSetAt(PlayerAmmoArrayValue* self, int idx, int val) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || self == nullptr || RejectLoadMutation(*rt, "CBasePlayer::m_rgAmmo"))
        return;
    const int entIdx = rt->ResolveEntityHandle(self->owner);
    if (entIdx >= 0)
        rt->GetHost().PlayerSetAmmo(entIdx, idx, val);
}

struct ScriptGameRulesDummy {};
ScriptGameRulesDummy g_gameRulesInstance;
Vec3Value g_vecZeroValue{};
#define HL_USERMSG(symbolName, wireName) int g_val_##symbolName = 0;
#include "scripting/hl1/hl1_usermsgs.def"

int HlRegUserMsg(const std::string& name, int size) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || name.empty()) {
        return 0;
    }
    return rt->GetHost().RegUserMsg(name.c_str(), size);
}

int HlGetUserMsgId(const std::string& name) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || name.empty()) {
        return 0;
    }
    return rt->GetHost().GetUserMsgId(name.c_str());
}

bool GameRulesIsMultiplayer(const ScriptGameRulesDummy*) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetHost().IsMultiplayer();
}
bool GameRulesIsDeathmatch(const ScriptGameRulesDummy*) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetHost().IsDeathmatch();
}
bool GameRulesIsTeamplay(const ScriptGameRulesDummy*) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetHost().IsTeamplay();
}
bool GameRulesIsCoOp(const ScriptGameRulesDummy*) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetHost().IsCoOp();
}
int GameRulesItemShouldRespawn(const ScriptGameRulesDummy*, const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().GameRulesItemShouldRespawn(idx) : 0;
}
float GameRulesFlItemRespawnTime(const ScriptGameRulesDummy*, const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().GameRulesFlItemRespawnTime(idx) : 0.0f;
}
Vec3Value GameRulesVecItemRespawnSpot(const ScriptGameRulesDummy*, const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().GameRulesVecItemRespawnSpot(idx) : Vec3Value{};
}
int GameRulesWeaponShouldRespawn(const ScriptGameRulesDummy*, const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().GameRulesWeaponShouldRespawn(idx) : 0;
}
float GameRulesFlWeaponRespawnTime(const ScriptGameRulesDummy*, const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().GameRulesFlWeaponRespawnTime(idx) : 0.0f;
}
bool GameRulesCanHavePlayerItem(const ScriptGameRulesDummy*, const void* ph, const void* ih) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return false;
    const int pidx = rt->ResolveEntityHandle(UnpackHandle(ph));
    const int iidx = rt->ResolveEntityHandle(UnpackHandle(ih));
    return (pidx >= 0 && iidx >= 0) && rt->GetHost().GameRulesCanHavePlayerItem(pidx, iidx);
}

void HlStopSound(const void* h, int channel, const std::string& sample) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "STOP_SOUND"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().StopSound(idx, channel, sample);
}
void HlEmitSoundSuit(const void* h, const std::string& sample) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "EMIT_SOUND_SUIT"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().EmitSoundSuit(idx, sample);
}
float HlSharedRandomFloat(std::uint32_t seed, float low, float high) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().SharedRandomFloat(seed, low, high) : low;
}
int HlSharedRandomLong(std::uint32_t seed, int low, int high) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().SharedRandomLong(seed, low, high) : low;
}
void HlUtilRemove(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "UTIL_Remove"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0 && rt->GetHost().RemoveEntity(idx))
        rt->OnEntityFreed(idx);
}
EntityHandle HlFindEntityByClassname(const void* startH, const std::string& classname) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return EntityHandle::Invalid();
    const EntityHandle start = UnpackHandle(startH);
    const int startIdx = start.IsEmpty() ? -1 : rt->ResolveEntityHandle(start);
    if (!start.IsEmpty() && startIdx < 0)
        return EntityHandle::Invalid();
    const int found = rt->GetHost().FindEntityByClassname(startIdx, classname);
    return found >= 0 ? rt->MakeEntityHandle(found) : EntityHandle::Invalid();
}
EntityHandle HlFindEntityByString(const void* startH, const std::string& field, const std::string& value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return EntityHandle::Invalid();
    const EntityHandle start = UnpackHandle(startH);
    const int startIdx = start.IsEmpty() ? -1 : rt->ResolveEntityHandle(start);
    if (!start.IsEmpty() && startIdx < 0)
        return EntityHandle::Invalid();
    const int found = rt->GetHost().FindEntityByString(startIdx, field, value);
    return found >= 0 ? rt->MakeEntityHandle(found) : EntityHandle::Invalid();
}
EntityHandle HlFindEntityInSphere(const void* startH, const Vec3Value& center, float radius) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return EntityHandle::Invalid();
    const EntityHandle start = UnpackHandle(startH);
    const int startIdx = start.IsEmpty() ? -1 : rt->ResolveEntityHandle(start);
    if (!start.IsEmpty() && startIdx < 0)
        return EntityHandle::Invalid();
    const int found = rt->GetHost().FindEntityInSphere(startIdx, center, radius);
    return found >= 0 ? rt->MakeEntityHandle(found) : EntityHandle::Invalid();
}
void HlRadiusDamage(const Vec3Value& vecSrc, ScriptEntVars* inf, ScriptEntVars* atk, float flDamage, float flRadius,
                    int iClassIgnore, int bitsDamageType) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "RadiusDamage")) {
        const int infIdx = inf != nullptr ? rt->ResolveEntityHandle(inf->GetHandle()) : -1;
        const int atkIdx = atk != nullptr ? rt->ResolveEntityHandle(atk->GetHandle()) : -1;
        rt->GetHost().RadiusDamage(vecSrc, infIdx, atkIdx, flDamage, flRadius, iClassIgnore, bitsDamageType);
    }
    if (inf != nullptr)
        inf->Release();
    if (atk != nullptr)
        atk->Release();
}
void HlFireTargets(const std::string& targetName, const void* actH, const void* callH, int useType, float value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "FireTargets"))
        return;
    const EntityHandle act = UnpackHandle(actH);
    const EntityHandle call = UnpackHandle(callH);
    rt->GetHost().FireTargets(targetName, act.IsEmpty() ? -1 : rt->ResolveEntityHandle(act),
                              call.IsEmpty() ? -1 : rt->ResolveEntityHandle(call), useType, value);
}

void HlMessageBeginHandle(int dest, int msgType, const Vec3Value& origin, const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "MESSAGE_BEGIN"))
        return;
    if (rt->GetContextPool().IsScriptMessageOpen()) {
        rt->GetHost().LogWarning("[hl_as][net] Rejected nested MESSAGE_BEGIN");
        return;
    }
    const EntityHandle eh = UnpackHandle(h);
    const int idx = eh.IsEmpty() ? -1 : rt->ResolveEntityHandle(eh);
    const bool useOrigin = (origin.x != 0.0f || origin.y != 0.0f || origin.z != 0.0f);
    if (rt->GetHost().MessageBegin(dest, msgType, useOrigin ? &origin : nullptr, idx)) {
        rt->GetContextPool().SetScriptMessageOpen(true);
    }
}
void HlMessageBeginEntVars(int dest, int msgType, const Vec3Value& origin, ScriptEntVars* ent) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "MESSAGE_BEGIN")) {
        if (rt->GetContextPool().IsScriptMessageOpen()) {
            rt->GetHost().LogWarning("[hl_as][net] Rejected nested MESSAGE_BEGIN");
        } else {
            const int idx = ent != nullptr ? rt->ResolveEntityHandle(ent->GetHandle()) : -1;
            const bool useOrigin = (origin.x != 0.0f || origin.y != 0.0f || origin.z != 0.0f);
            if (rt->GetHost().MessageBegin(dest, msgType, useOrigin ? &origin : nullptr, idx)) {
                rt->GetContextPool().SetScriptMessageOpen(true);
            }
        }
    }
    if (ent != nullptr)
        ent->Release();
}
void HlWriteByte(int v) {
    if (ScriptRuntime* rt = GetActiveRuntime(); rt != nullptr && rt->GetContextPool().IsScriptMessageOpen())
        rt->GetHost().WriteByte(v);
}
void HlWriteChar(int v) {
    if (ScriptRuntime* rt = GetActiveRuntime(); rt != nullptr && rt->GetContextPool().IsScriptMessageOpen())
        rt->GetHost().WriteChar(v);
}
void HlWriteShort(int v) {
    if (ScriptRuntime* rt = GetActiveRuntime(); rt != nullptr && rt->GetContextPool().IsScriptMessageOpen())
        rt->GetHost().WriteShort(v);
}
void HlWriteLong(int v) {
    if (ScriptRuntime* rt = GetActiveRuntime(); rt != nullptr && rt->GetContextPool().IsScriptMessageOpen())
        rt->GetHost().WriteLong(v);
}
void HlWriteAngle(float v) {
    if (ScriptRuntime* rt = GetActiveRuntime(); rt != nullptr && rt->GetContextPool().IsScriptMessageOpen())
        rt->GetHost().WriteAngle(v);
}
void HlWriteCoord(float v) {
    if (ScriptRuntime* rt = GetActiveRuntime(); rt != nullptr && rt->GetContextPool().IsScriptMessageOpen())
        rt->GetHost().WriteCoord(v);
}
void HlWriteString(const std::string& v) {
    if (ScriptRuntime* rt = GetActiveRuntime(); rt != nullptr && rt->GetContextPool().IsScriptMessageOpen())
        rt->GetHost().WriteString(v);
}
void HlWriteEntity(int v) {
    if (ScriptRuntime* rt = GetActiveRuntime(); rt != nullptr && rt->GetContextPool().IsScriptMessageOpen())
        rt->GetHost().WriteEntity(v);
}
void HlMessageEnd() {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return;
    if (!rt->GetContextPool().IsScriptMessageOpen()) {
        rt->GetHost().LogWarning("[hl_as][net] Ignored MESSAGE_END with no active MESSAGE_BEGIN");
        return;
    }
    rt->GetContextPool().SetScriptMessageOpen(false);
    rt->GetHost().MessageEnd();
}

float HlDotProduct(const Vec3Value& a, const Vec3Value& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
float HlSqrtf(float x) noexcept {
    return std::sqrt(x);
}
float HlSinf(float x) noexcept {
    return std::sin(x);
}
float HlCosf(float x) noexcept {
    return std::cos(x);
}
float HlFabsf(float x) noexcept {
    return std::fabs(x);
}
float HlAtan2f(float y, float x) noexcept {
    return std::atan2(y, x);
}

bool NativeEntityIsBSPModel(const void* h) {
    return EngineIsEntityBSPModel(h);
}
bool NativeEntityIsPlayer(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().EntityIsPlayer(idx);
}
int NativeEntityTakeHealth(const void* h, float amt, int bits) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBaseEntity::TakeHealth"))
        return 0;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().EntityTakeHealth(idx, amt, bits) : 0;
}
int NativeEntityGiveAmmo(const void* h, int count, const std::string& name, int maxAmmo) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBaseEntity::GiveAmmo"))
        return -1;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().EntityGiveAmmo(idx, count, name, maxAmmo) : -1;
}
void NativeEntityTraceAttack(const void* h, ScriptEntVars* atk, float dmg, const Vec3Value& dir,
                             const ScriptTraceResult& tr, int bits) {
    EngineTraceAttack(h, atk, dmg, dir, tr, bits);
}
void NativeEntityUse(const void* h, const void* actH, const void* callH, int useType, float value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBaseEntity::Use"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx < 0)
        return;
    const EntityHandle act = UnpackHandle(actH);
    const EntityHandle call = UnpackHandle(callH);
    rt->GetHost().EntityUse(idx, act.IsEmpty() ? -1 : rt->ResolveEntityHandle(act),
                            call.IsEmpty() ? -1 : rt->ResolveEntityHandle(call), useType, value);
}
void NativeEntityTouch(const void* h, const void* otherH) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBaseEntity::Touch"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    const int oidx = rt->ResolveEntityHandle(UnpackHandle(otherH));
    if (idx >= 0 && oidx >= 0)
        rt->GetHost().EntityTouch(idx, oidx);
}
void NativeEntitySubUseTargets(const void* h, const void* actH, int useType, float value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBaseEntity::SubUseTargets"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx < 0)
        return;
    const EntityHandle act = UnpackHandle(actH);
    rt->GetHost().EntitySubUseTargets(idx, act.IsEmpty() ? -1 : rt->ResolveEntityHandle(act), useType, value);
}
int NativeEntityObjectCaps(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().EntityObjectCaps(idx) : 0;
}

Vec3Value NativePlayerGetAutoaimVector(const void* h, float delta) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetAutoaimVector(idx, delta) : Vec3Value{};
}
Vec3Value NativePlayerFireBulletsPlayer(const void* h, asUINT shots, const Vec3Value& src, const Vec3Value& dir,
                                        const Vec3Value& spread, float dist, int bulletType, int tracerFreq, int dmg,
                                        ScriptEntVars* atk, int sharedRand) {
    Vec3Value out = dir;
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayer::FireBulletsPlayer")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        const int atkIdx = atk != nullptr ? rt->ResolveEntityHandle(atk->GetHandle()) : -1;
        if (idx >= 0) {
            out = rt->GetHost().PlayerFireBulletsPlayer(idx, shots, src, dir, spread, dist, bulletType, tracerFreq, dmg,
                                                        atkIdx, sharedRand);
        }
    }
    if (atk != nullptr)
        atk->Release();
    return out;
}
void NativePlayerSetSuitUpdate(const void* h, const std::string& name, bool fgroup, int noRepeat) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBasePlayer::SetSuitUpdate"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().PlayerSetSuitUpdate(idx, name, fgroup, noRepeat);
}
float NativePlayerGetNextAttack(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetNextAttack(idx) : 0.0f;
}
int NativePlayerGetWeaponVolume(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetWeaponVolume(idx) : 0;
}
int NativePlayerGetWeaponFlash(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetWeaponFlash(idx) : 0;
}
void NativePlayerSetWeaponFlash(const void* h, int val) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayer::m_iWeaponFlash")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().PlayerSetWeaponFlash(idx, val);
    }
}
int NativePlayerGetExtraSoundTypes(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetExtraSoundTypes(idx) : 0;
}
void NativePlayerSetExtraSoundTypes(const void* h, int val) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayer::m_iExtraSoundTypes")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().PlayerSetExtraSoundTypes(idx, val);
    }
}
int NativePlayerGetButtonPressed(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetButtonPressed(idx) : 0;
}
int NativePlayerGetButtonLast(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetButtonLast(idx) : 0;
}
int NativePlayerGetButtonReleased(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetButtonReleased(idx) : 0;
}
asUINT NativePlayerGetRandomSeed(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? static_cast<asUINT>(rt->GetHost().PlayerGetRandomSeed(idx)) : 0u;
}
PlayerAmmoArrayValue NativePlayerGetAmmoArray(const void* h) {
    return PlayerAmmoArrayValue{UnpackHandle(h)};
}
int NativePlayerGetAmmo(const void* h, int ammoIdx) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().PlayerGetAmmo(idx, ammoIdx) : 0;
}
void NativePlayerSetAmmo(const void* h, int ammoIdx, int count) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayer::SetAmmo")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().PlayerSetAmmo(idx, ammoIdx, count);
    }
}

void NativeWeaponPlayEmptySound(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::PlayEmptySound")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponPlayEmptySound(idx);
    }
}
void NativeWeaponResetEmptySound(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::ResetEmptySound")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponResetEmptySound(idx);
    }
}
int NativeWeaponGetId(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().WeaponGetId(idx) : 0;
}
void NativeWeaponSetId(const void* h, int v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerItem::m_iId")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSetId(idx, v);
    }
}
int NativeWeaponGetPrimaryAmmoType(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().WeaponGetPrimaryAmmoType(idx) : 0;
}
void NativeWeaponSetPrimaryAmmoType(const void* h, int v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::m_iPrimaryAmmoType")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSetPrimaryAmmoType(idx, v);
    }
}
int NativeWeaponGetClip(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().WeaponGetClip(idx) : -1;
}
void NativeWeaponSetClip(const void* h, int v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::m_iClip")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSetClip(idx, v);
    }
}
int NativeWeaponGetDefaultAmmo(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().WeaponGetDefaultAmmo(idx) : 0;
}
void NativeWeaponSetDefaultAmmo(const void* h, int v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::m_iDefaultAmmo")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSetDefaultAmmo(idx, v);
    }
}
bool NativeWeaponGetFireOnEmpty(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 && rt->GetHost().WeaponGetFireOnEmpty(idx);
}
void NativeWeaponSetFireOnEmpty(const void* h, bool v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::m_fFireOnEmpty")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSetFireOnEmpty(idx, v);
    }
}
float NativeWeaponGetNextPrimaryAttack(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().WeaponGetNextPrimaryAttack(idx) : 0.0f;
}
void NativeWeaponSetNextPrimaryAttack(const void* h, float v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::m_flNextPrimaryAttack")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSetNextPrimaryAttack(idx, v);
    }
}
float NativeWeaponGetNextSecondaryAttack(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().WeaponGetNextSecondaryAttack(idx) : 0.0f;
}
void NativeWeaponSetNextSecondaryAttack(const void* h, float v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::m_flNextSecondaryAttack")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSetNextSecondaryAttack(idx, v);
    }
}
float NativeWeaponGetTimeWeaponIdle(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    const int idx = rt != nullptr ? rt->ResolveEntityHandle(UnpackHandle(h)) : -1;
    return idx >= 0 ? rt->GetHost().WeaponGetTimeWeaponIdle(idx) : 0.0f;
}
void NativeWeaponSetTimeWeaponIdle(const void* h, float v) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerWeapon::m_flTimeWeaponIdle")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().WeaponSetTimeWeaponIdle(idx, v);
    }
}
void NativeItemCallBaseSpawn(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CItem::Spawn")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().ItemCallBaseSpawn(idx);
    }
}
void NativeItemRespawn(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CItem::Respawn")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().ItemRespawn(idx);
    }
}
void NativeAmmoCallBaseSpawn(const void* h) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "CBasePlayerAmmo::Spawn")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
        if (idx >= 0)
            rt->GetHost().AmmoCallBaseSpawn(idx);
    }
}
bool NativeAmmoCallBaseAddAmmo(const void* h, const void* otherH) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "CBasePlayerAmmo::AddAmmo"))
        return false;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    const int oidx = rt->ResolveEntityHandle(UnpackHandle(otherH));
    return idx >= 0 && oidx >= 0 && rt->GetHost().AmmoCallBaseAddAmmo(idx, oidx);
}

} // namespace ai_bindings_detail
using namespace ai_bindings_detail;

int RegisterAiBindings(asIScriptEngine& engine, std::string& outError) {
    int rc = 0;

    rc = CheckRc(
        engine.RegisterObjectType("Task", sizeof(TaskValue), asOBJ_VALUE | asOBJ_POD | asGetTypeTraits<TaskValue>()),
        "Task", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("Task", asBEHAVE_CONSTRUCT, "void f()", asFUNCTION(ConstructTask),
                                                asCALL_CDECL_OBJLAST),
                 "Task::ctor", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("Task", asBEHAVE_CONSTRUCT, "void f(int, float)",
                                                asFUNCTION(ConstructTaskArgs), asCALL_CDECL_OBJLAST),
                 "Task::ctor(int,float)", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("Task", asBEHAVE_CONSTRUCT, "void f(const Task &in)",
                                                asFUNCTION(CopyConstructTask), asCALL_CDECL_OBJLAST),
                 "Task::copy", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("Task", "int iTask", asOFFSET(TaskValue, iTask)), "Task::iTask",
                 outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("Task", "float flData", asOFFSET(TaskValue, flData)), "Task::flData",
                 outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterObjectType("TraceResult", sizeof(ScriptTraceResult),
                                           asOBJ_VALUE | asOBJ_POD | asGetTypeTraits<ScriptTraceResult>()),
                 "TraceResult", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("TraceResult", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructTraceResult), asCALL_CDECL_OBJLAST),
                 "TraceResult::ctor", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("TraceResult", asBEHAVE_CONSTRUCT, "void f(const TraceResult &in)",
                                                asFUNCTION(CopyConstructTraceResult), asCALL_CDECL_OBJLAST),
                 "TraceResult::copy", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("TraceResult", "bool fAllSolid", asOFFSET(ScriptTraceResult, fAllSolid)),
                 "TraceResult::fAllSolid", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterObjectProperty("TraceResult", "bool fStartSolid", asOFFSET(ScriptTraceResult, fStartSolid)),
        "TraceResult::fStartSolid", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("TraceResult", "bool fInOpen", asOFFSET(ScriptTraceResult, fInOpen)),
                 "TraceResult::fInOpen", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("TraceResult", "bool fInWater", asOFFSET(ScriptTraceResult, fInWater)),
                 "TraceResult::fInWater", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterObjectProperty("TraceResult", "float flFraction", asOFFSET(ScriptTraceResult, flFraction)),
        "TraceResult::flFraction", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterObjectProperty("TraceResult", "Vector vecEndPos", asOFFSET(ScriptTraceResult, vecEndPos)),
        "TraceResult::vecEndPos", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("TraceResult", "Vector vecPlaneNormal",
                                               asOFFSET(ScriptTraceResult, vecPlaneNormal)),
                 "TraceResult::vecPlaneNormal", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("TraceResult", "EHANDLE pHit", asOFFSET(ScriptTraceResult, pHit)),
                 "TraceResult::pHit", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("TraceResult", "int iHitgroup", asOFFSET(ScriptTraceResult, iHitgroup)),
                 "TraceResult::iHitgroup", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterObjectType("MonsterEvent", sizeof(ScriptMonsterEvent),
                                           asOBJ_VALUE | asGetTypeTraits<ScriptMonsterEvent>()),
                 "MonsterEvent", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("MonsterEvent", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructMonsterEvent), asCALL_CDECL_OBJLAST),
                 "MonsterEvent::ctor", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("MonsterEvent", asBEHAVE_CONSTRUCT, "void f(const MonsterEvent &in)",
                                                asFUNCTION(CopyConstructMonsterEvent), asCALL_CDECL_OBJLAST),
                 "MonsterEvent::copy", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("MonsterEvent", asBEHAVE_DESTRUCT, "void f()",
                                                asFUNCTION(DestructMonsterEvent), asCALL_CDECL_OBJLAST),
                 "MonsterEvent::dtor", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("MonsterEvent", "MonsterEvent &opAssign(const MonsterEvent &in)",
                                             asFUNCTION(AssignMonsterEvent), asCALL_CDECL_OBJLAST),
                 "MonsterEvent::opAssign", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("MonsterEvent", "int eventId", asOFFSET(ScriptMonsterEvent, eventId)),
                 "MonsterEvent::eventId", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("MonsterEvent", "string options", asOFFSET(ScriptMonsterEvent, options)),
                 "MonsterEvent::options", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterObjectType("SoundInfo", sizeof(ScriptSoundInfo),
                                           asOBJ_VALUE | asOBJ_POD | asGetTypeTraits<ScriptSoundInfo>()),
                 "SoundInfo", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("SoundInfo", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructSoundInfo), asCALL_CDECL_OBJLAST),
                 "SoundInfo::ctor", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("SoundInfo", asBEHAVE_CONSTRUCT, "void f(const SoundInfo &in)",
                                                asFUNCTION(CopyConstructSoundInfo), asCALL_CDECL_OBJLAST),
                 "SoundInfo::copy", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("SoundInfo", "bool valid", asOFFSET(ScriptSoundInfo, valid)),
                 "SoundInfo::valid", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("SoundInfo", "Vector origin", asOFFSET(ScriptSoundInfo, origin)),
                 "SoundInfo::origin", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("SoundInfo", "int type", asOFFSET(ScriptSoundInfo, type)),
                 "SoundInfo::type", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("SoundInfo", "int volume", asOFFSET(ScriptSoundInfo, volume)),
                 "SoundInfo::volume", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(
        engine.RegisterObjectType("ItemInfo", sizeof(ScriptItemInfo), asOBJ_VALUE | asGetTypeTraits<ScriptItemInfo>()),
        "ItemInfo", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("ItemInfo", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructItemInfo), asCALL_CDECL_OBJLAST),
                 "ItemInfo::ctor", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("ItemInfo", asBEHAVE_CONSTRUCT, "void f(const ItemInfo &in)",
                                                asFUNCTION(CopyConstructItemInfo), asCALL_CDECL_OBJLAST),
                 "ItemInfo::copy", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("ItemInfo", asBEHAVE_DESTRUCT, "void f()", asFUNCTION(DestructItemInfo),
                                                asCALL_CDECL_OBJLAST),
                 "ItemInfo::dtor", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("ItemInfo", "ItemInfo &opAssign(const ItemInfo &in)",
                                             asFUNCTION(AssignItemInfo), asCALL_CDECL_OBJLAST),
                 "ItemInfo::opAssign", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "string pszName", asOFFSET(ScriptItemInfo, pszName)),
                 "ItemInfo::pszName", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "string pszAmmo1", asOFFSET(ScriptItemInfo, pszAmmo1)),
                 "ItemInfo::pszAmmo1", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "int iMaxAmmo1", asOFFSET(ScriptItemInfo, iMaxAmmo1)),
                 "ItemInfo::iMaxAmmo1", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "string pszAmmo2", asOFFSET(ScriptItemInfo, pszAmmo2)),
                 "ItemInfo::pszAmmo2", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "int iMaxAmmo2", asOFFSET(ScriptItemInfo, iMaxAmmo2)),
                 "ItemInfo::iMaxAmmo2", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "int iMaxClip", asOFFSET(ScriptItemInfo, iMaxClip)),
                 "ItemInfo::iMaxClip", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "int iSlot", asOFFSET(ScriptItemInfo, iSlot)),
                 "ItemInfo::iSlot", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "int iPosition", asOFFSET(ScriptItemInfo, iPosition)),
                 "ItemInfo::iPosition", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "int iId", asOFFSET(ScriptItemInfo, iId)), "ItemInfo::iId",
                 outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "int iWeight", asOFFSET(ScriptItemInfo, iWeight)),
                 "ItemInfo::iWeight", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("ItemInfo", "int iFlags", asOFFSET(ScriptItemInfo, iFlags)),
                 "ItemInfo::iFlags", outError);
    if (rc < 0)
        return rc;

    auto reg = [&](const char* decl, asSFuncPtr fn, const char* name) -> bool {
        rc = CheckRc(engine.RegisterGlobalFunction(decl, fn, asCALL_CDECL), name, outError);
        return rc >= 0;
    };

    rc = CheckRc(engine.RegisterObjectType("PlayerAmmoArray", sizeof(PlayerAmmoArrayValue),
                                           asOBJ_VALUE | asOBJ_POD | asGetTypeTraits<PlayerAmmoArrayValue>()),
                 "PlayerAmmoArray", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("PlayerAmmoArray", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructPlayerAmmoArray), asCALL_CDECL_OBJLAST),
                 "PlayerAmmoArray::ctor", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("PlayerAmmoArray", asBEHAVE_CONSTRUCT,
                                                "void f(const PlayerAmmoArray &in)",
                                                asFUNCTION(CopyConstructPlayerAmmoArray), asCALL_CDECL_OBJLAST),
                 "PlayerAmmoArray::copy", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("PlayerAmmoArray", "int get_opIndex(int) const property",
                                             asFUNCTION(PlayerAmmoGetAt), asCALL_CDECL_OBJFIRST),
                 "PlayerAmmoArray::get_opIndex", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("PlayerAmmoArray", "void set_opIndex(int, int) property",
                                             asFUNCTION(PlayerAmmoSetAt), asCALL_CDECL_OBJFIRST),
                 "PlayerAmmoArray::set_opIndex", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterObjectType("CGameRules", 0, asOBJ_REF | asOBJ_NOCOUNT), "type CGameRules", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "bool IsMultiplayer() const",
                                             asFUNCTION(GameRulesIsMultiplayer), asCALL_CDECL_OBJFIRST),
                 "CGameRules::IsMultiplayer", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "bool IsDeathmatch() const",
                                             asFUNCTION(GameRulesIsDeathmatch), asCALL_CDECL_OBJFIRST),
                 "CGameRules::IsDeathmatch", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "bool IsTeamplay() const", asFUNCTION(GameRulesIsTeamplay),
                                             asCALL_CDECL_OBJFIRST),
                 "CGameRules::IsTeamplay", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "bool IsCoOp() const", asFUNCTION(GameRulesIsCoOp),
                                             asCALL_CDECL_OBJFIRST),
                 "CGameRules::IsCoOp", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "int ItemShouldRespawn(const EHANDLE &in)",
                                             asFUNCTION(GameRulesItemShouldRespawn), asCALL_CDECL_OBJFIRST),
                 "CGameRules::ItemShouldRespawn", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "float FlItemRespawnTime(const EHANDLE &in)",
                                             asFUNCTION(GameRulesFlItemRespawnTime), asCALL_CDECL_OBJFIRST),
                 "CGameRules::FlItemRespawnTime", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "Vector VecItemRespawnSpot(const EHANDLE &in)",
                                             asFUNCTION(GameRulesVecItemRespawnSpot), asCALL_CDECL_OBJFIRST),
                 "CGameRules::VecItemRespawnSpot", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "int WeaponShouldRespawn(const EHANDLE &in)",
                                             asFUNCTION(GameRulesWeaponShouldRespawn), asCALL_CDECL_OBJFIRST),
                 "CGameRules::WeaponShouldRespawn", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules", "float FlWeaponRespawnTime(const EHANDLE &in)",
                                             asFUNCTION(GameRulesFlWeaponRespawnTime), asCALL_CDECL_OBJFIRST),
                 "CGameRules::FlWeaponRespawnTime", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CGameRules",
                                             "bool CanHavePlayerItem(const EHANDLE &in, const EHANDLE &in)",
                                             asFUNCTION(GameRulesCanHavePlayerItem), asCALL_CDECL_OBJFIRST),
                 "CGameRules::CanHavePlayerItem", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterGlobalProperty("CGameRules g_pGameRules", &g_gameRulesInstance), "global g_pGameRules",
                 outError);
    if (rc < 0)
        return rc;
    rc =
        CheckRc(engine.RegisterGlobalProperty("const Vector g_vecZero", &g_vecZeroValue), "global g_vecZero", outError);
    if (rc < 0)
        return rc;
#define HL_USERMSG(symbolName, wireName)                                                                               \
    rc = CheckRc(engine.RegisterGlobalProperty("const int " #symbolName, &g_val_##symbolName), #symbolName, outError); \
    if (rc < 0)                                                                                                        \
        return rc;
#include "scripting/hl1/hl1_usermsgs.def"

    if (!reg("int REG_USER_MSG(const string &in, int)", asFUNCTION(HlRegUserMsg), "REG_USER_MSG") ||
        !reg("int GetUserMsgId(const string &in)", asFUNCTION(HlGetUserMsgId), "GetUserMsgId")) {
        return rc;
    }

    if (!reg("int PRECACHE_MODEL(const string &in)", asFUNCTION(EnginePrecacheModel), "PRECACHE_MODEL") ||
        !reg("int PRECACHE_SOUND(const string &in)", asFUNCTION(EnginePrecacheSound), "PRECACHE_SOUND") ||
        !reg("uint PRECACHE_EVENT(int, const string &in)", asFUNCTION(EnginePrecacheEvent), "PRECACHE_EVENT") ||
        !reg("void SET_MODEL(const EHANDLE &in, const string &in)", asFUNCTION(EngineSetModel), "SET_MODEL") ||
        !reg("void UTIL_SetSize(const EHANDLE &in, const Vector &in, const Vector &in)", asFUNCTION(EngineSetSize),
             "UTIL_SetSize") ||
        !reg("void UTIL_SetOrigin(const EHANDLE &in, const Vector &in)", asFUNCTION(EngineSetOrigin),
             "UTIL_SetOrigin") ||
        !reg("void UTIL_Remove(const EHANDLE &in)", asFUNCTION(HlUtilRemove), "UTIL_Remove") ||
        !reg("void EMIT_SOUND(const EHANDLE &in, int, const string &in, float, float, int = 0, int = 100)",
             asFUNCTION(EngineEmitSound), "EMIT_SOUND") ||
        !reg("void EMIT_SOUND_DYN(const EHANDLE &in, int, const string &in, float, float, int, int)",
             asFUNCTION(EngineEmitSound), "EMIT_SOUND_DYN") ||
        !reg("void STOP_SOUND(const EHANDLE &in, int, const string &in)", asFUNCTION(HlStopSound), "STOP_SOUND") ||
        !reg("void EMIT_SOUND_SUIT(const EHANDLE &in, const string &in)", asFUNCTION(HlEmitSoundSuit),
             "EMIT_SOUND_SUIT") ||
        !reg("void PLAY_SENTENCE(const EHANDLE &in, const string &in, float, float, int = 0, int = 100)",
             asFUNCTION(EnginePlaySentence), "PLAY_SENTENCE") ||
        !reg("void InsertSound(int, const Vector &in, int, float)", asFUNCTION(EngineInsertSound), "InsertSound") ||
        !reg("int RANDOM_LONG(int, int)", asFUNCTION(EngineRandomLong), "RANDOM_LONG") ||
        !reg("float RANDOM_FLOAT(float, float)", asFUNCTION(EngineRandomFloat), "RANDOM_FLOAT") ||
        !reg("float UTIL_SharedRandomFloat(uint, float, float)", asFUNCTION(HlSharedRandomFloat),
             "UTIL_SharedRandomFloat") ||
        !reg("int UTIL_SharedRandomLong(uint, int, int)", asFUNCTION(HlSharedRandomLong), "UTIL_SharedRandomLong") ||
        !reg("void UTIL_MakeVectors(const Vector &in)", asFUNCTION(EngineMakeVectors), "UTIL_MakeVectors") ||
        !reg("void UTIL_MakeAimVectors(const Vector &in)", asFUNCTION(EngineMakeAimVectors), "UTIL_MakeAimVectors") ||
        !reg("float UTIL_VecToYaw(const Vector &in)", asFUNCTION(EngineVecToYaw), "UTIL_VecToYaw") ||
        !reg("Vector UTIL_VecToAngles(const Vector &in)", asFUNCTION(EngineVectorAngles), "UTIL_VecToAngles") ||
        !reg("void UTIL_TraceLine(const Vector &in, const Vector &in, int, const EHANDLE &in, TraceResult &out)",
             asFUNCTION(EngineTraceLine), "UTIL_TraceLine") ||
        !reg("void UTIL_TraceHull(const Vector &in, const Vector &in, int, int, const EHANDLE &in, TraceResult &out)",
             asFUNCTION(EngineTraceHull), "UTIL_TraceHull") ||
        !reg("Vector UTIL_VecCheckThrow(const EHANDLE &in, const Vector &in, const Vector &in, float, float = 1.0f)",
             asFUNCTION(EngineVecCheckThrow), "UTIL_VecCheckThrow") ||
        !reg("Vector UTIL_VecCheckToss(const EHANDLE &in, const Vector &in, const Vector &in, float = 1.0f)",
             asFUNCTION(EngineVecCheckToss), "UTIL_VecCheckToss") ||
        !reg("int DROP_TO_FLOOR(const EHANDLE &in)", asFUNCTION(EngineDropToFloor), "DROP_TO_FLOOR") ||
        !reg("EHANDLE DropItem(const EHANDLE &in, const string &in, const Vector &in, const Vector &in)",
             asFUNCTION(EngineDropItem), "DropItem") ||
        !reg("void UTIL_BloodDrips(const Vector &in, const Vector &in, int, int)", asFUNCTION(EngineBloodDrips),
             "UTIL_BloodDrips") ||
        !reg("void UTIL_Ricochet(const Vector &in, float)", asFUNCTION(EngineRicochet), "UTIL_Ricochet") ||
        !reg("void EjectBrass(const Vector &in, const Vector &in, float, int, int)", asFUNCTION(EngineEjectBrass),
             "EjectBrass") ||
        !reg("void ClearMultiDamage()", asFUNCTION(EngineClearMultiDamage), "ClearMultiDamage") ||
        !reg("void ApplyMultiDamage(entvars_t@, entvars_t@)", asFUNCTION(EngineApplyMultiDamage), "ApplyMultiDamage") ||
        !reg("EHANDLE ShootTimedGrenade(const EHANDLE &in, const Vector &in, const Vector &in, float)",
             asFUNCTION(EngineShootTimedGrenade), "ShootTimedGrenade") ||
        !reg("EHANDLE ShootContactGrenade(const EHANDLE &in, const Vector &in, const Vector &in)",
             asFUNCTION(EngineShootContactGrenade), "ShootContactGrenade") ||
        !reg("void PLAYBACK_EVENT_FULL(int, const EHANDLE &in, uint, float, const Vector &in, const Vector &in, "
             "float, float, int, int, int, int)",
             asFUNCTION(EnginePlaybackEvent), "PLAYBACK_EVENT_FULL") ||
        !reg("void DecalGunshot(const TraceResult &in, int)", asFUNCTION(EngineDecalGunshot), "DecalGunshot") ||
        !reg("float TEXTURETYPE_PlaySound(const TraceResult &in, const Vector &in, const Vector &in, int)",
             asFUNCTION(EngineTextureTypePlaySound), "TEXTURETYPE_PlaySound") ||
        !reg("float UTIL_WeaponTimeBase()", asFUNCTION(EngineWeaponTimeBase), "UTIL_WeaponTimeBase") ||
        !reg("EHANDLE UTIL_FindEntityByClassname(const EHANDLE &in, const string &in)",
             asFUNCTION(HlFindEntityByClassname), "UTIL_FindEntityByClassname") ||
        !reg("EHANDLE UTIL_FindEntityByString(const EHANDLE &in, const string &in, const string &in)",
             asFUNCTION(HlFindEntityByString), "UTIL_FindEntityByString") ||
        !reg("EHANDLE UTIL_FindEntityInSphere(const EHANDLE &in, const Vector &in, float)",
             asFUNCTION(HlFindEntityInSphere), "UTIL_FindEntityInSphere") ||
        !reg("void RadiusDamage(const Vector &in, entvars_t@, entvars_t@, float, float, int, int)",
             asFUNCTION(HlRadiusDamage), "RadiusDamage") ||
        !reg("void FireTargets(const string &in, const EHANDLE &in, const EHANDLE &in, int, float)",
             asFUNCTION(HlFireTargets), "FireTargets") ||
        !reg("void MESSAGE_BEGIN(int, int, const Vector &in, const EHANDLE &in)", asFUNCTION(HlMessageBeginHandle),
             "MESSAGE_BEGIN(EHANDLE)") ||
        !reg("void MESSAGE_BEGIN(int, int, const Vector &in, entvars_t@)", asFUNCTION(HlMessageBeginEntVars),
             "MESSAGE_BEGIN(entvars_t)") ||
        !reg("void WRITE_BYTE(int)", asFUNCTION(HlWriteByte), "WRITE_BYTE") ||
        !reg("void WRITE_CHAR(int)", asFUNCTION(HlWriteChar), "WRITE_CHAR") ||
        !reg("void WRITE_SHORT(int)", asFUNCTION(HlWriteShort), "WRITE_SHORT") ||
        !reg("void WRITE_LONG(int)", asFUNCTION(HlWriteLong), "WRITE_LONG") ||
        !reg("void WRITE_ANGLE(float)", asFUNCTION(HlWriteAngle), "WRITE_ANGLE") ||
        !reg("void WRITE_COORD(float)", asFUNCTION(HlWriteCoord), "WRITE_COORD") ||
        !reg("void WRITE_STRING(const string &in)", asFUNCTION(HlWriteString), "WRITE_STRING") ||
        !reg("void WRITE_ENTITY(int)", asFUNCTION(HlWriteEntity), "WRITE_ENTITY") ||
        !reg("void MESSAGE_END()", asFUNCTION(HlMessageEnd), "MESSAGE_END") ||
        !reg("float DotProduct(const Vector &in, const Vector &in)", asFUNCTION(HlDotProduct), "DotProduct") ||
        !reg("float sqrtf(float)", asFUNCTION(HlSqrtf), "sqrtf") ||
        !reg("float sinf(float)", asFUNCTION(HlSinf), "sinf") ||
        !reg("float cosf(float)", asFUNCTION(HlCosf), "cosf") ||
        !reg("float fabsf(float)", asFUNCTION(HlFabsf), "fabsf") ||
        !reg("float atan2f(float, float)", asFUNCTION(HlAtan2f), "atan2f")) {
        return rc;
    }

    {
        ScopedNamespace ns(engine, "AI");
        if (!reg("int RegisterSchedule(const string &in, array<Task>@, int, int)", asFUNCTION(AiRegisterSchedule),
                 "AI::RegisterSchedule") ||
            !reg("void GetBestSound(const EHANDLE &in, SoundInfo &out)", asFUNCTION(AiGetBestSound),
                 "AI::GetBestSound")) {
            return rc;
        }
    }

    {
        ScopedAccessMask mask(engine, kAccessInternal);
        ScopedNamespace ns(engine, "__hl_native");
        if (!reg("void Entity_FireBullets(const EHANDLE &in, uint, const Vector &in, const Vector &in, const Vector "
                 "&in, float, int, int, int, entvars_t@)",
                 asFUNCTION(NativeEntityFireBullets), "__hl_native::Entity_FireBullets") ||
            !reg("Vector Entity_Center(const EHANDLE &in)", asFUNCTION(NativeEntityCenter),
                 "__hl_native::Entity_Center") ||
            !reg("Vector Entity_EyePosition(const EHANDLE &in)", asFUNCTION(NativeEntityEyePosition),
                 "__hl_native::Entity_EyePosition") ||
            !reg("bool Entity_FVisibleVec(const EHANDLE &in, const Vector &in)", asFUNCTION(NativeEntityFVisibleVec),
                 "__hl_native::Entity_FVisibleVec") ||
            !reg("bool Entity_FInViewConeVec(const EHANDLE &in, const Vector &in)",
                 asFUNCTION(NativeEntityFInViewConeVec), "__hl_native::Entity_FInViewConeVec") ||
            !reg("void Anim_SetBodygroup(const EHANDLE &in, int, int)", asFUNCTION(NativeAnimSetBodygroup),
                 "__hl_native::Anim_SetBodygroup") ||
            !reg("int Anim_GetBodygroup(const EHANDLE &in, int)", asFUNCTION(NativeAnimGetBodygroup),
                 "__hl_native::Anim_GetBodygroup") ||
            !reg("void Anim_GetAttachment(const EHANDLE &in, int, Vector &out, Vector &out)",
                 asFUNCTION(NativeAnimGetAttachment), "__hl_native::Anim_GetAttachment") ||
            !reg("int Anim_LookupActivity(const EHANDLE &in, int)", asFUNCTION(NativeAnimLookupActivity),
                 "__hl_native::Anim_LookupActivity") ||
            !reg("void Anim_ResetSequenceInfo(const EHANDLE &in)", asFUNCTION(NativeAnimResetSequenceInfo),
                 "__hl_native::Anim_ResetSequenceInfo") ||
            !reg("float Anim_SetBoneController(const EHANDLE &in, int, float)", asFUNCTION(NativeAnimSetBoneController),
                 "__hl_native::Anim_SetBoneController") ||
            !reg("void Monster_Init(const EHANDLE &in)", asFUNCTION(NativeMonsterInit), "__hl_native::Monster_Init") ||
            !reg("void Monster_InitDead(const EHANDLE &in)", asFUNCTION(NativeMonsterInitDead),
                 "__hl_native::Monster_InitDead") ||
            !reg("bool Monster_HasConditions(const EHANDLE &in, int)", asFUNCTION(NativeMonsterHasConditions),
                 "__hl_native::Monster_HasConditions") ||
            !reg("void Monster_SetConditions(const EHANDLE &in, int)", asFUNCTION(NativeMonsterSetConditions),
                 "__hl_native::Monster_SetConditions") ||
            !reg("void Monster_ClearConditions(const EHANDLE &in, int)", asFUNCTION(NativeMonsterClearConditions),
                 "__hl_native::Monster_ClearConditions") ||
            !reg("bool Monster_HasMemory(const EHANDLE &in, int)", asFUNCTION(NativeMonsterHasMemory),
                 "__hl_native::Monster_HasMemory") ||
            !reg("void Monster_Remember(const EHANDLE &in, int)", asFUNCTION(NativeMonsterRemember),
                 "__hl_native::Monster_Remember") ||
            !reg("void Monster_Forget(const EHANDLE &in, int)", asFUNCTION(NativeMonsterForget),
                 "__hl_native::Monster_Forget") ||
            !reg("void Monster_TaskComplete(const EHANDLE &in)", asFUNCTION(NativeMonsterTaskComplete),
                 "__hl_native::Monster_TaskComplete") ||
            !reg("void Monster_TaskFail(const EHANDLE &in)", asFUNCTION(NativeMonsterTaskFail),
                 "__hl_native::Monster_TaskFail") ||
            !reg("void Monster_ChangeSchedule(const EHANDLE &in, int)", asFUNCTION(NativeMonsterChangeSchedule),
                 "__hl_native::Monster_ChangeSchedule") ||
            !reg("int Monster_GetIdealState(const EHANDLE &in)", asFUNCTION(NativeMonsterGetIdealState),
                 "__hl_native::Monster_GetIdealState") ||
            !reg("void Monster_SetIdealState(const EHANDLE &in, int)", asFUNCTION(NativeMonsterSetIdealState),
                 "__hl_native::Monster_SetIdealState") ||
            !reg("bool Monster_MovementIsComplete(const EHANDLE &in)", asFUNCTION(NativeMonsterMovementIsComplete),
                 "__hl_native::Monster_MovementIsComplete") ||
            !reg("void Monster_RouteClear(const EHANDLE &in)", asFUNCTION(NativeMonsterRouteClear),
                 "__hl_native::Monster_RouteClear") ||
            !reg("bool Monster_FRouteClear(const EHANDLE &in)", asFUNCTION(NativeMonsterFRouteClear),
                 "__hl_native::Monster_FRouteClear") ||
            !reg("void Monster_MakeIdealYaw(const EHANDLE &in, const Vector &in)",
                 asFUNCTION(NativeMonsterMakeIdealYaw), "__hl_native::Monster_MakeIdealYaw") ||
            !reg("float Monster_ChangeYaw(const EHANDLE &in, int)", asFUNCTION(NativeMonsterChangeYaw),
                 "__hl_native::Monster_ChangeYaw") ||
            !reg("bool Monster_FacingIdeal(const EHANDLE &in)", asFUNCTION(NativeMonsterFacingIdeal),
                 "__hl_native::Monster_FacingIdeal") ||
            !reg("void Monster_SpawnBlood(const EHANDLE &in, const Vector &in, int, float)",
                 asFUNCTION(NativeMonsterSpawnBlood), "__hl_native::Monster_SpawnBlood") ||
            !reg("void Monster_GetCurrentTask(const EHANDLE &in, Task &out)", asFUNCTION(NativeMonsterGetCurrentTask),
                 "__hl_native::Monster_GetCurrentTask") ||
            !reg("bool Monster_HasEnemy(const EHANDLE &in)", asFUNCTION(NativeMonsterHasEnemy),
                 "__hl_native::Monster_HasEnemy") ||
            !reg("EHANDLE Monster_GetEnemy(const EHANDLE &in)", asFUNCTION(NativeMonsterGetEnemy),
                 "__hl_native::Monster_GetEnemy") ||
            !reg("Vector Monster_GetEnemyLKP(const EHANDLE &in)", asFUNCTION(NativeMonsterGetEnemyLKP),
                 "__hl_native::Monster_GetEnemyLKP") ||
            !reg("void Monster_SetEnemyLKP(const EHANDLE &in, const Vector &in)", asFUNCTION(NativeMonsterSetEnemyLKP),
                 "__hl_native::Monster_SetEnemyLKP") ||
            !reg("int CallBase_IRelationship(const EHANDLE &in, const EHANDLE &in)",
                 asFUNCTION(NativeCallBaseIRelationship), "__hl_native::CallBase_IRelationship") ||
            !reg("void CallBase_TraceAttack(const EHANDLE &in, entvars_t@, float, const Vector &in, TraceResult &in, "
                 "int)",
                 asFUNCTION(NativeCallBaseTraceAttack), "__hl_native::CallBase_TraceAttack") ||
            !reg("void CallBase_StartTask(const EHANDLE &in, const Task &in)", asFUNCTION(NativeCallBaseStartTask),
                 "__hl_native::CallBase_StartTask") ||
            !reg("void CallBase_RunTask(const EHANDLE &in, const Task &in)", asFUNCTION(NativeCallBaseRunTask),
                 "__hl_native::CallBase_RunTask") ||
            !reg("void CallBase_HandleAnimEvent(const EHANDLE &in, const MonsterEvent &in)",
                 asFUNCTION(NativeCallBaseHandleAnimEvent), "__hl_native::CallBase_HandleAnimEvent") ||
            !reg("void CallBase_SetActivity(const EHANDLE &in, int)", asFUNCTION(NativeCallBaseSetActivity),
                 "__hl_native::CallBase_SetActivity") ||
            !reg("int CallBase_GetSchedule(const EHANDLE &in)", asFUNCTION(NativeCallBaseGetSchedule),
                 "__hl_native::CallBase_GetSchedule") ||
            !reg("int CallBase_GetScheduleOfType(const EHANDLE &in, int)", asFUNCTION(NativeCallBaseGetScheduleOfType),
                 "__hl_native::CallBase_GetScheduleOfType") ||
            !reg("void CallBase_PrescheduleThink(const EHANDLE &in)", asFUNCTION(NativeCallBasePrescheduleThink),
                 "__hl_native::CallBase_PrescheduleThink") ||
            !reg("void CallBase_GibMonster(const EHANDLE &in)", asFUNCTION(NativeCallBaseGibMonster),
                 "__hl_native::CallBase_GibMonster") ||
            !reg("bool CallBase_FCanCheckAttacks(const EHANDLE &in)", asFUNCTION(NativeCallBaseFCanCheckAttacks),
                 "__hl_native::CallBase_FCanCheckAttacks") ||
            !reg("bool CallBase_CheckMeleeAttack1(const EHANDLE &in, float, float)",
                 asFUNCTION(NativeCallBaseCheckMeleeAttack1), "__hl_native::CallBase_CheckMeleeAttack1") ||
            !reg("bool CallBase_CheckRangeAttack1(const EHANDLE &in, float, float)",
                 asFUNCTION(NativeCallBaseCheckRangeAttack1), "__hl_native::CallBase_CheckRangeAttack1") ||
            !reg("bool CallBase_CheckRangeAttack2(const EHANDLE &in, float, float)",
                 asFUNCTION(NativeCallBaseCheckRangeAttack2), "__hl_native::CallBase_CheckRangeAttack2") ||
            !reg("int CallBase_ISoundMask(const EHANDLE &in)", asFUNCTION(NativeCallBaseISoundMask),
                 "__hl_native::CallBase_ISoundMask") ||
            !reg("void CallBase_SetYawSpeed(const EHANDLE &in)", asFUNCTION(NativeCallBaseSetYawSpeed),
                 "__hl_native::CallBase_SetYawSpeed") ||
            !reg("bool Squad_InSquad(const EHANDLE &in)", asFUNCTION(NativeSquadInSquad),
                 "__hl_native::Squad_InSquad") ||
            !reg("bool Squad_IsLeader(const EHANDLE &in)", asFUNCTION(NativeSquadIsLeader),
                 "__hl_native::Squad_IsLeader") ||
            !reg("bool Squad_OccupySlot(const EHANDLE &in, int)", asFUNCTION(NativeSquadOccupySlot),
                 "__hl_native::Squad_OccupySlot") ||
            !reg("void Squad_VacateSlot(const EHANDLE &in)", asFUNCTION(NativeSquadVacateSlot),
                 "__hl_native::Squad_VacateSlot") ||
            !reg("bool Squad_NoFriendlyFire(const EHANDLE &in)", asFUNCTION(NativeSquadNoFriendlyFire),
                 "__hl_native::Squad_NoFriendlyFire") ||
            !reg("int Squad_Count(const EHANDLE &in)", asFUNCTION(NativeSquadCount), "__hl_native::Squad_Count") ||
            !reg("int Squad_Recruit(const EHANDLE &in, int, int)", asFUNCTION(NativeSquadRecruit),
                 "__hl_native::Squad_Recruit") ||
            !reg("EHANDLE Squad_MyLeader(const EHANDLE &in)", asFUNCTION(NativeSquadMyLeader),
                 "__hl_native::Squad_MyLeader") ||
            !reg("EHANDLE Squad_Member(const EHANDLE &in, int)", asFUNCTION(NativeSquadMember),
                 "__hl_native::Squad_Member") ||
            !reg("void Squad_CopyEnemy(const EHANDLE &in)", asFUNCTION(NativeSquadCopyEnemy),
                 "__hl_native::Squad_CopyEnemy") ||
            !reg("bool CallBase_KeyValue(const EHANDLE &in, const string &in, const string &in)",
                 asFUNCTION(NativeCallBaseKeyValue), "__hl_native::CallBase_KeyValue") ||
            !reg("void Weapon_FallInit(const EHANDLE &in)", asFUNCTION(NativeWeaponFallInit),
                 "__hl_native::Weapon_FallInit") ||
            !reg("EHANDLE Weapon_GetPlayer(const EHANDLE &in)", asFUNCTION(NativeWeaponGetPlayer),
                 "__hl_native::Weapon_GetPlayer") ||
            !reg("bool Weapon_DefaultDeploy(const EHANDLE &in, const string &in, const string &in, int, const string "
                 "&in, int, int)",
                 asFUNCTION(NativeWeaponDefaultDeploy), "__hl_native::Weapon_DefaultDeploy") ||
            !reg("bool Weapon_DefaultReload(const EHANDLE &in, int, int, float, int)",
                 asFUNCTION(NativeWeaponDefaultReload), "__hl_native::Weapon_DefaultReload") ||
            !reg("void Weapon_SendWeaponAnim(const EHANDLE &in, int, int, int)", asFUNCTION(NativeWeaponSendAnim),
                 "__hl_native::Weapon_SendWeaponAnim") ||
            !reg("float Weapon_GetNextAttackDelay(const EHANDLE &in, float)",
                 asFUNCTION(NativeWeaponGetNextAttackDelay), "__hl_native::Weapon_GetNextAttackDelay") ||
            !reg("bool Weapon_CallBase_Deploy(const EHANDLE &in)", asFUNCTION(NativeWeaponCallBaseDeploy),
                 "__hl_native::Weapon_CallBase_Deploy") ||
            !reg("void Weapon_CallBase_Holster(const EHANDLE &in, int)", asFUNCTION(NativeWeaponCallBaseHolster),
                 "__hl_native::Weapon_CallBase_Holster") ||
            !reg("bool Weapon_CallBase_CanHolster(const EHANDLE &in)", asFUNCTION(NativeWeaponCallBaseCanHolster),
                 "__hl_native::Weapon_CallBase_CanHolster") ||
            !reg("void Weapon_CallBase_PrimaryAttack(const EHANDLE &in)", asFUNCTION(NativeWeaponCallBasePrimaryAttack),
                 "__hl_native::Weapon_CallBase_PrimaryAttack") ||
            !reg("void Weapon_CallBase_SecondaryAttack(const EHANDLE &in)",
                 asFUNCTION(NativeWeaponCallBaseSecondaryAttack), "__hl_native::Weapon_CallBase_SecondaryAttack") ||
            !reg("void Weapon_CallBase_Reload(const EHANDLE &in)", asFUNCTION(NativeWeaponCallBaseReload),
                 "__hl_native::Weapon_CallBase_Reload") ||
            !reg("void Weapon_CallBase_WeaponIdle(const EHANDLE &in)", asFUNCTION(NativeWeaponCallBaseWeaponIdle),
                 "__hl_native::Weapon_CallBase_WeaponIdle") ||
            !reg("void Weapon_CallBase_ItemPostFrame(const EHANDLE &in)", asFUNCTION(NativeWeaponCallBaseItemPostFrame),
                 "__hl_native::Weapon_CallBase_ItemPostFrame") ||
            !reg("bool Weapon_CallBase_AddToPlayer(const EHANDLE &in, const EHANDLE &in)",
                 asFUNCTION(NativeWeaponCallBaseAddToPlayer), "__hl_native::Weapon_CallBase_AddToPlayer") ||
            !reg("bool Weapon_CallBase_UseDecrement(const EHANDLE &in)", asFUNCTION(NativeWeaponCallBaseUseDecrement),
                 "__hl_native::Weapon_CallBase_UseDecrement") ||
            !reg("void Player_SetAnimation(const EHANDLE &in, int)", asFUNCTION(NativePlayerSetAnimation),
                 "__hl_native::Player_SetAnimation") ||
            !reg("Vector Player_GetGunPosition(const EHANDLE &in)", asFUNCTION(NativePlayerGetGunPosition),
                 "__hl_native::Player_GetGunPosition") ||
            !reg("void Player_SetNextAttack(const EHANDLE &in, float)", asFUNCTION(NativePlayerSetNextAttack),
                 "__hl_native::Player_SetNextAttack") ||
            !reg("void Player_SetWeaponVolume(const EHANDLE &in, int)", asFUNCTION(NativePlayerSetWeaponVolume),
                 "__hl_native::Player_SetWeaponVolume") ||
            !reg("void Player_AddPunchAngle(const EHANDLE &in, const Vector &in)",
                 asFUNCTION(NativePlayerAddPunchAngle), "__hl_native::Player_AddPunchAngle") ||
            !reg("bool Entity_IsBSPModel(const EHANDLE &in)", asFUNCTION(NativeEntityIsBSPModel),
                 "__hl_native::Entity_IsBSPModel") ||
            !reg("bool Entity_IsPlayer(const EHANDLE &in)", asFUNCTION(NativeEntityIsPlayer),
                 "__hl_native::Entity_IsPlayer") ||
            !reg("int Entity_TakeHealth(const EHANDLE &in, float, int)", asFUNCTION(NativeEntityTakeHealth),
                 "__hl_native::Entity_TakeHealth") ||
            !reg("int Entity_GiveAmmo(const EHANDLE &in, int, const string &in, int)", asFUNCTION(NativeEntityGiveAmmo),
                 "__hl_native::Entity_GiveAmmo") ||
            !reg("void Entity_TraceAttack(const EHANDLE &in, entvars_t@, float, const Vector &in, const TraceResult "
                 "&in, int)",
                 asFUNCTION(NativeEntityTraceAttack), "__hl_native::Entity_TraceAttack") ||
            !reg("void Entity_Use(const EHANDLE &in, const EHANDLE &in, const EHANDLE &in, int, float)",
                 asFUNCTION(NativeEntityUse), "__hl_native::Entity_Use") ||
            !reg("void Entity_Touch(const EHANDLE &in, const EHANDLE &in)", asFUNCTION(NativeEntityTouch),
                 "__hl_native::Entity_Touch") ||
            !reg("void Entity_SubUseTargets(const EHANDLE &in, const EHANDLE &in, int, float)",
                 asFUNCTION(NativeEntitySubUseTargets), "__hl_native::Entity_SubUseTargets") ||
            !reg("int Entity_ObjectCaps(const EHANDLE &in)", asFUNCTION(NativeEntityObjectCaps),
                 "__hl_native::Entity_ObjectCaps") ||
            !reg("Vector Player_GetAutoaimVector(const EHANDLE &in, float)", asFUNCTION(NativePlayerGetAutoaimVector),
                 "__hl_native::Player_GetAutoaimVector") ||
            !reg("Vector Player_FireBulletsPlayer(const EHANDLE &in, uint, const Vector &in, const Vector &in, const "
                 "Vector &in, float, int, int, int, entvars_t@, int)",
                 asFUNCTION(NativePlayerFireBulletsPlayer), "__hl_native::Player_FireBulletsPlayer") ||
            !reg("void Player_SetSuitUpdate(const EHANDLE &in, const string &in, bool, int)",
                 asFUNCTION(NativePlayerSetSuitUpdate), "__hl_native::Player_SetSuitUpdate") ||
            !reg("float Player_GetNextAttack(const EHANDLE &in)", asFUNCTION(NativePlayerGetNextAttack),
                 "__hl_native::Player_GetNextAttack") ||
            !reg("int Player_GetWeaponVolume(const EHANDLE &in)", asFUNCTION(NativePlayerGetWeaponVolume),
                 "__hl_native::Player_GetWeaponVolume") ||
            !reg("int Player_GetWeaponFlash(const EHANDLE &in)", asFUNCTION(NativePlayerGetWeaponFlash),
                 "__hl_native::Player_GetWeaponFlash") ||
            !reg("void Player_SetWeaponFlash(const EHANDLE &in, int)", asFUNCTION(NativePlayerSetWeaponFlash),
                 "__hl_native::Player_SetWeaponFlash") ||
            !reg("int Player_GetExtraSoundTypes(const EHANDLE &in)", asFUNCTION(NativePlayerGetExtraSoundTypes),
                 "__hl_native::Player_GetExtraSoundTypes") ||
            !reg("void Player_SetExtraSoundTypes(const EHANDLE &in, int)", asFUNCTION(NativePlayerSetExtraSoundTypes),
                 "__hl_native::Player_SetExtraSoundTypes") ||
            !reg("int Player_GetButtonPressed(const EHANDLE &in)", asFUNCTION(NativePlayerGetButtonPressed),
                 "__hl_native::Player_GetButtonPressed") ||
            !reg("int Player_GetButtonLast(const EHANDLE &in)", asFUNCTION(NativePlayerGetButtonLast),
                 "__hl_native::Player_GetButtonLast") ||
            !reg("int Player_GetButtonReleased(const EHANDLE &in)", asFUNCTION(NativePlayerGetButtonReleased),
                 "__hl_native::Player_GetButtonReleased") ||
            !reg("uint Player_GetRandomSeed(const EHANDLE &in)", asFUNCTION(NativePlayerGetRandomSeed),
                 "__hl_native::Player_GetRandomSeed") ||
            !reg("PlayerAmmoArray Player_GetAmmoArray(const EHANDLE &in)", asFUNCTION(NativePlayerGetAmmoArray),
                 "__hl_native::Player_GetAmmoArray") ||
            !reg("int Player_GetAmmo(const EHANDLE &in, int)", asFUNCTION(NativePlayerGetAmmo),
                 "__hl_native::Player_GetAmmo") ||
            !reg("void Player_SetAmmo(const EHANDLE &in, int, int)", asFUNCTION(NativePlayerSetAmmo),
                 "__hl_native::Player_SetAmmo") ||
            !reg("void Weapon_PlayEmptySound(const EHANDLE &in)", asFUNCTION(NativeWeaponPlayEmptySound),
                 "__hl_native::Weapon_PlayEmptySound") ||
            !reg("void Weapon_ResetEmptySound(const EHANDLE &in)", asFUNCTION(NativeWeaponResetEmptySound),
                 "__hl_native::Weapon_ResetEmptySound") ||
            !reg("int Weapon_GetId(const EHANDLE &in)", asFUNCTION(NativeWeaponGetId), "__hl_native::Weapon_GetId") ||
            !reg("void Weapon_SetId(const EHANDLE &in, int)", asFUNCTION(NativeWeaponSetId),
                 "__hl_native::Weapon_SetId") ||
            !reg("int Weapon_GetPrimaryAmmoType(const EHANDLE &in)", asFUNCTION(NativeWeaponGetPrimaryAmmoType),
                 "__hl_native::Weapon_GetPrimaryAmmoType") ||
            !reg("void Weapon_SetPrimaryAmmoType(const EHANDLE &in, int)", asFUNCTION(NativeWeaponSetPrimaryAmmoType),
                 "__hl_native::Weapon_SetPrimaryAmmoType") ||
            !reg("int Weapon_GetClip(const EHANDLE &in)", asFUNCTION(NativeWeaponGetClip),
                 "__hl_native::Weapon_GetClip") ||
            !reg("void Weapon_SetClip(const EHANDLE &in, int)", asFUNCTION(NativeWeaponSetClip),
                 "__hl_native::Weapon_SetClip") ||
            !reg("int Weapon_GetDefaultAmmo(const EHANDLE &in)", asFUNCTION(NativeWeaponGetDefaultAmmo),
                 "__hl_native::Weapon_GetDefaultAmmo") ||
            !reg("void Weapon_SetDefaultAmmo(const EHANDLE &in, int)", asFUNCTION(NativeWeaponSetDefaultAmmo),
                 "__hl_native::Weapon_SetDefaultAmmo") ||
            !reg("bool Weapon_GetFireOnEmpty(const EHANDLE &in)", asFUNCTION(NativeWeaponGetFireOnEmpty),
                 "__hl_native::Weapon_GetFireOnEmpty") ||
            !reg("void Weapon_SetFireOnEmpty(const EHANDLE &in, bool)", asFUNCTION(NativeWeaponSetFireOnEmpty),
                 "__hl_native::Weapon_SetFireOnEmpty") ||
            !reg("float Weapon_GetNextPrimaryAttack(const EHANDLE &in)", asFUNCTION(NativeWeaponGetNextPrimaryAttack),
                 "__hl_native::Weapon_GetNextPrimaryAttack") ||
            !reg("void Weapon_SetNextPrimaryAttack(const EHANDLE &in, float)",
                 asFUNCTION(NativeWeaponSetNextPrimaryAttack), "__hl_native::Weapon_SetNextPrimaryAttack") ||
            !reg("float Weapon_GetNextSecondaryAttack(const EHANDLE &in)",
                 asFUNCTION(NativeWeaponGetNextSecondaryAttack), "__hl_native::Weapon_GetNextSecondaryAttack") ||
            !reg("void Weapon_SetNextSecondaryAttack(const EHANDLE &in, float)",
                 asFUNCTION(NativeWeaponSetNextSecondaryAttack), "__hl_native::Weapon_SetNextSecondaryAttack") ||
            !reg("float Weapon_GetTimeWeaponIdle(const EHANDLE &in)", asFUNCTION(NativeWeaponGetTimeWeaponIdle),
                 "__hl_native::Weapon_GetTimeWeaponIdle") ||
            !reg("void Weapon_SetTimeWeaponIdle(const EHANDLE &in, float)", asFUNCTION(NativeWeaponSetTimeWeaponIdle),
                 "__hl_native::Weapon_SetTimeWeaponIdle") ||
            !reg("void Item_CallBase_Spawn(const EHANDLE &in)", asFUNCTION(NativeItemCallBaseSpawn),
                 "__hl_native::Item_CallBase_Spawn") ||
            !reg("void Item_Respawn(const EHANDLE &in)", asFUNCTION(NativeItemRespawn), "__hl_native::Item_Respawn") ||
            !reg("void Ammo_CallBase_Spawn(const EHANDLE &in)", asFUNCTION(NativeAmmoCallBaseSpawn),
                 "__hl_native::Ammo_CallBase_Spawn") ||
            !reg("bool Ammo_CallBase_AddAmmo(const EHANDLE &in, const EHANDLE &in)",
                 asFUNCTION(NativeAmmoCallBaseAddAmmo), "__hl_native::Ammo_CallBase_AddAmmo")) {
            return rc;
        }
    }

    return asSUCCESS;
}

void SyncUserMsgIds(ScriptRuntime& runtime) noexcept {
    IGoldSrcHost& host = runtime.GetHost();
#define HL_USERMSG(symbolName, wireName) g_val_##symbolName = (wireName[0] != '\0') ? host.GetUserMsgId(wireName) : 0;
#include "scripting/hl1/hl1_usermsgs.def"
}

} // namespace hl::scripting
