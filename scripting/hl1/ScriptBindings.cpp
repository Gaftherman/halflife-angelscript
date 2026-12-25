#include "scripting/hl1/ScriptBindings.h"
#include "scripting/hl1/ScriptAiBindings.h"

#include <cmath>
#include <cstring>
#include <string>

#include "scripting/hl1/EntityHandle.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptDispatchRegistry.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptEntityRegistry.h"
#include "scripting/hl1/ScriptHookRegistry.h"
#include "scripting/hl1/ScriptRuntime.h"

namespace hl::scripting {

namespace script_bindings_detail {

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

void LogInfoFn(const std::string& msg) {
    if (ScriptRuntime* rt = GetActiveRuntime())
        rt->GetHost().LogInfo(msg);
}

void LogWarningFn(const std::string& msg) {
    if (ScriptRuntime* rt = GetActiveRuntime())
        rt->GetHost().LogWarning(msg);
}

void LogErrorFn(const std::string& msg) {
    if (ScriptRuntime* rt = GetActiveRuntime())
        rt->GetHost().LogError(msg);
}

bool IsSimpleHookType(HookType type) noexcept {
    return type == HookType::MapPrecache || type == HookType::ServerActivate || type == HookType::StartFrame ||
           type == HookType::ServerDeactivate;
}

bool HooksRegisterSimple(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr)
        return false;
    bool ok = false;
    if (IsSimpleHookType(type)) {
        if (ScriptRuntime* rt = GetActiveRuntime())
            ok = rt->RegisterScriptHook(type, cb);
    }
    cb->Release();
    return ok;
}

bool HooksUnregisterSimple(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr)
        return false;
    bool ok = false;
    if (IsSimpleHookType(type)) {
        if (ScriptRuntime* rt = GetActiveRuntime())
            ok = rt->UnregisterScriptHook(type, cb);
    }
    cb->Release();
    return ok;
}

bool HooksRegisterEntity(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr)
        return false;
    bool ok = false;
    if (type == HookType::EntitySpawn) {
        if (ScriptRuntime* rt = GetActiveRuntime())
            ok = rt->RegisterScriptHook(type, cb);
    }
    cb->Release();
    return ok;
}

bool HooksUnregisterEntity(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr)
        return false;
    bool ok = false;
    if (type == HookType::EntitySpawn) {
        if (ScriptRuntime* rt = GetActiveRuntime())
            ok = rt->UnregisterScriptHook(type, cb);
    }
    cb->Release();
    return ok;
}

bool HooksRegisterClient(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr)
        return false;
    bool ok = false;
    if (type == HookType::ClientConnect || type == HookType::ClientPutInServer || type == HookType::ClientDisconnect) {
        if (ScriptRuntime* rt = GetActiveRuntime())
            ok = rt->RegisterScriptHook(type, cb);
    }
    cb->Release();
    return ok;
}

bool HooksUnregisterClient(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr)
        return false;
    bool ok = false;
    if (type == HookType::ClientConnect || type == HookType::ClientPutInServer || type == HookType::ClientDisconnect) {
        if (ScriptRuntime* rt = GetActiveRuntime())
            ok = rt->UnregisterScriptHook(type, cb);
    }
    cb->Release();
    return ok;
}

bool CommandsRegister(const std::string& name, CommandScope scope, asIScriptFunction* cb) {
    if (cb == nullptr)
        return false;
    bool ok = false;
    if (ScriptRuntime* rt = GetActiveRuntime())
        ok = rt->RegisterScriptCommand(name, scope, cb);
    cb->Release();
    return ok;
}

bool CommandsUnregister(const std::string& name) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->UnregisterScriptCommand(name) : false;
}

bool ModulesRequestSelfUnload() {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return false;
    const std::uint64_t currentId = rt->GetContextPool().GetCurrentModuleId();
    return currentId != 0 && rt->GetModuleManager().RequestUnloadById(currentId);
}

std::string ModulesGetCurrentName() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetModuleManager().GetModuleName(rt->GetContextPool().GetCurrentModuleId()) : "";
}

std::string ServerGetMapName() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().GetMapName() : "";
}

float ServerGetTime() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().GetTime() : 0.0f;
}

std::uint64_t ServerGetMapEpoch() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetMapEpoch() : 0;
}

