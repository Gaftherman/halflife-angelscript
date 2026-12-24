#include "scripting/runtime/ScriptBindings.h"

#include <type_traits>

#include <asbind20/asbind.hpp>

#include "scripting/runtime/EntityHandle.h"
#include "scripting/runtime/IGoldSrcHost.h"
#include "scripting/runtime/ScriptDispatchRegistry.h"
#include "scripting/runtime/ScriptEntityRegistry.h"
#include "scripting/runtime/ScriptHookRegistry.h"
#include "scripting/runtime/ScriptRuntime.h"

namespace hl::scripting {

namespace {

static_assert(std::is_trivially_copyable_v<Vec3Value>, "Vec3Value must be trivially copyable");
static_assert(std::is_trivially_copyable_v<EntityHandle>, "EntityHandle must be trivially copyable");

struct BindState {
    bool failed = false;
    int code = asSUCCESS;
    std::string detail;
};

BindState* g_bindState = nullptr;

struct StrictListener {
    static void Record(const char* kind, int id) noexcept {
        if (id < 0 && g_bindState != nullptr && !g_bindState->failed) {
            g_bindState->failed = true;
            g_bindState->code = id;
            try {
                g_bindState->detail = std::string(kind) + " registration failed with code " + std::to_string(id);
            } catch (...) {
            }
        }
    }

    template <typename G>
    void on_function(G&&, int id) const noexcept { Record("function", id); }
    template <typename G>
    void on_global_property(G&&, int id) const noexcept { Record("global_property", id); }
    template <typename G>
    void on_funcdef(G&&, int id) const noexcept { Record("funcdef", id); }
    template <typename G>
    void on_typedef(G&&, int id) const noexcept { Record("typedef", id); }
    template <typename G>
    void on_method(G&&, int id) const noexcept { Record("method", id); }
    template <typename G>
    void on_enum(G&&, int id) const noexcept { Record("enum", id); }
    template <typename G>
    void on_class(G&&, int id) const noexcept { Record("class", id); }
    template <typename G>
    void on_interface(G&&, int id) const noexcept { Record("interface", id); }
    template <typename G>
    void on_enum_value(G&&, int id) const noexcept { Record("enum_value", id); }
};

template <typename T>
using RuntimeValueClass = asbind20::basic_value_class<T, false, false, StrictListener>;

ScriptRuntime* GetActiveRuntime() noexcept {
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

void ConstructVec3Default(Vec3Value* self) {
    new (self) Vec3Value{};
}

void ConstructVec3XYZ(float x, float y, float z, Vec3Value* self) {
    new (self) Vec3Value{x, y, z};
}

void ConstructEntityHandleDefault(EntityHandle* self) {
    new (self) EntityHandle{};
}

bool EntityHandleEquals(const EntityHandle* self, const EntityHandle& other) {
    return *self == other;
}

bool EntityHandleIsEmpty(const EntityHandle* self) {
    return self->IsEmpty();
}

void LogInfoFn(const std::string& msg) {
    if (ScriptRuntime* rt = GetActiveRuntime()) {
        rt->GetHost().LogInfo(msg);
    }
}

void LogWarningFn(const std::string& msg) {
    if (ScriptRuntime* rt = GetActiveRuntime()) {
        rt->GetHost().LogWarning(msg);
    }
}

void LogErrorFn(const std::string& msg) {
    if (ScriptRuntime* rt = GetActiveRuntime()) {
        rt->GetHost().LogError(msg);
    }
}

bool IsSimpleHookType(HookType type) noexcept {
    return type == HookType::MapPrecache ||
        type == HookType::ServerActivate ||
        type == HookType::StartFrame ||
        type == HookType::ServerDeactivate;
}

bool IsEntityHookType(HookType type) noexcept {
    return type == HookType::EntitySpawn;
}

bool IsClientHookType(HookType type) noexcept {
    return type == HookType::ClientConnect ||
        type == HookType::ClientPutInServer ||
        type == HookType::ClientDisconnect;
}

bool HooksRegisterSimple(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr) {
        return false;
    }
    bool ok = false;
    if (IsSimpleHookType(type)) {
        if (ScriptRuntime* rt = GetActiveRuntime()) {
            ok = rt->RegisterScriptHook(type, cb);
        }
    }
    cb->Release();
    return ok;
}

bool HooksUnregisterSimple(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr) {
        return false;
    }
    bool ok = false;
    if (IsSimpleHookType(type)) {
        if (ScriptRuntime* rt = GetActiveRuntime()) {
            ok = rt->UnregisterScriptHook(type, cb);
        }
    }
    cb->Release();
    return ok;
}

bool HooksRegisterEntity(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr) {
        return false;
    }
    bool ok = false;
    if (IsEntityHookType(type)) {
        if (ScriptRuntime* rt = GetActiveRuntime()) {
            ok = rt->RegisterScriptHook(type, cb);
        }
    }
    cb->Release();
    return ok;
}

