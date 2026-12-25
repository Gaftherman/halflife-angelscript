#include "scripting/hl1/ScriptAiBindings.h"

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

namespace {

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
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::SetModel"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().SetEntityModel(idx, model);
}
void EngineSetSize(const void* h, const Vec3Value& mins, const Vec3Value& maxs) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::SetSize"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().SetEntitySize(idx, mins, maxs);
}
void EngineSetOrigin(const void* h, const Vec3Value& origin) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::SetOrigin"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().SetEntityOrigin(idx, origin);
}
void EngineEmitSound(const void* h, int channel, const std::string& sample, float vol, float attn, int flags,
                     int pitch) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::EmitSound"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().EmitSound(idx, channel, sample, vol, attn, flags, pitch);
}
void EnginePlaySentence(const void* h, const std::string& group, float vol, float attn, int flags, int pitch) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::PlaySentence"))
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx >= 0)
        rt->GetHost().PlaySentence(idx, group, vol, attn, flags, pitch);
}
void EngineInsertSound(int type, const Vec3Value& origin, int volume, float duration) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::InsertSound"))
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
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::DropToFloor"))
        return 0;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    return idx >= 0 ? rt->GetHost().DropToFloor(idx) : 0;
}
EntityHandle EngineDropItem(const void* h, const std::string& itemClass, const Vec3Value& pos, const Vec3Value& ang) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::DropItem"))
        return EntityHandle::Invalid();
    const int idx = rt->ResolveEntityHandle(UnpackHandle(h));
    if (idx < 0)
        return EntityHandle::Invalid();
    const int dropped = rt->GetHost().DropItem(idx, itemClass, pos, ang);
    return dropped >= 0 ? rt->MakeEntityHandle(dropped) : EntityHandle::Invalid();
}
void EngineBloodDrips(const Vec3Value& origin, const Vec3Value& dir, int color, int amount) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::BloodDrips"))
        rt->GetHost().BloodDrips(origin, dir, color, amount);
}
void EngineRicochet(const Vec3Value& pos, float scale) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::Ricochet"))
        rt->GetHost().Ricochet(pos, scale);
}
void EngineEjectBrass(const Vec3Value& origin, const Vec3Value& velocity, float rotation, int modelIdx, int soundType) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::EjectBrass"))
        rt->GetHost().EjectBrass(origin, velocity, rotation, modelIdx, soundType);
}
void EngineClearMultiDamage() {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::ClearMultiDamage"))
        rt->GetHost().ClearMultiDamage();
}
void EngineApplyMultiDamage(ScriptEntVars* inf, ScriptEntVars* atk) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::ApplyMultiDamage")) {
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
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::ShootTimedGrenade"))
        return EntityHandle::Invalid();
    const int idx = rt->ResolveEntityHandle(UnpackHandle(ownerH));
    const int g = rt->GetHost().ShootTimedGrenade(idx, src, vel, time);
    return g >= 0 ? rt->MakeEntityHandle(g) : EntityHandle::Invalid();
}
EntityHandle EngineShootContactGrenade(const void* ownerH, const Vec3Value& src, const Vec3Value& vel) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::ShootContactGrenade"))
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
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::TakeDamage")) {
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
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::TraceAttack")) {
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
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::PlaybackEvent")) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(invokerH));
        if (idx >= 0) {
            rt->GetHost().PlaybackEvent(flags, idx, eventIdx, delay, origin, angles, fp1, fp2, ip1, ip2, bp1, bp2);
        }
    }
}
void EngineDecalGunshot(const ScriptTraceResult& tr, int bulletType) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt != nullptr && !RejectLoadMutation(*rt, "Engine::DecalGunshot")) {
        rt->GetHost().DecalGunshot(FromScriptTrace(*rt, tr), bulletType);
    }
}
float EngineTextureTypePlaySound(const ScriptTraceResult& tr, const Vec3Value& src, const Vec3Value& end,
                                 int bulletType) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectLoadMutation(*rt, "Engine::TextureTypePlaySound"))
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

} // namespace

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

    {
        ScopedNamespace ns(engine, "Engine");
        if (!reg("int PrecacheModel(const string &in)", asFUNCTION(EnginePrecacheModel), "Engine::PrecacheModel") ||
            !reg("int PrecacheSound(const string &in)", asFUNCTION(EnginePrecacheSound), "Engine::PrecacheSound") ||
            !reg("void SetModel(const EHANDLE &in, const string &in)", asFUNCTION(EngineSetModel),
                 "Engine::SetModel") ||
            !reg("void SetSize(const EHANDLE &in, const Vector &in, const Vector &in)", asFUNCTION(EngineSetSize),
                 "Engine::SetSize") ||
            !reg("void SetOrigin(const EHANDLE &in, const Vector &in)", asFUNCTION(EngineSetOrigin),
                 "Engine::SetOrigin") ||
            !reg("void EmitSound(const EHANDLE &in, int, const string &in, float, float, int = 0, int = 100)",
                 asFUNCTION(EngineEmitSound), "Engine::EmitSound") ||
            !reg("void PlaySentence(const EHANDLE &in, const string &in, float, float, int = 0, int = 100)",
                 asFUNCTION(EnginePlaySentence), "Engine::PlaySentence") ||
            !reg("void InsertSound(int, const Vector &in, int, float)", asFUNCTION(EngineInsertSound),
                 "Engine::InsertSound") ||
            !reg("int RandomLong(int, int)", asFUNCTION(EngineRandomLong), "Engine::RandomLong") ||
            !reg("float RandomFloat(float, float)", asFUNCTION(EngineRandomFloat), "Engine::RandomFloat") ||
            !reg("void MakeVectors(const Vector &in)", asFUNCTION(EngineMakeVectors), "Engine::MakeVectors") ||
            !reg("void MakeAimVectors(const Vector &in)", asFUNCTION(EngineMakeAimVectors), "Engine::MakeAimVectors") ||
            !reg("float VecToYaw(const Vector &in)", asFUNCTION(EngineVecToYaw), "Engine::VecToYaw") ||
            !reg("Vector VectorAngles(const Vector &in)", asFUNCTION(EngineVectorAngles), "Engine::VectorAngles") ||
            !reg("void TraceLine(const Vector &in, const Vector &in, int, const EHANDLE &in, TraceResult &out)",
                 asFUNCTION(EngineTraceLine), "Engine::TraceLine") ||
            !reg("void TraceHull(const Vector &in, const Vector &in, int, int, const EHANDLE &in, TraceResult &out)",
                 asFUNCTION(EngineTraceHull), "Engine::TraceHull") ||
            !reg("Vector VecCheckThrow(const EHANDLE &in, const Vector &in, const Vector &in, float, float = 1.0f)",
                 asFUNCTION(EngineVecCheckThrow), "Engine::VecCheckThrow") ||
            !reg("Vector VecCheckToss(const EHANDLE &in, const Vector &in, const Vector &in, float = 1.0f)",
                 asFUNCTION(EngineVecCheckToss), "Engine::VecCheckToss") ||
            !reg("int DropToFloor(const EHANDLE &in)", asFUNCTION(EngineDropToFloor), "Engine::DropToFloor") ||
            !reg("EHANDLE DropItem(const EHANDLE &in, const string &in, const Vector &in, const Vector &in)",
                 asFUNCTION(EngineDropItem), "Engine::DropItem") ||
            !reg("void BloodDrips(const Vector &in, const Vector &in, int, int)", asFUNCTION(EngineBloodDrips),
                 "Engine::BloodDrips") ||
            !reg("void Ricochet(const Vector &in, float)", asFUNCTION(EngineRicochet), "Engine::Ricochet") ||
            !reg("void EjectBrass(const Vector &in, const Vector &in, float, int, int)", asFUNCTION(EngineEjectBrass),
                 "Engine::EjectBrass") ||
            !reg("void ClearMultiDamage()", asFUNCTION(EngineClearMultiDamage), "Engine::ClearMultiDamage") ||
            !reg("void ApplyMultiDamage(entvars_t@, entvars_t@)", asFUNCTION(EngineApplyMultiDamage),
                 "Engine::ApplyMultiDamage") ||
            !reg("EHANDLE ShootTimedGrenade(const EHANDLE &in, const Vector &in, const Vector &in, float)",
                 asFUNCTION(EngineShootTimedGrenade), "Engine::ShootTimedGrenade") ||
            !reg("EHANDLE ShootContactGrenade(const EHANDLE &in, const Vector &in, const Vector &in)",
                 asFUNCTION(EngineShootContactGrenade), "Engine::ShootContactGrenade") ||
            !reg("float GetSkillFloat(const string &in)", asFUNCTION(EngineGetSkillFloat), "Engine::GetSkillFloat") ||
            !reg("int TakeDamage(const EHANDLE &in, entvars_t@, entvars_t@, float, int)", asFUNCTION(EngineTakeDamage),
                 "Engine::TakeDamage") ||
            !reg("void TraceAttack(const EHANDLE &in, entvars_t@, float, const Vector &in, const TraceResult &in, "
                 "int)",
                 asFUNCTION(EngineTraceAttack), "Engine::TraceAttack") ||
            !reg("uint PrecacheEvent(int, const string &in)", asFUNCTION(EnginePrecacheEvent),
                 "Engine::PrecacheEvent") ||
            !reg("void PlaybackEvent(int, const EHANDLE &in, uint, float, const Vector &in, const Vector &in, float, "
                 "float, int, int, int, int)",
                 asFUNCTION(EnginePlaybackEvent), "Engine::PlaybackEvent") ||
            !reg("void DecalGunshot(const TraceResult &in, int)", asFUNCTION(EngineDecalGunshot),
                 "Engine::DecalGunshot") ||
            !reg("float TextureTypePlaySound(const TraceResult &in, const Vector &in, const Vector &in, int)",
                 asFUNCTION(EngineTextureTypePlaySound), "Engine::TextureTypePlaySound") ||
            !reg("float WeaponTimeBase()", asFUNCTION(EngineWeaponTimeBase), "Engine::WeaponTimeBase") ||
            !reg("bool IsMultiplayer()", asFUNCTION(EngineIsMultiplayer), "Engine::IsMultiplayer") ||
            !reg("bool IsEntityBSPModel(const EHANDLE &in)", asFUNCTION(EngineIsEntityBSPModel),
                 "Engine::IsEntityBSPModel") ||
            !reg("int GetEntityClassify(const EHANDLE &in)", asFUNCTION(EngineGetEntityClassify),
                 "Engine::GetEntityClassify") ||
            !reg("bool IsEntityAlive(const EHANDLE &in)", asFUNCTION(EngineIsEntityAlive), "Engine::IsEntityAlive")) {
            return rc;
        }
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
        ScopedNamespace ns(engine, "Player");
        if (!reg("void SetAnimation(const EHANDLE &in, int)", asFUNCTION(NativePlayerSetAnimation),
                 "Player::SetAnimation") ||
            !reg("Vector GetGunPosition(const EHANDLE &in)", asFUNCTION(NativePlayerGetGunPosition),
                 "Player::GetGunPosition") ||
            !reg("void SetNextAttack(const EHANDLE &in, float)", asFUNCTION(NativePlayerSetNextAttack),
                 "Player::SetNextAttack") ||
            !reg("void SetWeaponVolume(const EHANDLE &in, int)", asFUNCTION(NativePlayerSetWeaponVolume),
                 "Player::SetWeaponVolume") ||
            !reg("void AddPunchAngle(const EHANDLE &in, const Vector &in)", asFUNCTION(NativePlayerAddPunchAngle),
                 "Player::AddPunchAngle")) {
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
                 asFUNCTION(NativePlayerAddPunchAngle), "__hl_native::Player_AddPunchAngle")) {
            return rc;
        }
    }

    return asSUCCESS;
}

} // namespace hl::scripting