int ServerGetMaxEntities() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetHost().GetMaxEntities() : 0;
}

bool ServerIsLoading() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->GetContextPool().IsCurrentModuleLoading() : false;
}

EntityHandle UnpackHandle(const void* raw) noexcept {
    EntityHandle h{};
    if (raw != nullptr) {
        std::memcpy(&h, raw, sizeof(h));
    }
    return h;
}

bool ServerIsHandleValid(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->IsHandleValid(UnpackHandle(rawHandle)) : false;
}

EntityHandle ServerGetEntityHandle(int edictIndex) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->MakeEntityHandle(edictIndex) : EntityHandle::Invalid();
}

EntityHandle ServerFindEntityByClassname(const void* rawStart, const std::string& classname) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return EntityHandle::Invalid();
    const EntityHandle start = UnpackHandle(rawStart);
    int startIndex = -1;
    if (!start.IsEmpty()) {
        startIndex = rt->ResolveEntityHandle(start);
        if (startIndex < 0)
            return EntityHandle::Invalid();
    }
    const int found = rt->GetHost().FindEntityByClassname(startIndex, classname);
    return found >= 0 ? rt->MakeEntityHandle(found) : EntityHandle::Invalid();
}

std::string ServerGetEntityClassname(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return "";
    const int index = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return index >= 0 ? rt->GetHost().GetEntityClassname(index) : "";
}

std::string ServerGetEntityTargetname(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return "";
    const int index = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return index >= 0 ? rt->GetHost().GetEntityTargetname(index) : "";
}

Vec3Value ServerGetEntityOrigin(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return Vec3Value{};
    const int index = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return index >= 0 ? rt->GetHost().GetEntityOrigin(index) : Vec3Value{};
}

float ServerGetEntityHealth(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return 0.0f;
    const int index = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return index >= 0 ? rt->GetHost().GetEntityHealth(index) : 0.0f;
}

bool RejectMutationDuringLoad(ScriptRuntime& rt, const char* opName) {
    if (!rt.GetContextPool().IsCurrentModuleLoading())
        return false;
    rt.GetHost().LogWarning(std::string("[hl_as][load-guard] Blocked mutating host call during module load: ") +
                            opName);
    return true;
}

EntityHandle ServerCreateEntity(const std::string& classname) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "Server::CreateEntity"))
        return EntityHandle::Invalid();
    const int index = rt->GetHost().CreateNamedEntity(classname);
    return index >= 0 ? rt->MakeEntityHandle(index) : EntityHandle::Invalid();
}

bool ServerRemoveEntity(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "Server::RemoveEntity"))
        return false;
    const int index = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (index < 0)
        return false;
    const bool ok = rt->GetHost().RemoveEntity(index);
    if (ok)
        rt->OnEntityFreed(index);
    return ok;
}

bool ServerSetEntityHealth(const void* rawHandle, float health) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "Server::SetEntityHealth"))
        return false;
    const int index = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return index >= 0 && rt->GetHost().SetEntityHealth(index, health);
}

void ServerClientPrint(int clientIndex, const std::string& message) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "Server::ClientPrint"))
        return;
    rt->GetHost().ClientPrint(clientIndex, message);
}

ScriptEntVars* ServerGetEntVars(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    const EntityHandle handle = UnpackHandle(rawHandle);
    if (rt == nullptr || !rt->IsHandleValid(handle))
        return nullptr;
    return new ScriptEntVars(rt, handle);
}

bool DispatchExists(const std::string& name) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetDispatchRegistry().Exists(name);
}

bool DispatchSetEnabled(const std::string& name, bool enabled) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetDispatchRegistry().SetEnabled(name, enabled);
}

bool DispatchUnregister(const std::string& name) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetDispatchRegistry().Unregister(name);
}

bool DispatchHasOverride(const std::string& targetHook) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetDispatchRegistry().HasOverride(targetHook);
}

bool EntityFactorySpawnInstance(const std::string& classname, const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "EntityFactory::SpawnInstance"))
        return false;
    asIScriptObject* obj = rt->CreateEntityInstance(classname, UnpackHandle(rawHandle));
    if (obj == nullptr)
        return false;
    obj->Release();
    return true;
}