bool HooksUnregisterEntity(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr) {
        return false;
    }
    bool ok = false;
    if (IsEntityHookType(type)) {
        if (ScriptRuntime* rt = GetActiveRuntime()) {
            ok = rt->UnregisterScriptHook(type, cb);
        }
    }
    cb->Release();
    return ok;
}

bool HooksRegisterClient(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr) {
        return false;
    }
    bool ok = false;
    if (IsClientHookType(type)) {
        if (ScriptRuntime* rt = GetActiveRuntime()) {
            ok = rt->RegisterScriptHook(type, cb);
        }
    }
    cb->Release();
    return ok;
}

bool HooksUnregisterClient(HookType type, asIScriptFunction* cb) {
    if (cb == nullptr) {
        return false;
    }
    bool ok = false;
    if (IsClientHookType(type)) {
        if (ScriptRuntime* rt = GetActiveRuntime()) {
            ok = rt->UnregisterScriptHook(type, cb);
        }
    }
    cb->Release();
    return ok;
}

bool CommandsRegister(const std::string& name, CommandScope scope, asIScriptFunction* cb) {
    if (cb == nullptr) {
        return false;
    }
    bool ok = false;
    if (ScriptRuntime* rt = GetActiveRuntime()) {
        ok = rt->RegisterScriptCommand(name, scope, cb);
    }
    cb->Release();
    return ok;
}

bool CommandsUnregister(const std::string& name) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->UnregisterScriptCommand(name) : false;
}

bool ModulesRequestSelfUnload() {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || rt->GetContextPool().IsCurrentModuleLoading()) {
        return false;
    }
    const std::uint64_t currentId = rt->GetContextPool().GetCurrentModuleId();
    if (currentId == 0) {
        return false;
    }
    return rt->GetModuleManager().RequestUnloadById(currentId);
}

std::string ModulesGetCurrentName() {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        return "";
    }
    return rt->GetModuleManager().GetModuleName(rt->GetContextPool().GetCurrentModuleId());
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

bool ServerIsHandleValid(const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->IsHandleValid(handle) : false;
}

EntityHandle ServerGetEntityHandle(int edictIndex) {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->MakeEntityHandle(edictIndex) : EntityHandle::Invalid();
}

EntityHandle ServerFindEntityByClassname(const EntityHandle& start, const std::string& classname) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        return EntityHandle::Invalid();
    }
    int startIndex = -1;
    if (!start.IsEmpty()) {
        startIndex = rt->ResolveEntityHandle(start);
        if (startIndex < 0) {
            return EntityHandle::Invalid();
        }
    }
    const int found = rt->GetHost().FindEntityByClassname(startIndex, classname);
    return found >= 0 ? rt->MakeEntityHandle(found) : EntityHandle::Invalid();
}

std::string ServerGetEntityClassname(const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        return "";
    }
    const int index = rt->ResolveEntityHandle(handle);
    return index >= 0 ? rt->GetHost().GetEntityClassname(index) : "";
}

std::string ServerGetEntityTargetname(const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        return "";
    }
    const int index = rt->ResolveEntityHandle(handle);
    return index >= 0 ? rt->GetHost().GetEntityTargetname(index) : "";
}

Vec3Value ServerGetEntityOrigin(const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        return Vec3Value{};
    }
    const int index = rt->ResolveEntityHandle(handle);
    return index >= 0 ? rt->GetHost().GetEntityOrigin(index) : Vec3Value{};
}

