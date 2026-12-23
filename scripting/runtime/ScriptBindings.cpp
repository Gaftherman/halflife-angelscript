#include "scripting/runtime/ScriptBindings.h"

#include <type_traits>

#include <asbind20/asbind.hpp>

#include "scripting/runtime/EntityHandle.h"
#include "scripting/runtime/IGoldSrcHost.h"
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

    return asSUCCESS;
}

}