bool EntityFactoryApplyKeyValue(const void* rawHandle, const std::string& key, const std::string& value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "EntityFactory::ApplyKeyValue"))
        return false;
    std::string err;
    const bool ok = rt->ApplyEntityKeyValue(UnpackHandle(rawHandle), key, value, err);
    if (!ok && !err.empty()) {
        rt->GetHost().LogWarning("[hl_as][keyvalue] " + err);
    }
    return ok;
}

bool EntityFactoryReleaseInstance(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->ReleaseEntityInstance(UnpackHandle(rawHandle));
}

asUINT EntityFactoryGetClassCount() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? static_cast<asUINT>(rt->GetEntityRegistry().GetClassCount()) : 0u;
}

asUINT EntityFactoryGetInstanceCount() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? static_cast<asUINT>(rt->GetEntityRegistry().GetInstanceCount()) : 0u;
}

ScriptEntVars* NativeGetEntVars(const void* rawHandle) {
    return ServerGetEntVars(rawHandle);
}

bool NativeIsValid(const void* rawHandle) {
    return ServerIsHandleValid(rawHandle);
}

std::string NativeGetClassname(const void* rawHandle) {
    return ServerGetEntityClassname(rawHandle);
}

int NativeGetFieldInt(const void* rawHandle, int fieldId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return 0;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 ? rt->GetHost().GetEntityFieldInt(idx, fieldId) : 0;
}

void NativeSetFieldInt(const void* rawHandle, int fieldId, int value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx >= 0)
        rt->GetHost().SetEntityFieldInt(idx, fieldId, value);
}

float NativeGetFieldFloat(const void* rawHandle, int fieldId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return 0.0f;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 ? rt->GetHost().GetEntityFieldFloat(idx, fieldId) : 0.0f;
}

void NativeSetFieldFloat(const void* rawHandle, int fieldId, float value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx >= 0)
        rt->GetHost().SetEntityFieldFloat(idx, fieldId, value);
}

bool NativeGetFieldBool(const void* rawHandle, int fieldId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return false;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 && rt->GetHost().GetEntityFieldBool(idx, fieldId);
}

void NativeSetFieldBool(const void* rawHandle, int fieldId, bool value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx >= 0)
        rt->GetHost().SetEntityFieldBool(idx, fieldId, value);
}

Vec3Value NativeGetFieldVec(const void* rawHandle, int fieldId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return Vec3Value{};
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 ? rt->GetHost().GetEntityFieldVec(idx, fieldId) : Vec3Value{};
}

void NativeSetFieldVec(const void* rawHandle, int fieldId, const Vec3Value& value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx >= 0)
        rt->GetHost().SetEntityFieldVec(idx, fieldId, value);
}

std::string NativeGetFieldString(const void* rawHandle, int fieldId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return "";
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 ? rt->GetHost().GetEntityFieldString(idx, fieldId) : "";
}

void NativeSetFieldString(const void* rawHandle, int fieldId, const std::string& value) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx >= 0)
        rt->GetHost().SetEntityFieldString(idx, fieldId, value);
}

EntityHandle NativeGetFieldEdict(const void* rawHandle, int fieldId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return EntityHandle::Invalid();
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx < 0)
        return EntityHandle::Invalid();
    const int target = rt->GetHost().GetEntityFieldEdict(idx, fieldId);
    return target >= 0 ? rt->MakeEntityHandle(target) : EntityHandle::Invalid();
}

void NativeSetFieldEdict(const void* rawHandle, int fieldId, const void* rawValue) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx < 0)
        return;
    const EntityHandle value = UnpackHandle(rawValue);
    const int target = value.IsEmpty() ? -1 : rt->ResolveEntityHandle(value);
    if (value.IsEmpty() || target >= 0)
        rt->GetHost().SetEntityFieldEdict(idx, fieldId, target);
}

int NativeCallBaseTakeDamage(const void* rawHandle, int baseClassId, ScriptEntVars* inf, ScriptEntVars* atk, float dmg,
                             int bits) {
    ScriptRuntime* rt = GetActiveRuntime();
    int rc = 0;
    if (rt != nullptr && !rt->GetContextPool().IsCurrentModuleLoading()) {
        const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
        if (idx >= 0) {
            const int infIdx = (inf != nullptr) ? rt->ResolveEntityHandle(inf->GetHandle()) : -1;
            const int atkIdx = (atk != nullptr) ? rt->ResolveEntityHandle(atk->GetHandle()) : -1;
            rc = rt->CallBaseTakeDamage(idx, static_cast<BaseClassId>(baseClassId), infIdx, atkIdx, dmg, bits);
        }
    }
    if (inf != nullptr)
        inf->Release();
    if (atk != nullptr)
        atk->Release();
    return rc;
}