float ServerGetEntityHealth(const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        return 0.0f;
    }
    const int index = rt->ResolveEntityHandle(handle);
    return index >= 0 ? rt->GetHost().GetEntityHealth(index) : 0.0f;
}

bool RejectMutationDuringLoad(ScriptRuntime& rt, const char* opName) {
    if (!rt.GetContextPool().IsCurrentModuleLoading()) {
        return false;
    }
    rt.GetHost().LogWarning(std::string("[hl_as][load-guard] Blocked mutating host call during module load: ") + opName);
    return true;
}

EntityHandle ServerCreateEntity(const std::string& classname) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "Server::CreateEntity")) {
        return EntityHandle::Invalid();
    }
    const int index = rt->GetHost().CreateNamedEntity(classname);
    return index >= 0 ? rt->MakeEntityHandle(index) : EntityHandle::Invalid();
}

bool ServerRemoveEntity(const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "Server::RemoveEntity")) {
        return false;
    }
    const int index = rt->ResolveEntityHandle(handle);
    if (index < 0) {
        return false;
    }
    const bool ok = rt->GetHost().RemoveEntity(index);
    if (ok) {
        rt->OnEntityFreed(index);
    }
    return ok;
}

bool ServerSetEntityHealth(const EntityHandle& handle, float health) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "Server::SetEntityHealth")) {
        return false;
    }
    const int index = rt->ResolveEntityHandle(handle);
    if (index < 0) {
        return false;
    }
    return rt->GetHost().SetEntityHealth(index, health);
}

void ServerClientPrint(int clientIndex, const std::string& message) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "Server::ClientPrint")) {
        return;
    }
    rt->GetHost().ClientPrint(clientIndex, message);
}

bool DispatchRegisterZombieTakeDamage(asIScriptFunction* cb) {
    if (cb == nullptr) {
        return false;
    }
    bool ok = false;
    if (ScriptRuntime* rt = GetActiveRuntime()) {
        ok = rt->RegisterZombieTakeDamage(cb);
    }
    cb->Release();
    return ok;
}

bool DispatchUnregisterZombieTakeDamage() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? rt->UnregisterZombieTakeDamage() : false;
}

bool DispatchHasZombieTakeDamageOverride() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr && rt->GetDispatchRegistry().HasActiveOverride();
}

bool RegisterFactoryByName(const std::string& name, const std::string& funcName, EntityFactoryKind kind) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || name.empty() || funcName.empty()) {
        return false;
    }
    const std::uint64_t moduleId = rt->GetContextPool().GetCurrentModuleId();
    asIScriptModule* mod = rt->GetModuleManager().GetModuleById(moduleId);
    if (mod == nullptr) {
        return false;
    }
    asIScriptFunction* fn = mod->GetFunctionByName(funcName.c_str());
    if (fn == nullptr || fn->GetParamCount() != 1) {
        return false;
    }
    asIScriptEngine& engine = rt->GetEngine().Ref();
    const char* expectedAdapter = (kind == EntityFactoryKind::Monster)
        ? "CBaseMonsterAdapter"
        : "CBasePlayerWeaponAdapter";
    const int expectedAdapterTypeId = engine.GetTypeIdByDecl(expectedAdapter);
    if (expectedAdapterTypeId < 0) {
        return false;
    }
    int paramTypeId = 0;
    asDWORD paramFlags = 0;
    if (fn->GetParam(0, &paramTypeId, &paramFlags) < 0 || paramFlags != asTM_NONE) {
        return false;
    }
    if ((paramTypeId & asTYPEID_OBJHANDLE) == 0 ||
        (paramTypeId & asTYPEID_MASK_SEQNBR) != (expectedAdapterTypeId & asTYPEID_MASK_SEQNBR)) {
        return false;
    }
    const int retTypeId = fn->GetReturnTypeId();
    if ((retTypeId & asTYPEID_OBJHANDLE) == 0 || (retTypeId & asTYPEID_SCRIPTOBJECT) == 0) {
        return false;
    }
    const char* expectedBase = (kind == EntityFactoryKind::Monster)
        ? "CBaseMonster"
        : "CBasePlayerWeapon";
    asITypeInfo* retInfo = engine.GetTypeInfoById(retTypeId);
    if (retInfo == nullptr) {
        return false;
    }
    bool derivesBase = false;
    for (asITypeInfo* cur = retInfo; cur != nullptr; cur = cur->GetBaseType()) {
        if (std::string(cur->GetName()) == expectedBase) {
            derivesBase = true;
            break;
        }
    }
    if (!derivesBase) {
        return false;
    }
    return rt->RegisterEntityFactory(name, kind, fn);
}