int NativeCallOriginalZombieTakeDamage(const void* rawHandle, ScriptEntVars* inf, ScriptEntVars* atk, float dmg,
                                       int bits) {
    ScriptRuntime* rt = GetActiveRuntime();
    int rc = 0;
    if (rt != nullptr) {
        rc = rt->GetDispatchRegistry().InvokeOriginalOrNext(UnpackHandle(rawHandle), inf, atk, dmg, bits);
    }
    if (inf != nullptr)
        inf->Release();
    if (atk != nullptr)
        atk->Release();
    return rc;
}

void NativeCallBaseSpawn(const void* rawHandle, int baseClassId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx >= 0)
        rt->GetHost().CallBaseSpawn(idx, static_cast<BaseClassId>(baseClassId));
}

void NativeCallBasePrecache(const void* rawHandle, int baseClassId) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading())
        return;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    if (idx >= 0)
        rt->GetHost().CallBasePrecache(idx, static_cast<BaseClassId>(baseClassId));
}

int NativeCallBaseClassify(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return 0;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 ? rt->GetHost().GetEntityClassify(idx) : 0;
}

bool NativeCallBaseIsAlive(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return false;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 && rt->GetHost().IsEntityAlive(idx);
}

int NativeCallWeaponPrimaryAmmoIndex(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return -1;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 ? rt->GetHost().GetWeaponPrimaryAmmoIndex(idx) : -1;
}

int NativeCallWeaponItemSlot(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return 0;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 ? rt->GetHost().GetWeaponItemSlot(idx) : 0;
}

bool NativeCallWeaponCanDeploy(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return false;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 && rt->GetHost().CanWeaponDeploy(idx);
}

bool NativeCallWeaponIsUseable(const void* rawHandle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr)
        return false;
    const int idx = rt->ResolveEntityHandle(UnpackHandle(rawHandle));
    return idx >= 0 && rt->GetHost().IsWeaponUseable(idx);
}

struct ConstDef {
    const char* name;
    int value;
};

int RegisterConstants(asIScriptEngine& engine, std::string& outError) {
    static const ConstDef kConstants[] = {
        {"DMG_GENERIC", 0},
        {"DMG_CRUSH", 1 << 0},
        {"DMG_BULLET", 1 << 1},
        {"DMG_SLASH", 1 << 2},
        {"DMG_BURN", 1 << 3},
        {"DMG_FREEZE", 1 << 4},
        {"DMG_FALL", 1 << 5},
        {"DMG_BLAST", 1 << 6},
        {"DMG_CLUB", 1 << 7},
        {"DMG_SHOCK", 1 << 8},
        {"DMG_SONIC", 1 << 9},
        {"DMG_ENERGYBEAM", 1 << 10},
        {"DMG_NEVERGIB", 1 << 12},
        {"DMG_ALWAYSGIB", 1 << 13},
        {"DMG_DROWN", 1 << 14},
        {"DMG_PARALYZE", 1 << 15},
        {"DMG_NERVEGAS", 1 << 16},
        {"DMG_POISON", 1 << 17},
        {"DMG_RADIATION", 1 << 18},
        {"DMG_ACID", 1 << 20},
        {"CLASS_NONE", 0},
        {"CLASS_MACHINE", 1},
        {"CLASS_PLAYER", 2},
        {"CLASS_HUMAN_PASSIVE", 3},
        {"CLASS_HUMAN_MILITARY", 4},
        {"CLASS_ALIEN_MILITARY", 5},
        {"CLASS_ALIEN_PASSIVE", 6},
        {"CLASS_ALIEN_MONSTER", 7},
        {"CLASS_ALIEN_PREY", 8},
        {"CLASS_ALIEN_PREDATOR", 9},
        {"CLASS_INSECT", 10},
        {"CLASS_PLAYER_ALLY", 11},
        {"CLASS_PLAYER_BIOWEAPON", 12},
        {"CLASS_ALIEN_BIOWEAPON", 13},
        {"DONT_BLEED", -1},
        {"BLOOD_COLOR_RED", 247},
        {"BLOOD_COLOR_YELLOW", 195},
        {"bits_COND_SEE_ENEMY", 1 << 4},
        {"bits_COND_LIGHT_DAMAGE", 1 << 8},
        {"bits_COND_HEAVY_DAMAGE", 1 << 9},
        {"bits_COND_ENEMY_DEAD", 1 << 20},
    };
    static int s_values[sizeof(kConstants) / sizeof(kConstants[0])];
    for (std::size_t i = 0; i < sizeof(kConstants) / sizeof(kConstants[0]); ++i) {
        s_values[i] = kConstants[i].value;
        const std::string decl = std::string("const int ") + kConstants[i].name;
        const int rc = CheckRc(engine.RegisterGlobalProperty(decl.c_str(), &s_values[i]), decl.c_str(), outError);
        if (rc < 0)
            return rc;
    }
    return asSUCCESS;
}

} // namespace script_bindings_detail
using namespace script_bindings_detail;

int RegisterRuntimeBindings(asIScriptEngine& engine, ScriptRuntime& runtime, std::string& outError) {
    outError.clear();
    engine.SetUserData(&runtime, kScriptRuntimeUserDataId);
    engine.SetDefaultAccessMask(kAccessUser);

    int rc = RegisterGoldSrcTypes(engine, runtime, outError);
    if (rc < 0)
        return rc;

    rc = RegisterConstants(engine, outError);
    if (rc < 0)
        return rc;

    rc = RegisterAiBindings(engine, outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterEnum("HookType"), "enum HookType", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "MapPrecache", static_cast<int>(HookType::MapPrecache)),
                 "HookType::MapPrecache", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ServerActivate", static_cast<int>(HookType::ServerActivate)),
                 "HookType::ServerActivate", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "StartFrame", static_cast<int>(HookType::StartFrame)),
                 "HookType::StartFrame", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "EntitySpawn", static_cast<int>(HookType::EntitySpawn)),
                 "HookType::EntitySpawn", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ClientConnect", static_cast<int>(HookType::ClientConnect)),
                 "HookType::ClientConnect", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterEnumValue("HookType", "ClientPutInServer", static_cast<int>(HookType::ClientPutInServer)),
        "HookType::ClientPutInServer", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ClientDisconnect", static_cast<int>(HookType::ClientDisconnect)),
                 "HookType::ClientDisconnect", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ServerDeactivate", static_cast<int>(HookType::ServerDeactivate)),
                 "HookType::ServerDeactivate", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterEnum("CommandScope"), "enum CommandScope", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterEnumValue("CommandScope", "ServerOnly", static_cast<int>(CommandScope::ServerOnly)),
                 "CommandScope::ServerOnly", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterEnumValue("CommandScope", "ClientAllowed", static_cast<int>(CommandScope::ClientAllowed)),
        "CommandScope::ClientAllowed", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterFuncdef("void HookCallback()"), "funcdef HookCallback", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterFuncdef("void EntityHookCallback(EHANDLE)"), "funcdef EntityHookCallback", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterFuncdef("void ClientHookCallback(int)"), "funcdef ClientHookCallback", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterFuncdef("void CommandCallback(const string &in, int)"), "funcdef CommandCallback",
                 outError);
    if (rc < 0)
        return rc;

    {
        ScopedNamespace ns(engine, "Log");
        rc = CheckRc(engine.RegisterGlobalFunction("void Info(const string &in)", asFUNCTION(LogInfoFn), asCALL_CDECL),
                     "Log::Info", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(
            engine.RegisterGlobalFunction("void Warning(const string &in)", asFUNCTION(LogWarningFn), asCALL_CDECL),
            "Log::Warning", outError);
        if (rc < 0)
            return rc;
        rc =
            CheckRc(engine.RegisterGlobalFunction("void Error(const string &in)", asFUNCTION(LogErrorFn), asCALL_CDECL),
                    "Log::Error", outError);
        if (rc < 0)
            return rc;
    }

    {
        ScopedNamespace ns(engine, "Hooks");
        rc = CheckRc(engine.RegisterGlobalFunction("bool Register(HookType, HookCallback@)",
                                                   asFUNCTION(HooksRegisterSimple), asCALL_CDECL),
                     "Hooks::Register", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool Unregister(HookType, HookCallback@)",
                                                   asFUNCTION(HooksUnregisterSimple), asCALL_CDECL),
                     "Hooks::Unregister", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool RegisterEntity(HookType, EntityHookCallback@)",
                                                   asFUNCTION(HooksRegisterEntity), asCALL_CDECL),
                     "Hooks::RegisterEntity", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool UnregisterEntity(HookType, EntityHookCallback@)",
                                                   asFUNCTION(HooksUnregisterEntity), asCALL_CDECL),
                     "Hooks::UnregisterEntity", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool RegisterClient(HookType, ClientHookCallback@)",
                                                   asFUNCTION(HooksRegisterClient), asCALL_CDECL),
                     "Hooks::RegisterClient", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool UnregisterClient(HookType, ClientHookCallback@)",
                                                   asFUNCTION(HooksUnregisterClient), asCALL_CDECL),
                     "Hooks::UnregisterClient", outError);
        if (rc < 0)
            return rc;
    }

    {
        ScopedNamespace ns(engine, "Commands");
        rc = CheckRc(engine.RegisterGlobalFunction("bool Register(const string &in, CommandScope, CommandCallback@)",
                                                   asFUNCTION(CommandsRegister), asCALL_CDECL),
                     "Commands::Register", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool Unregister(const string &in)", asFUNCTION(CommandsUnregister),
                                                   asCALL_CDECL),
                     "Commands::Unregister", outError);
        if (rc < 0)
            return rc;
    }

    {
        ScopedNamespace ns(engine, "Modules");
        rc = CheckRc(engine.RegisterGlobalFunction("bool RequestSelfUnload()", asFUNCTION(ModulesRequestSelfUnload),
                                                   asCALL_CDECL),
                     "Modules::RequestSelfUnload", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(
            engine.RegisterGlobalFunction("string GetCurrentName()", asFUNCTION(ModulesGetCurrentName), asCALL_CDECL),
            "Modules::GetCurrentName", outError);
        if (rc < 0)
            return rc;
    }

    {
        ScopedNamespace ns(engine, "Server");
        rc = CheckRc(engine.RegisterGlobalFunction("string GetMapName()", asFUNCTION(ServerGetMapName), asCALL_CDECL),
                     "Server::GetMapName", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("float GetTime()", asFUNCTION(ServerGetTime), asCALL_CDECL),
                     "Server::GetTime", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("uint64 GetMapEpoch()", asFUNCTION(ServerGetMapEpoch), asCALL_CDECL),
                     "Server::GetMapEpoch", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(
            engine.RegisterGlobalFunction("int GetMaxEntities()", asFUNCTION(ServerGetMaxEntities), asCALL_CDECL),
            "Server::GetMaxEntities", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool IsLoading()", asFUNCTION(ServerIsLoading), asCALL_CDECL),
                     "Server::IsLoading", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool IsHandleValid(const EHANDLE &in)",
                                                   asFUNCTION(ServerIsHandleValid), asCALL_CDECL),
                     "Server::IsHandleValid", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("EHANDLE GetEntityHandle(int)", asFUNCTION(ServerGetEntityHandle),
                                                   asCALL_CDECL),
                     "Server::GetEntityHandle", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("EHANDLE FindEntityByClassname(const EHANDLE &in, const string &in)",
                                                   asFUNCTION(ServerFindEntityByClassname), asCALL_CDECL),
                     "Server::FindEntityByClassname", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("string GetEntityClassname(const EHANDLE &in)",
                                                   asFUNCTION(ServerGetEntityClassname), asCALL_CDECL),
                     "Server::GetEntityClassname", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("string GetEntityTargetname(const EHANDLE &in)",
                                                   asFUNCTION(ServerGetEntityTargetname), asCALL_CDECL),
                     "Server::GetEntityTargetname", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("Vector GetEntityOrigin(const EHANDLE &in)",
                                                   asFUNCTION(ServerGetEntityOrigin), asCALL_CDECL),
                     "Server::GetEntityOrigin", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("float GetEntityHealth(const EHANDLE &in)",
                                                   asFUNCTION(ServerGetEntityHealth), asCALL_CDECL),
                     "Server::GetEntityHealth", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("entvars_t@ GetEntVars(const EHANDLE &in)",
                                                   asFUNCTION(ServerGetEntVars), asCALL_CDECL),
                     "Server::GetEntVars", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("EHANDLE CreateEntity(const string &in)",
                                                   asFUNCTION(ServerCreateEntity), asCALL_CDECL),
                     "Server::CreateEntity", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool RemoveEntity(const EHANDLE &in)",
                                                   asFUNCTION(ServerRemoveEntity), asCALL_CDECL),
                     "Server::RemoveEntity", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool SetEntityHealth(const EHANDLE &in, float)",
                                                   asFUNCTION(ServerSetEntityHealth), asCALL_CDECL),
                     "Server::SetEntityHealth", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void ClientPrint(int, const string &in)",
                                                   asFUNCTION(ServerClientPrint), asCALL_CDECL),
                     "Server::ClientPrint", outError);
        if (rc < 0)
            return rc;
    }

    {
        ScopedNamespace ns(engine, "Dispatch");
        rc = CheckRc(
            engine.RegisterGlobalFunction("bool Exists(const string &in)", asFUNCTION(DispatchExists), asCALL_CDECL),
            "Dispatch::Exists", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool SetEnabled(const string &in, bool)",
                                                   asFUNCTION(DispatchSetEnabled), asCALL_CDECL),
                     "Dispatch::SetEnabled", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool Unregister(const string &in)", asFUNCTION(DispatchUnregister),
                                                   asCALL_CDECL),
                     "Dispatch::Unregister", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool HasOverride(const string &in = \"CZombie::TakeDamage\")",
                                                   asFUNCTION(DispatchHasOverride), asCALL_CDECL),
                     "Dispatch::HasOverride", outError);
        if (rc < 0)
            return rc;
    }

    {
        ScopedNamespace ns(engine, "EntityFactory");
        rc = CheckRc(engine.RegisterGlobalFunction("bool SpawnInstance(const string &in, const EHANDLE &in)",
                                                   asFUNCTION(EntityFactorySpawnInstance), asCALL_CDECL),
                     "EntityFactory::SpawnInstance", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(
            engine.RegisterGlobalFunction("bool ApplyKeyValue(const EHANDLE &in, const string &in, const string &in)",
                                          asFUNCTION(EntityFactoryApplyKeyValue), asCALL_CDECL),
            "EntityFactory::ApplyKeyValue", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool ReleaseInstance(const EHANDLE &in)",
                                                   asFUNCTION(EntityFactoryReleaseInstance), asCALL_CDECL),
                     "EntityFactory::ReleaseInstance", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(
            engine.RegisterGlobalFunction("uint GetClassCount()", asFUNCTION(EntityFactoryGetClassCount), asCALL_CDECL),
            "EntityFactory::GetClassCount", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("uint GetInstanceCount()", asFUNCTION(EntityFactoryGetInstanceCount),
                                                   asCALL_CDECL),
                     "EntityFactory::GetInstanceCount", outError);
        if (rc < 0)
            return rc;
    }

    {
        ScopedAccessMask mask(engine, kAccessInternal);
        ScopedNamespace ns(engine, "__hl_native");
        rc = CheckRc(engine.RegisterGlobalFunction("entvars_t@ GetEntVars(const EHANDLE &in)",
                                                   asFUNCTION(NativeGetEntVars), asCALL_CDECL),
                     "__hl_native::GetEntVars", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(
            engine.RegisterGlobalFunction("bool IsValid(const EHANDLE &in)", asFUNCTION(NativeIsValid), asCALL_CDECL),
            "__hl_native::IsValid", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("string GetClassname(const EHANDLE &in)",
                                                   asFUNCTION(NativeGetClassname), asCALL_CDECL),
                     "__hl_native::GetClassname", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("int GetFieldInt(const EHANDLE &in, int)",
                                                   asFUNCTION(NativeGetFieldInt), asCALL_CDECL),
                     "__hl_native::GetFieldInt", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void SetFieldInt(const EHANDLE &in, int, int)",
                                                   asFUNCTION(NativeSetFieldInt), asCALL_CDECL),
                     "__hl_native::SetFieldInt", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("float GetFieldFloat(const EHANDLE &in, int)",
                                                   asFUNCTION(NativeGetFieldFloat), asCALL_CDECL),
                     "__hl_native::GetFieldFloat", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void SetFieldFloat(const EHANDLE &in, int, float)",
                                                   asFUNCTION(NativeSetFieldFloat), asCALL_CDECL),
                     "__hl_native::SetFieldFloat", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool GetFieldBool(const EHANDLE &in, int)",
                                                   asFUNCTION(NativeGetFieldBool), asCALL_CDECL),
                     "__hl_native::GetFieldBool", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void SetFieldBool(const EHANDLE &in, int, bool)",
                                                   asFUNCTION(NativeSetFieldBool), asCALL_CDECL),
                     "__hl_native::SetFieldBool", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("Vector GetFieldVec(const EHANDLE &in, int)",
                                                   asFUNCTION(NativeGetFieldVec), asCALL_CDECL),
                     "__hl_native::GetFieldVec", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void SetFieldVec(const EHANDLE &in, int, const Vector &in)",
                                                   asFUNCTION(NativeSetFieldVec), asCALL_CDECL),
                     "__hl_native::SetFieldVec", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("string GetFieldString(const EHANDLE &in, int)",
                                                   asFUNCTION(NativeGetFieldString), asCALL_CDECL),
                     "__hl_native::GetFieldString", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void SetFieldString(const EHANDLE &in, int, const string &in)",
                                                   asFUNCTION(NativeSetFieldString), asCALL_CDECL),
                     "__hl_native::SetFieldString", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("EHANDLE GetFieldEdict(const EHANDLE &in, int)",
                                                   asFUNCTION(NativeGetFieldEdict), asCALL_CDECL),
                     "__hl_native::GetFieldEdict", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void SetFieldEdict(const EHANDLE &in, int, const EHANDLE &in)",
                                                   asFUNCTION(NativeSetFieldEdict), asCALL_CDECL),
                     "__hl_native::SetFieldEdict", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction(
                         "int CallBase_TakeDamage(const EHANDLE &in, int, entvars_t@, entvars_t@, float, int)",
                         asFUNCTION(NativeCallBaseTakeDamage), asCALL_CDECL),
                     "__hl_native::CallBase_TakeDamage", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction(
                         "int CallOriginal_CZombie_TakeDamage(const EHANDLE &in, entvars_t@, entvars_t@, float, int)",
                         asFUNCTION(NativeCallOriginalZombieTakeDamage), asCALL_CDECL),
                     "__hl_native::CallOriginal_CZombie_TakeDamage", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void CallBase_Spawn(const EHANDLE &in, int)",
                                                   asFUNCTION(NativeCallBaseSpawn), asCALL_CDECL),
                     "__hl_native::CallBase_Spawn", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void CallBase_Precache(const EHANDLE &in, int)",
                                                   asFUNCTION(NativeCallBasePrecache), asCALL_CDECL),
                     "__hl_native::CallBase_Precache", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("int CallBase_Classify(const EHANDLE &in)",
                                                   asFUNCTION(NativeCallBaseClassify), asCALL_CDECL),
                     "__hl_native::CallBase_Classify", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool CallBase_IsAlive(const EHANDLE &in)",
                                                   asFUNCTION(NativeCallBaseIsAlive), asCALL_CDECL),
                     "__hl_native::CallBase_IsAlive", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("int CallWeapon_PrimaryAmmoIndex(const EHANDLE &in)",
                                                   asFUNCTION(NativeCallWeaponPrimaryAmmoIndex), asCALL_CDECL),
                     "__hl_native::CallWeapon_PrimaryAmmoIndex", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("int CallWeapon_ItemSlot(const EHANDLE &in)",
                                                   asFUNCTION(NativeCallWeaponItemSlot), asCALL_CDECL),
                     "__hl_native::CallWeapon_ItemSlot", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool CallWeapon_CanDeploy(const EHANDLE &in)",
                                                   asFUNCTION(NativeCallWeaponCanDeploy), asCALL_CDECL),
                     "__hl_native::CallWeapon_CanDeploy", outError);
        if (rc < 0)
            return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool CallWeapon_IsUseable(const EHANDLE &in)",
                                                   asFUNCTION(NativeCallWeaponIsUseable), asCALL_CDECL),
                     "__hl_native::CallWeapon_IsUseable", outError);
        if (rc < 0)
            return rc;
    }

    return asSUCCESS;
}

} // namespace hl::scripting