bool EntityFactoryRegisterMonster(const std::string& name, const std::string& funcName) {
    return RegisterFactoryByName(name, funcName, EntityFactoryKind::Monster);
}

bool EntityFactoryRegisterWeapon(const std::string& name, const std::string& funcName) {
    return RegisterFactoryByName(name, funcName, EntityFactoryKind::Weapon);
}

bool EntityFactorySpawnMonsterInstance(const std::string& name, const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "EntityFactory::SpawnMonsterInstance")) {
        return false;
    }
    asIScriptObject* obj = rt->CreateEntityInstance(name, EntityFactoryKind::Monster, handle);
    if (obj == nullptr) {
        return false;
    }
    obj->Release();
    return true;
}

bool EntityFactorySpawnWeaponInstance(const std::string& name, const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr || RejectMutationDuringLoad(*rt, "EntityFactory::SpawnWeaponInstance")) {
        return false;
    }
    asIScriptObject* obj = rt->CreateEntityInstance(name, EntityFactoryKind::Weapon, handle);
    if (obj == nullptr) {
        return false;
    }
    obj->Release();
    return true;
}

bool EntityFactoryReleaseInstance(const EntityHandle& handle) {
    ScriptRuntime* rt = GetActiveRuntime();
    if (rt == nullptr) {
        return false;
    }
    return rt->ReleaseEntityInstance(handle);
}

asUINT EntityFactoryGetFactoryCount() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? static_cast<asUINT>(rt->GetEntityRegistry().GetFactoryCount()) : 0u;
}

asUINT EntityFactoryGetInstanceCount() {
    ScriptRuntime* rt = GetActiveRuntime();
    return rt != nullptr ? static_cast<asUINT>(rt->GetEntityRegistry().GetInstanceCount()) : 0u;
}

int CheckRc(int rc, const char* context, std::string& outError) {
    if (rc < 0) {
        outError = std::string(context) + " failed with code " + std::to_string(rc);
    }
    return rc;
}

struct ScopedBindState {
    explicit ScopedBindState(BindState& state) noexcept { g_bindState = &state; }
    ~ScopedBindState() noexcept { g_bindState = nullptr; }
};

struct ScopedNamespace {
    asIScriptEngine& engine;
    explicit ScopedNamespace(asIScriptEngine& e, const char* ns) : engine(e) {
        engine.SetDefaultNamespace(ns);
    }
    ~ScopedNamespace() {
        engine.SetDefaultNamespace("");
    }
};

}

int RegisterRuntimeBindings(asIScriptEngine& engine, ScriptRuntime& runtime, std::string& outError) {
    outError.clear();
    engine.SetUserData(&runtime, kScriptRuntimeUserDataId);

    BindState bindState;
    ScopedBindState stateGuard(bindState);

    try {
        RuntimeValueClass<Vec3Value>(engine, "Vec3", asOBJ_POD | asOBJ_APP_CLASS_ALLFLOATS)
            .constructor_function("", &ConstructVec3Default)
            .constructor_function("float x, float y, float z", &ConstructVec3XYZ)
            .property("float x", asOFFSET(Vec3Value, x))
            .property("float y", asOFFSET(Vec3Value, y))
            .property("float z", asOFFSET(Vec3Value, z));
        if (bindState.failed) {
            outError = bindState.detail;
            return bindState.code;
        }

        RuntimeValueClass<EntityHandle>(engine, "EntityHandle", asOBJ_POD | asOBJ_APP_CLASS_ALLINTS)
            .constructor_function("", &ConstructEntityHandleDefault)
            .property("int edictIndex", asOFFSET(EntityHandle, edictIndex))
            .property("int serialNumber", asOFFSET(EntityHandle, serialNumber))
            .property("uint slotGeneration", asOFFSET(EntityHandle, slotGeneration))
            .property("uint64 mapEpoch", asOFFSET(EntityHandle, mapEpoch));
        if (bindState.failed) {
            outError = bindState.detail;
            return bindState.code;
        }
    } catch (...) {
        outError = "Exception while registering value types";
        return asERROR;
    }

    int rc = CheckRc(engine.RegisterObjectMethod("EntityHandle", "bool IsEmpty() const", asFUNCTION(EntityHandleIsEmpty), asCALL_CDECL_OBJFIRST), "EntityHandle::IsEmpty", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("EntityHandle", "bool opEquals(const EntityHandle &in) const", asFUNCTION(EntityHandleEquals), asCALL_CDECL_OBJFIRST), "EntityHandle::opEquals", outError);
    if (rc < 0) return rc;

    rc = CheckRc(engine.RegisterEnum("HookType"), "enum HookType", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "MapPrecache", static_cast<int>(HookType::MapPrecache)), "HookType::MapPrecache", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ServerActivate", static_cast<int>(HookType::ServerActivate)), "HookType::ServerActivate", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "StartFrame", static_cast<int>(HookType::StartFrame)), "HookType::StartFrame", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "EntitySpawn", static_cast<int>(HookType::EntitySpawn)), "HookType::EntitySpawn", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ClientConnect", static_cast<int>(HookType::ClientConnect)), "HookType::ClientConnect", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ClientPutInServer", static_cast<int>(HookType::ClientPutInServer)), "HookType::ClientPutInServer", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ClientDisconnect", static_cast<int>(HookType::ClientDisconnect)), "HookType::ClientDisconnect", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("HookType", "ServerDeactivate", static_cast<int>(HookType::ServerDeactivate)), "HookType::ServerDeactivate", outError);
    if (rc < 0) return rc;

    rc = CheckRc(engine.RegisterEnum("CommandScope"), "enum CommandScope", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("CommandScope", "ServerOnly", static_cast<int>(CommandScope::ServerOnly)), "CommandScope::ServerOnly", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterEnumValue("CommandScope", "ClientAllowed", static_cast<int>(CommandScope::ClientAllowed)), "CommandScope::ClientAllowed", outError);
    if (rc < 0) return rc;

    rc = CheckRc(engine.RegisterFuncdef("void HookCallback()"), "funcdef HookCallback", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterFuncdef("void EntityHookCallback(EntityHandle)"), "funcdef EntityHookCallback", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterFuncdef("void ClientHookCallback(int)"), "funcdef ClientHookCallback", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterFuncdef("void CommandCallback(const string &in, int)"), "funcdef CommandCallback", outError);
    if (rc < 0) return rc;

    {
        ScopedNamespace ns(engine, "Log");
        rc = CheckRc(engine.RegisterGlobalFunction("void Info(const string &in)", asFUNCTION(LogInfoFn), asCALL_CDECL), "Log::Info", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void Warning(const string &in)", asFUNCTION(LogWarningFn), asCALL_CDECL), "Log::Warning", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void Error(const string &in)", asFUNCTION(LogErrorFn), asCALL_CDECL), "Log::Error", outError);
        if (rc < 0) return rc;
    }

    {
        ScopedNamespace ns(engine, "Hooks");
        rc = CheckRc(engine.RegisterGlobalFunction("bool Register(HookType, HookCallback@)", asFUNCTION(HooksRegisterSimple), asCALL_CDECL), "Hooks::Register", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool Unregister(HookType, HookCallback@)", asFUNCTION(HooksUnregisterSimple), asCALL_CDECL), "Hooks::Unregister", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool RegisterEntity(HookType, EntityHookCallback@)", asFUNCTION(HooksRegisterEntity), asCALL_CDECL), "Hooks::RegisterEntity", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool UnregisterEntity(HookType, EntityHookCallback@)", asFUNCTION(HooksUnregisterEntity), asCALL_CDECL), "Hooks::UnregisterEntity", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool RegisterClient(HookType, ClientHookCallback@)", asFUNCTION(HooksRegisterClient), asCALL_CDECL), "Hooks::RegisterClient", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool UnregisterClient(HookType, ClientHookCallback@)", asFUNCTION(HooksUnregisterClient), asCALL_CDECL), "Hooks::UnregisterClient", outError);
        if (rc < 0) return rc;
    }

    {
        ScopedNamespace ns(engine, "Commands");
        rc = CheckRc(engine.RegisterGlobalFunction("bool Register(const string &in, CommandScope, CommandCallback@)", asFUNCTION(CommandsRegister), asCALL_CDECL), "Commands::Register", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool Unregister(const string &in)", asFUNCTION(CommandsUnregister), asCALL_CDECL), "Commands::Unregister", outError);
        if (rc < 0) return rc;
    }

    {
        ScopedNamespace ns(engine, "Modules");
        rc = CheckRc(engine.RegisterGlobalFunction("bool RequestSelfUnload()", asFUNCTION(ModulesRequestSelfUnload), asCALL_CDECL), "Modules::RequestSelfUnload", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("string GetCurrentName()", asFUNCTION(ModulesGetCurrentName), asCALL_CDECL), "Modules::GetCurrentName", outError);
        if (rc < 0) return rc;
    }

    {
        ScopedNamespace ns(engine, "Server");
        rc = CheckRc(engine.RegisterGlobalFunction("string GetMapName()", asFUNCTION(ServerGetMapName), asCALL_CDECL), "Server::GetMapName", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("float GetTime()", asFUNCTION(ServerGetTime), asCALL_CDECL), "Server::GetTime", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("uint64 GetMapEpoch()", asFUNCTION(ServerGetMapEpoch), asCALL_CDECL), "Server::GetMapEpoch", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("int GetMaxEntities()", asFUNCTION(ServerGetMaxEntities), asCALL_CDECL), "Server::GetMaxEntities", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool IsLoading()", asFUNCTION(ServerIsLoading), asCALL_CDECL), "Server::IsLoading", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool IsHandleValid(const EntityHandle &in)", asFUNCTION(ServerIsHandleValid), asCALL_CDECL), "Server::IsHandleValid", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("EntityHandle GetEntityHandle(int)", asFUNCTION(ServerGetEntityHandle), asCALL_CDECL), "Server::GetEntityHandle", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("EntityHandle FindEntityByClassname(const EntityHandle &in, const string &in)", asFUNCTION(ServerFindEntityByClassname), asCALL_CDECL), "Server::FindEntityByClassname", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("string GetEntityClassname(const EntityHandle &in)", asFUNCTION(ServerGetEntityClassname), asCALL_CDECL), "Server::GetEntityClassname", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("string GetEntityTargetname(const EntityHandle &in)", asFUNCTION(ServerGetEntityTargetname), asCALL_CDECL), "Server::GetEntityTargetname", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("Vec3 GetEntityOrigin(const EntityHandle &in)", asFUNCTION(ServerGetEntityOrigin), asCALL_CDECL), "Server::GetEntityOrigin", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("float GetEntityHealth(const EntityHandle &in)", asFUNCTION(ServerGetEntityHealth), asCALL_CDECL), "Server::GetEntityHealth", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("EntityHandle CreateEntity(const string &in)", asFUNCTION(ServerCreateEntity), asCALL_CDECL), "Server::CreateEntity", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool RemoveEntity(const EntityHandle &in)", asFUNCTION(ServerRemoveEntity), asCALL_CDECL), "Server::RemoveEntity", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool SetEntityHealth(const EntityHandle &in, float)", asFUNCTION(ServerSetEntityHealth), asCALL_CDECL), "Server::SetEntityHealth", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("void ClientPrint(int, const string &in)", asFUNCTION(ServerClientPrint), asCALL_CDECL), "Server::ClientPrint", outError);
        if (rc < 0) return rc;
    }

    rc = CheckRc(engine.RegisterObjectType("CBaseMonsterAdapter", 0, asOBJ_REF), "type CBaseMonsterAdapter", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("CBaseMonsterAdapter", asBEHAVE_ADDREF, "void f()", asMETHOD(CBaseMonsterAdapter, AddRef), asCALL_THISCALL), "CBaseMonsterAdapter::AddRef", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("CBaseMonsterAdapter", asBEHAVE_RELEASE, "void f()", asMETHOD(CBaseMonsterAdapter, Release), asCALL_THISCALL), "CBaseMonsterAdapter::Release", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBaseMonsterAdapter", "bool IsValid() const", asMETHOD(CBaseMonsterAdapter, IsValid), asCALL_THISCALL), "CBaseMonsterAdapter::IsValid", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBaseMonsterAdapter", "EntityHandle GetHandle() const", asMETHOD(CBaseMonsterAdapter, GetHandle), asCALL_THISCALL), "CBaseMonsterAdapter::GetHandle", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBaseMonsterAdapter", "string GetClassname() const", asMETHOD(CBaseMonsterAdapter, GetClassname), asCALL_THISCALL), "CBaseMonsterAdapter::GetClassname", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBaseMonsterAdapter", "int Classify() const", asMETHOD(CBaseMonsterAdapter, Classify), asCALL_THISCALL), "CBaseMonsterAdapter::Classify", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBaseMonsterAdapter", "bool IsAlive() const", asMETHOD(CBaseMonsterAdapter, IsAlive), asCALL_THISCALL), "CBaseMonsterAdapter::IsAlive", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBaseMonsterAdapter", "int ApplyTakeDamage(float, int)", asMETHOD(CBaseMonsterAdapter, ApplyTakeDamage), asCALL_THISCALL), "CBaseMonsterAdapter::ApplyTakeDamage", outError);
    if (rc < 0) return rc;

    rc = CheckRc(engine.RegisterObjectType("CBasePlayerWeaponAdapter", 0, asOBJ_REF), "type CBasePlayerWeaponAdapter", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("CBasePlayerWeaponAdapter", asBEHAVE_ADDREF, "void f()", asMETHOD(CBasePlayerWeaponAdapter, AddRef), asCALL_THISCALL), "CBasePlayerWeaponAdapter::AddRef", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("CBasePlayerWeaponAdapter", asBEHAVE_RELEASE, "void f()", asMETHOD(CBasePlayerWeaponAdapter, Release), asCALL_THISCALL), "CBasePlayerWeaponAdapter::Release", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBasePlayerWeaponAdapter", "bool IsValid() const", asMETHOD(CBasePlayerWeaponAdapter, IsValid), asCALL_THISCALL), "CBasePlayerWeaponAdapter::IsValid", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBasePlayerWeaponAdapter", "EntityHandle GetHandle() const", asMETHOD(CBasePlayerWeaponAdapter, GetHandle), asCALL_THISCALL), "CBasePlayerWeaponAdapter::GetHandle", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBasePlayerWeaponAdapter", "string GetClassname() const", asMETHOD(CBasePlayerWeaponAdapter, GetClassname), asCALL_THISCALL), "CBasePlayerWeaponAdapter::GetClassname", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBasePlayerWeaponAdapter", "int PrimaryAmmoIndex() const", asMETHOD(CBasePlayerWeaponAdapter, PrimaryAmmoIndex), asCALL_THISCALL), "CBasePlayerWeaponAdapter::PrimaryAmmoIndex", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBasePlayerWeaponAdapter", "int GetItemSlot() const", asMETHOD(CBasePlayerWeaponAdapter, GetItemSlot), asCALL_THISCALL), "CBasePlayerWeaponAdapter::GetItemSlot", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBasePlayerWeaponAdapter", "bool CanDeploy() const", asMETHOD(CBasePlayerWeaponAdapter, CanDeploy), asCALL_THISCALL), "CBasePlayerWeaponAdapter::CanDeploy", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("CBasePlayerWeaponAdapter", "bool IsUseable() const", asMETHOD(CBasePlayerWeaponAdapter, IsUseable), asCALL_THISCALL), "CBasePlayerWeaponAdapter::IsUseable", outError);
    if (rc < 0) return rc;

    rc = CheckRc(engine.RegisterObjectType("TakeDamageContext", 0, asOBJ_REF), "type TakeDamageContext", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("TakeDamageContext", asBEHAVE_ADDREF, "void f()", asMETHOD(TakeDamageContext, AddRef), asCALL_THISCALL), "TakeDamageContext::AddRef", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("TakeDamageContext", asBEHAVE_RELEASE, "void f()", asMETHOD(TakeDamageContext, Release), asCALL_THISCALL), "TakeDamageContext::Release", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("TakeDamageContext", "bool IsExpired() const", asMETHOD(TakeDamageContext, IsExpired), asCALL_THISCALL), "TakeDamageContext::IsExpired", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("TakeDamageContext", "bool HasCalledOriginal() const", asMETHOD(TakeDamageContext, HasCalledOriginal), asCALL_THISCALL), "TakeDamageContext::HasCalledOriginal", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("TakeDamageContext", "int CallOriginal(float, int)", asMETHOD(TakeDamageContext, CallOriginal), asCALL_THISCALL), "TakeDamageContext::CallOriginal", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("TakeDamageContext", "EntityHandle GetSelf() const", asMETHOD(TakeDamageContext, GetSelf), asCALL_THISCALL), "TakeDamageContext::GetSelf", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("TakeDamageContext", "EntityHandle GetInflictor() const", asMETHOD(TakeDamageContext, GetInflictor), asCALL_THISCALL), "TakeDamageContext::GetInflictor", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("TakeDamageContext", "EntityHandle GetAttacker() const", asMETHOD(TakeDamageContext, GetAttacker), asCALL_THISCALL), "TakeDamageContext::GetAttacker", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("TakeDamageContext", "float GetDamage() const", asMETHOD(TakeDamageContext, GetDamage), asCALL_THISCALL), "TakeDamageContext::GetDamage", outError);
    if (rc < 0) return rc;
    rc = CheckRc(engine.RegisterObjectMethod("TakeDamageContext", "int GetBitsDamageType() const", asMETHOD(TakeDamageContext, GetBitsDamageType), asCALL_THISCALL), "TakeDamageContext::GetBitsDamageType", outError);
    if (rc < 0) return rc;

    rc = CheckRc(engine.RegisterFuncdef("int ZombieTakeDamageCallback(TakeDamageContext@)"), "funcdef ZombieTakeDamageCallback", outError);
    if (rc < 0) return rc;

    {
        ScopedNamespace ns(engine, "Dispatch");
        rc = CheckRc(engine.RegisterGlobalFunction("bool RegisterZombieTakeDamage(ZombieTakeDamageCallback@)", asFUNCTION(DispatchRegisterZombieTakeDamage), asCALL_CDECL), "Dispatch::RegisterZombieTakeDamage", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool UnregisterZombieTakeDamage()", asFUNCTION(DispatchUnregisterZombieTakeDamage), asCALL_CDECL), "Dispatch::UnregisterZombieTakeDamage", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool HasZombieTakeDamageOverride()", asFUNCTION(DispatchHasZombieTakeDamageOverride), asCALL_CDECL), "Dispatch::HasZombieTakeDamageOverride", outError);
        if (rc < 0) return rc;
    }

    {
        ScopedNamespace ns(engine, "EntityFactory");
        rc = CheckRc(engine.RegisterGlobalFunction("bool RegisterMonster(const string &in, const string &in)", asFUNCTION(EntityFactoryRegisterMonster), asCALL_CDECL), "EntityFactory::RegisterMonster", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool RegisterWeapon(const string &in, const string &in)", asFUNCTION(EntityFactoryRegisterWeapon), asCALL_CDECL), "EntityFactory::RegisterWeapon", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool SpawnMonsterInstance(const string &in, const EntityHandle &in)", asFUNCTION(EntityFactorySpawnMonsterInstance), asCALL_CDECL), "EntityFactory::SpawnMonsterInstance", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool SpawnWeaponInstance(const string &in, const EntityHandle &in)", asFUNCTION(EntityFactorySpawnWeaponInstance), asCALL_CDECL), "EntityFactory::SpawnWeaponInstance", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("bool ReleaseInstance(const EntityHandle &in)", asFUNCTION(EntityFactoryReleaseInstance), asCALL_CDECL), "EntityFactory::ReleaseInstance", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("uint GetFactoryCount()", asFUNCTION(EntityFactoryGetFactoryCount), asCALL_CDECL), "EntityFactory::GetFactoryCount", outError);
        if (rc < 0) return rc;
        rc = CheckRc(engine.RegisterGlobalFunction("uint GetInstanceCount()", asFUNCTION(EntityFactoryGetInstanceCount), asCALL_CDECL), "EntityFactory::GetInstanceCount", outError);
        if (rc < 0) return rc;
    }

    return asSUCCESS;
}

}
