#include "scripting/client/ClientScriptRuntime.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <scriptbuilder/scriptbuilder.h>

#include "scripting/client/IClientHost.h"
#include "scripting/core/ScriptMetadata.h"

namespace hl::scripting::client {

inline constexpr asPWORD kClientRuntimeUserDataId = 0x434C4153u;

class ClientScriptRuntime::HostAdapter final : public IGoldSrcHost {
public:
    explicit HostAdapter(IClientHost& host) : m_client(host) {}

    void LogInfo(const std::string& m) noexcept override {
        m_client.LogInfo(m);
    }
    void LogWarning(const std::string& m) noexcept override {
        m_client.LogWarning(m);
    }
    void LogError(const std::string& m) noexcept override {
        m_client.LogError(m);
    }
    std::string GetGameDir() const override {
        return m_client.GetGameDir();
    }
    std::string GetMapName() const override {
        return m_client.GetMapName();
    }
    float GetTime() const noexcept override {
        return m_client.GetTime();
    }
    int GetMaxEntities() const noexcept override {
        return 0;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return m_client.IsRuntimeEnabled();
    }
    int GetBudgetMs() const noexcept override {
        return m_client.GetBudgetMs();
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return m_client.GetBudgetSteps();
    }
    bool IsEdictSlotLive(int) const noexcept override {
        return false;
    }
    int GetEdictSerial(int) const noexcept override {
        return 0;
    }
    std::string GetEntityClassname(int) const override {
        return "";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return {};
    }
    float GetEntityHealth(int) const noexcept override {
        return 0.0f;
    }
    bool SetEntityHealth(int, float) noexcept override {
        return false;
    }
    int CreateNamedEntity(const std::string&) override {
        return -1;
    }
    bool RemoveEntity(int) noexcept override {
        return false;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string& msg) noexcept override {
        m_client.ConsolePrint(msg);
    }
    int GetJitMode() const noexcept override {
        return m_client.GetJitMode();
    }

private:
    IClientHost& m_client;
};

namespace {

ClientScriptRuntime* ActiveClientRuntime() noexcept {
    if (void* tls = ScriptContextPool::GetActiveUserRuntime()) {
        return static_cast<ClientScriptRuntime*>(tls);
    }
    asIScriptContext* ctx = asGetActiveContext();
    if (ctx == nullptr || ctx->GetEngine() == nullptr) {
        return nullptr;
    }
    return static_cast<ClientScriptRuntime*>(ctx->GetEngine()->GetUserData(kClientRuntimeUserDataId));
}

struct ScopedNs {
    asIScriptEngine& e;
    ScopedNs(asIScriptEngine& eng, const char* ns) : e(eng) {
        e.SetDefaultNamespace(ns);
    }
    ~ScopedNs() {
        e.SetDefaultNamespace("");
    }
};

int RcCheck(int rc, const char* label, std::string& err) {
    if (rc < 0) {
        err = std::string(label) + " failed (" + std::to_string(rc) + ")";
    }
    return rc;
}

void ClLogInfo(const std::string& m) {
    if (auto* r = ActiveClientRuntime())
        r->GetHost().LogInfo(m);
}
void ClLogWarn(const std::string& m) {
    if (auto* r = ActiveClientRuntime())
        r->GetHost().LogWarning(m);
}
void ClLogErr(const std::string& m) {
    if (auto* r = ActiveClientRuntime())
        r->GetHost().LogError(m);
}

std::string ClGetMapName() {
    auto* r = ActiveClientRuntime();
    return r ? r->GetCurrentMap() : "";
}
float ClGetTime() {
    auto* r = ActiveClientRuntime();
    return r ? r->GetHost().GetTime() : 0.0f;
}
int ClGetWidth() {
    auto* r = ActiveClientRuntime();
    return r ? r->GetHost().GetScreenWidth() : 0;
}
int ClGetHeight() {
    auto* r = ActiveClientRuntime();
    return r ? r->GetHost().GetScreenHeight() : 0;
}
float ClGetCvarFloat(const std::string& name) {
    auto* r = ActiveClientRuntime();
    return r ? r->GetHost().GetCvarFloat(name) : 0.0f;
}
std::string ClGetCvarString(const std::string& name) {
    auto* r = ActiveClientRuntime();
    return r ? r->GetHost().GetCvarString(name) : "";
}
void ClConsolePrint(const std::string& msg) {
    if (auto* r = ActiveClientRuntime())
        r->GetHost().ConsolePrint(msg);
}
void ClPlaySound(const std::string& path, float vol) {
    if (auto* r = ActiveClientRuntime())
        r->GetHost().PlaySound(path, vol);
}

void HudDrawString(int x, int y, const std::string& text, int r, int g, int b) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().DrawString(x, y, text, r, g, b);
}
void HudFillRGBA(int x, int y, int w, int h, int r, int g, int b, int a) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().FillRGBA(x, y, w, h, r, g, b, a);
}

void DefSetStr(const std::string& k, const std::string& v) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetDefs().SetString(k, v, DefScope::Map);
}
void DefSetFloat(const std::string& k, float v) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetDefs().SetFloat(k, v, DefScope::Map);
}
void DefSetInt(const std::string& k, int v) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetDefs().SetInt(k, v, DefScope::Map);
}
void DefSetGlobalStr(const std::string& k, const std::string& v) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetDefs().SetString(k, v, DefScope::Global);
}
std::string DefGetStr(const std::string& k, const std::string& fb) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetDefs().GetString(k, fb) : fb;
}
float DefGetFloat(const std::string& k, float fb) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetDefs().GetFloat(k, fb) : fb;
}
int DefGetInt(const std::string& k, int fb) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetDefs().GetInt(k, fb) : fb;
}
bool DefHas(const std::string& k) {
    auto* rt = ActiveClientRuntime();
    return rt && rt->GetDefs().Has(k);
}

bool IsSafeBasename(const std::string& name) noexcept {
    if (name.empty() || name == "." || name == "..") {
        return false;
    }
    for (unsigned char ch : name) {
        if (ch < 0x20 || ch == 0x7f || ch == '/' || ch == '\\' || ch == ':') {
            return false;
        }
    }
    if (name.find("..") != std::string::npos) {
        return false;
    }
    return true;
}

bool IsPathUnderRoot(const std::filesystem::path& candidate, const std::filesystem::path& root) {
    std::error_code ec;
    const auto canonRoot = std::filesystem::weakly_canonical(root, ec);
    if (ec) {
        return false;
    }
    const auto canonCand = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        return false;
    }
    auto rIt = canonRoot.begin();
    auto cIt = canonCand.begin();
    for (; rIt != canonRoot.end(); ++rIt, ++cIt) {
        if (cIt == canonCand.end() || *cIt != *rIt) {
            return false;
        }
    }
    return cIt != canonCand.end();
}

bool ResolveConfinedPath(const std::filesystem::path& root, const std::string& relPath,
                         std::filesystem::path& outPath) {
    if (relPath.empty() || relPath.find('\0') != std::string::npos || relPath.find(':') != std::string::npos) {
        return false;
    }
    const std::filesystem::path rel(relPath);
    if (rel.is_absolute() || rel.has_root_name() || rel.has_root_directory()) {
        return false;
    }
    for (const auto& part : rel) {
        if (part == "..") {
            return false;
        }
    }
    const std::filesystem::path combined = root / rel;
    if (!IsPathUnderRoot(combined, root)) {
        return false;
    }
    std::error_code ec;
    if (std::filesystem::is_symlink(combined, ec)) {
        return false;
    }
    outPath = combined;
    return true;
}

struct ClientIncludeContext {
    std::filesystem::path scriptsRoot;
    IClientHost* host = nullptr;
};

int ClientIncludeCallback(const char* include, const char* from, CScriptBuilder* builder, void* userParam) {
    auto* incCtx = static_cast<ClientIncludeContext*>(userParam);
    if (incCtx == nullptr || include == nullptr || builder == nullptr) {
        return asERROR;
    }
    const std::string incStr(include);
    std::filesystem::path candidate;
    bool ok = false;
    std::error_code ec;
    if (from != nullptr && from[0] != '\0') {
        const std::filesystem::path fromDir = std::filesystem::path(from).parent_path();
        if (IsPathUnderRoot(fromDir, incCtx->scriptsRoot) || fromDir == incCtx->scriptsRoot) {
            std::filesystem::path relCand;
            if (ResolveConfinedPath(fromDir, incStr, relCand) && IsPathUnderRoot(relCand, incCtx->scriptsRoot) &&
                std::filesystem::exists(relCand, ec)) {
                candidate = relCand;
                ok = true;
            }
        }
    }
    if (!ok) {
        ok = ResolveConfinedPath(incCtx->scriptsRoot, incStr, candidate);
    }
    if (!ok) {
        if (incCtx->host != nullptr) {
            incCtx->host->LogError("[cl_as] Blocked include path outside scripts/client: " + incStr);
        }
        return asERROR;
    }
    return builder->AddSectionFromFile(candidate.string().c_str());
}

bool ClRegHookSimple(ClientHookType type, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (type == ClientHookType::VidInit || type == ClientHookType::MapLoad || type == ClientHookType::Shutdown) {
        if (auto* rt = ActiveClientRuntime())
            ok = rt->RegisterHook(type, fn);
    }
    fn->Release();
    return ok;
}
bool ClRegHookRedraw(ClientHookType type, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (type == ClientHookType::Redraw) {
        if (auto* rt = ActiveClientRuntime())
            ok = rt->RegisterHook(type, fn);
    }
    fn->Release();
    return ok;
}
bool ClRegHookFrame(ClientHookType type, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (type == ClientHookType::Frame) {
        if (auto* rt = ActiveClientRuntime())
            ok = rt->RegisterHook(type, fn);
    }
    fn->Release();
    return ok;
}
bool ClRegCmd(const std::string& name, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (auto* rt = ActiveClientRuntime())
        ok = rt->RegisterCommand(name, fn);
    fn->Release();
    return ok;
}

int RegisterClientBindings(asIScriptEngine& engine, ClientScriptRuntime& rt, std::string& outError) {
    engine.SetUserData(&rt, kClientRuntimeUserDataId);
    int rc = RcCheck(engine.RegisterEnum("ClientHookType"), "enum ClientHookType", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterEnumValue("ClientHookType", "VidInit", static_cast<int>(ClientHookType::VidInit)),
                 "VidInit", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterEnumValue("ClientHookType", "MapLoad", static_cast<int>(ClientHookType::MapLoad)),
                 "MapLoad", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterEnumValue("ClientHookType", "Redraw", static_cast<int>(ClientHookType::Redraw)),
                 "Redraw", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterEnumValue("ClientHookType", "Frame", static_cast<int>(ClientHookType::Frame)), "Frame",
                 outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterEnumValue("ClientHookType", "Shutdown", static_cast<int>(ClientHookType::Shutdown)),
                 "Shutdown", outError);
    if (rc < 0)
        return rc;

    rc = RcCheck(engine.RegisterFuncdef("void ClientSimpleHook()"), "funcdef ClientSimpleHook", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterFuncdef("void ClientRedrawHook(float, int)"), "funcdef ClientRedrawHook", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterFuncdef("void ClientFrameHook(double)"), "funcdef ClientFrameHook", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterFuncdef("void ClientCmdHook()"), "funcdef ClientCmdHook", outError);
    if (rc < 0)
        return rc;

    {
        ScopedNs ns(engine, "Log");
        rc = RcCheck(engine.RegisterGlobalFunction("void Info(const string &in)", asFUNCTION(ClLogInfo), asCALL_CDECL),
                     "Log::Info", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(
            engine.RegisterGlobalFunction("void Warning(const string &in)", asFUNCTION(ClLogWarn), asCALL_CDECL),
            "Log::Warning", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("void Error(const string &in)", asFUNCTION(ClLogErr), asCALL_CDECL),
                     "Log::Error", outError);
        if (rc < 0)
            return rc;
    }
    {
        ScopedNs ns(engine, "Client");
        rc = RcCheck(engine.RegisterGlobalFunction("string GetMapName()", asFUNCTION(ClGetMapName), asCALL_CDECL),
                     "Client::GetMapName", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("float GetTime()", asFUNCTION(ClGetTime), asCALL_CDECL),
                     "Client::GetTime", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("int GetScreenWidth()", asFUNCTION(ClGetWidth), asCALL_CDECL),
                     "Client::GetScreenWidth", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("int GetScreenHeight()", asFUNCTION(ClGetHeight), asCALL_CDECL),
                     "Client::GetScreenHeight", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("float GetCvarFloat(const string &in)", asFUNCTION(ClGetCvarFloat),
                                                   asCALL_CDECL),
                     "Client::GetCvarFloat", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("string GetCvarString(const string &in)",
                                                   asFUNCTION(ClGetCvarString), asCALL_CDECL),
                     "Client::GetCvarString", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("void ConsolePrint(const string &in)", asFUNCTION(ClConsolePrint),
                                                   asCALL_CDECL),
                     "Client::ConsolePrint", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("void PlaySound(const string &in, float vol = 1.0f)",
                                                   asFUNCTION(ClPlaySound), asCALL_CDECL),
                     "Client::PlaySound", outError);
        if (rc < 0)
            return rc;
    }
    {
        ScopedNs ns(engine, "Hud");
        rc = RcCheck(engine.RegisterGlobalFunction("void DrawString(int, int, const string &in, int, int, int)",
                                                   asFUNCTION(HudDrawString), asCALL_CDECL),
                     "Hud::DrawString", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("void FillRGBA(int, int, int, int, int, int, int, int)",
                                                   asFUNCTION(HudFillRGBA), asCALL_CDECL),
                     "Hud::FillRGBA", outError);
        if (rc < 0)
            return rc;
    }
    {
        ScopedNs ns(engine, "ClientDefs");
        rc = RcCheck(engine.RegisterGlobalFunction("void SetString(const string &in, const string &in)",
                                                   asFUNCTION(DefSetStr), asCALL_CDECL),
                     "ClientDefs::SetString", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("void SetFloat(const string &in, float)", asFUNCTION(DefSetFloat),
                                                   asCALL_CDECL),
                     "ClientDefs::SetFloat", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(
            engine.RegisterGlobalFunction("void SetInt(const string &in, int)", asFUNCTION(DefSetInt), asCALL_CDECL),
            "ClientDefs::SetInt", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("void SetGlobalString(const string &in, const string &in)",
                                                   asFUNCTION(DefSetGlobalStr), asCALL_CDECL),
                     "ClientDefs::SetGlobalString", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("string GetString(const string &in, const string &in = \"\")",
                                                   asFUNCTION(DefGetStr), asCALL_CDECL),
                     "ClientDefs::GetString", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("float GetFloat(const string &in, float = 0.0f)",
                                                   asFUNCTION(DefGetFloat), asCALL_CDECL),
                     "ClientDefs::GetFloat", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(
            engine.RegisterGlobalFunction("int GetInt(const string &in, int = 0)", asFUNCTION(DefGetInt), asCALL_CDECL),
            "ClientDefs::GetInt", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("bool Has(const string &in)", asFUNCTION(DefHas), asCALL_CDECL),
                     "ClientDefs::Has", outError);
        if (rc < 0)
            return rc;
    }
    {
        ScopedNs ns(engine, "ClientHooks");
        rc = RcCheck(engine.RegisterGlobalFunction("bool Register(ClientHookType, ClientSimpleHook@)",
                                                   asFUNCTION(ClRegHookSimple), asCALL_CDECL),
                     "ClientHooks::Register", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("bool RegisterRedraw(ClientHookType, ClientRedrawHook@)",
                                                   asFUNCTION(ClRegHookRedraw), asCALL_CDECL),
                     "ClientHooks::RegisterRedraw", outError);
        if (rc < 0)
            return rc;
        rc = RcCheck(engine.RegisterGlobalFunction("bool RegisterFrame(ClientHookType, ClientFrameHook@)",
                                                   asFUNCTION(ClRegHookFrame), asCALL_CDECL),
                     "ClientHooks::RegisterFrame", outError);
        if (rc < 0)
            return rc;
    }
    {
        ScopedNs ns(engine, "ClientCommands");
        rc = RcCheck(engine.RegisterGlobalFunction("bool Register(const string &in, ClientCmdHook@)",
                                                   asFUNCTION(ClRegCmd), asCALL_CDECL),
                     "ClientCommands::Register", outError);
        if (rc < 0)
            return rc;
    }
    return asSUCCESS;
}

std::vector<std::string> ParsePluginsList(const std::filesystem::path& clientDir) {
    std::vector<std::string> out;
    const std::filesystem::path jsonPath = clientDir / "plugins.json";
    std::ifstream in(jsonPath);
    if (!in.is_open()) {
        return out;
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::size_t pos = text.find("\"plugins\"");
    if (pos == std::string::npos) {
        return out;
    }
    pos = text.find('[', pos);
    const std::size_t end = text.find(']', pos == std::string::npos ? 0 : pos);
    if (pos == std::string::npos || end == std::string::npos || end <= pos) {
        return out;
    }
    std::size_t cur = pos + 1;
    while (cur < end) {
        const std::size_t q1 = text.find('"', cur);
        if (q1 == std::string::npos || q1 >= end)
            break;
        const std::size_t q2 = text.find('"', q1 + 1);
        if (q2 == std::string::npos || q2 >= end)
            break;
        const std::string entry = text.substr(q1 + 1, q2 - q1 - 1);
        if (!entry.empty())
            out.push_back(entry);
        cur = q2 + 1;
    }
    return out;
}

} // namespace

ClientScriptRuntime::ClientScriptRuntime() = default;

ClientScriptRuntime::~ClientScriptRuntime() noexcept {
    Shutdown();
}

void ClientScriptRuntime::AttachHost(IClientHost& host) {
    m_host = &host;
    m_hostAdapter = std::make_unique<HostAdapter>(host);
    m_hooks.assign(5, {});
}

bool ClientScriptRuntime::EnsureInitialized(std::string& outError) {
    outError.clear();
    if (m_initialized) {
        SyncBudgetFromHost();
        return true;
    }
    if (m_host == nullptr || m_hostAdapter == nullptr) {
        outError = "ClientScriptRuntime host is not attached";
        return false;
    }
    if (!m_host->IsRuntimeEnabled()) {
        return true;
    }

    ScriptEngineConfig cfg;
    cfg.messageSink = EngineMessageSink;
    cfg.messageUserData = this;
    cfg.applicationRegistrar = RegistrarCallback;
    cfg.applicationUserData = this;
    cfg.registerDefaultArray = true;

    if (!m_engine.Initialize(cfg, outError)) {
        m_host->LogError("[cl_as] ScriptEngine init failed: " + outError);
        return false;
    }

    BudgetConfig budget;
    budget.budgetMs = m_host->GetBudgetMs();
    budget.budgetSteps = m_host->GetBudgetSteps();
    m_pool.AttachUserRuntime(this);
    if (!m_pool.Attach(m_engine.Ref(), *m_hostAdapter, budget, outError)) {
        m_pool.DetachCallbacks();
        m_pool.DrainAndRelease();
        m_lastRemainingRefs = m_engine.Shutdown();
        return false;
    }

    const int rawMode = m_host->GetJitMode();
    const JitMode jmode = (rawMode <= 0) ? JitMode::Off : (rawMode >= 2 ? JitMode::MaxPerf : JitMode::SafeFast);
    std::string jitErr;
    if (!m_jit.Attach(m_engine.Ref(), ScriptJitManager::MakePreset(jmode), jitErr)) {
        m_host->LogError("[cl_as][jit] Attach failed (using interpreter): " + jitErr);
    }

    m_initialized = true;
    m_pluginsLoaded = false;
    LoadPersistentPlugins();
    return true;
}

int ClientScriptRuntime::Shutdown() noexcept {
    if (!m_initialized && !m_engine.IsValid()) {
        return m_lastRemainingRefs;
    }
    try {
        DispatchSimpleHook(ClientHookType::Shutdown);
        for (auto& vec : m_hooks) {
            for (auto& h : vec) {
                if (h.func != nullptr)
                    h.func->Release();
            }
            vec.clear();
        }
        for (auto& c : m_commands) {
            if (c.func != nullptr)
                c.func->Release();
        }
        m_commands.clear();
        for (const auto& mod : m_modules) {
            m_pool.DiscardModuleBounded(mod.asModuleName);
        }
        m_modules.clear();
        m_defs.ClearAll();
        if (m_engine.IsValid()) {
            m_pool.RunBoundedGC(4);
        }
    } catch (...) {
    }
    m_pool.EnterShutdownMode();
    m_pool.DrainAndRelease();
    m_lastRemainingRefs = m_engine.Shutdown();
    if (m_lastRemainingRefs != 0) {
        m_jit.DetachBeforeEngineShutdown();
    }
    m_jit.ResetAfterEngineShutdown();
    m_pool.ResetAfterEngineShutdown();
    m_initialized = false;
    m_pluginsLoaded = false;
    m_currentMap.clear();
    return m_lastRemainingRefs;
}

void ClientScriptRuntime::OnVidInit() {
    std::string err;
    if (!EnsureInitialized(err) || !m_initialized) {
        return;
    }
    DispatchSimpleHook(ClientHookType::VidInit);
}

void ClientScriptRuntime::OnMapChanged(const std::string& mapName, bool forceReload) {
    if (!mapName.empty() && !IsSafeBasename(mapName)) {
        if (m_host != nullptr) {
            m_host->LogError("[cl_as] Rejected unsafe map name: " + mapName);
        }
        return;
    }
    std::string err;
    if (!EnsureInitialized(err) || !m_initialized) {
        return;
    }
    if (!forceReload && mapName == m_currentMap) {
        return;
    }
    UnloadMapScript();
    m_defs.ClearMapScoped();
    m_currentMap = mapName;
    if (!m_currentMap.empty()) {
        if (!LoadMapScript(m_currentMap, err) && m_host != nullptr) {
            m_host->LogError("[cl_as] Map script load failed: " + err);
        }
        DispatchSimpleHook(ClientHookType::MapLoad);
    }
}

void ClientScriptRuntime::OnRedraw(float time, int intermission) {
    if (!m_initialized) {
        return;
    }
    SyncBudgetFromHost();
    const auto t0 = std::chrono::steady_clock::now();
    DispatchRedrawHook(time, intermission);
    const auto us = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
    m_pool.RecordFrameDispatch(us);
}

void ClientScriptRuntime::OnFrame(double time) {
    if (!m_initialized) {
        return;
    }
    SyncBudgetFromHost();
    DispatchFrameHook(time);
}

bool ClientScriptRuntime::ReloadAll(std::string& outError) {
    const std::string prevMap = m_currentMap;
    Shutdown();
    if (!EnsureInitialized(outError)) {
        return false;
    }
    if (!m_initialized) {
        return true;
    }
    if (!prevMap.empty()) {
        OnMapChanged(prevMap);
    }
    return true;
}

bool ClientScriptRuntime::ExecuteCommand(const std::string& name, std::string& outError) {
    outError.clear();
    if (!m_initialized) {
        outError = "Client runtime is not initialized";
        return false;
    }
    for (const auto& cmd : m_commands) {
        if (cmd.name == name && cmd.func != nullptr) {
            ExecutionResult res = m_pool.ExecuteFunction(*cmd.func, cmd.moduleId, false);
            if (res.status != ExecutionStatus::Ok) {
                outError = res.diagnostic;
                return false;
            }
            return true;
        }
    }
    outError = "Client command not found: " + name;
    return false;
}

bool ClientScriptRuntime::RegisterHook(ClientHookType type, asIScriptFunction* func) {
    const std::size_t idx = static_cast<std::size_t>(type);
    if (func == nullptr || idx >= m_hooks.size() || !m_pool.IsCurrentModuleLoading()) {
        return false;
    }
    func->AddRef();
    m_hooks[idx].push_back({m_pool.GetCurrentModuleId(), func});
    return true;
}

bool ClientScriptRuntime::RegisterCommand(const std::string& name, asIScriptFunction* func) {
    if (name.empty() || func == nullptr || !m_pool.IsCurrentModuleLoading()) {
        return false;
    }
    for (const auto& c : m_commands) {
        if (c.name == name) {
            return false;
        }
    }
    func->AddRef();
    m_commands.push_back({m_pool.GetCurrentModuleId(), name, func});
    return true;
}

bool ClientScriptRuntime::IsInitialized() const noexcept {
    return m_initialized;
}
const std::string& ClientScriptRuntime::GetCurrentMap() const noexcept {
    return m_currentMap;
}
int ClientScriptRuntime::GetLastRemainingRefs() const noexcept {
    return m_lastRemainingRefs;
}
ClientDefsStore& ClientScriptRuntime::GetDefs() noexcept {
    return m_defs;
}
const ClientDefsStore& ClientScriptRuntime::GetDefs() const noexcept {
    return m_defs;
}
IClientHost& ClientScriptRuntime::GetHost() noexcept {
    return *m_host;
}
const IClientHost& ClientScriptRuntime::GetHost() const noexcept {
    return *m_host;
}
ScriptJitManager& ClientScriptRuntime::GetJitManager() noexcept {
    return m_jit;
}
const ScriptContextPool& ClientScriptRuntime::GetContextPool() const noexcept {
    return m_pool;
}

std::string ClientScriptRuntime::FormatStatus() const {
    std::size_t hookCount = 0;
    for (const auto& v : m_hooks)
        hookCount += v.size();
    std::ostringstream oss;
    oss << "[cl_as] status"
        << " enabled=" << (m_host != nullptr && m_host->IsRuntimeEnabled() ? 1 : 0)
        << " vm=" << (m_initialized ? "ready" : "none") << " map=" << (m_currentMap.empty() ? "none" : m_currentMap)
        << " modules=" << m_modules.size() << " hooks=" << hookCount << " commands=" << m_commands.size()
        << " map_defs=" << m_defs.CountMapScoped() << " global_defs=" << m_defs.CountGlobal()
        << " jit_backend=" << ScriptJitManager::BackendName() << " jit_mode=" << static_cast<int>(m_jit.GetMode())
        << " remaining_refs=" << m_lastRemainingRefs;
    return oss.str();
}

std::string ClientScriptRuntime::FormatProfileReport() const {
    return m_pool.FormatProfileReport("[cl_as]");
}

void ClientScriptRuntime::ResetProfileSamples() noexcept {
    m_pool.ResetProfileSamples();
}

void ClientScriptRuntime::EngineMessageSink(const ScriptMessage& msg, void* userData) noexcept {
    auto* self = static_cast<ClientScriptRuntime*>(userData);
    if (self == nullptr || self->m_host == nullptr)
        return;
    try {
        std::string line = "[cl_as] " + msg.section + ":" + std::to_string(msg.row) + ":" + std::to_string(msg.column) +
                           " " + msg.text;
        if (msg.type == asMSGTYPE_ERROR)
            self->m_host->LogError(line);
        else if (msg.type == asMSGTYPE_WARNING)
            self->m_host->LogWarning(line);
        else
            self->m_host->LogInfo(line);
    } catch (...) {
    }
}

int ClientScriptRuntime::RegistrarCallback(asIScriptEngine& engine, void* userData, std::string& outError) noexcept {
    auto* self = static_cast<ClientScriptRuntime*>(userData);
    if (self == nullptr)
        return asERROR;
    try {
        return RegisterClientBindings(engine, *self, outError);
    } catch (...) {
        outError = "Exception in RegisterClientBindings";
        return asERROR;
    }
}

void ClientScriptRuntime::LoadPersistentPlugins() {
    if (m_pluginsLoaded || m_host == nullptr || !m_initialized)
        return;
    m_pluginsLoaded = true;
    const std::filesystem::path clientDir = std::filesystem::path(m_host->GetGameDir()) / "scripts" / "client";
    for (const std::string& rel : ParsePluginsList(clientDir)) {
        std::filesystem::path full;
        if (!ResolveConfinedPath(clientDir, rel, full)) {
            m_host->LogError("[cl_as] Blocked unsafe client plugin path: " + rel);
            continue;
        }
        std::error_code ec;
        if (!std::filesystem::exists(full, ec) || !std::filesystem::is_regular_file(full, ec))
            continue;
        const std::string stem = full.stem().string();
        if (!IsSafeBasename(stem)) {
            m_host->LogError("[cl_as] Blocked unsafe client plugin name: " + stem);
            continue;
        }
        std::string err;
        if (!LoadScriptFile(stem, full.string(), false, err)) {
            m_host->LogError("[cl_as] Failed loading client plugin '" + rel + "': " + err);
        }
    }
}

bool ClientScriptRuntime::LoadMapScript(const std::string& mapName, std::string& outError) {
    outError.clear();
    if (m_host == nullptr)
        return true;
    if (!IsSafeBasename(mapName)) {
        outError = "Unsafe map name rejected: " + mapName;
        return false;
    }
    const std::filesystem::path mapsDir = std::filesystem::path(m_host->GetGameDir()) / "scripts" / "client" / "maps";
    std::filesystem::path mapFile;
    if (!ResolveConfinedPath(mapsDir, mapName + ".as", mapFile)) {
        outError = "Map script path escaped maps directory: " + mapName;
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(mapFile, ec) || !std::filesystem::is_regular_file(mapFile, ec)) {
        return true;
    }
    return LoadScriptFile("map_" + mapName, mapFile.string(), true, outError);
}

void ClientScriptRuntime::UnloadMapScript() {
    std::vector<ClientModuleRecord> kept;
    for (const auto& rec : m_modules) {
        if (rec.isMapModule) {
            RemoveHooksAndCommandsForModule(rec.id);
            m_pool.DiscardModuleBounded(rec.asModuleName);
        } else {
            kept.push_back(rec);
        }
    }
    m_modules.swap(kept);
    if (m_engine.IsValid()) {
        m_pool.RunBoundedGC(2);
    }
}

bool ClientScriptRuntime::LoadScriptFile(const std::string& logicalName, const std::string& absPath, bool isMapModule,
                                         std::string& outError) {
    outError.clear();
    if (!IsSafeBasename(logicalName)) {
        outError = "Unsafe logical module name: " + logicalName;
        return false;
    }
    const std::uint64_t modId = m_nextModuleId++;
    const std::string asName =
        std::string(isMapModule ? "clmap:" : "clplugin:") + logicalName + "#" + std::to_string(modId);

    ClientIncludeContext incCtx;
    if (m_host != nullptr) {
        incCtx.scriptsRoot = std::filesystem::path(m_host->GetGameDir()) / "scripts" / "client";
        incCtx.host = m_host;
    }

    ScriptContextPool::LoadingScope scope(m_pool);
    CScriptBuilder builder;
    if (m_host != nullptr) {
        builder.SetIncludeCallback(ClientIncludeCallback, &incCtx);
    }
    if (builder.StartNewModule(&m_engine.Ref(), asName.c_str()) < 0) {
        outError = "StartNewModule failed for " + logicalName;
        return false;
    }
    if (builder.AddSectionFromFile(absPath.c_str()) < 0) {
        m_pool.DiscardModuleBounded(asName);
        outError = "AddSectionFromFile failed for " + absPath;
        return false;
    }
    if (builder.BuildModule() < 0) {
        m_pool.DiscardModuleBounded(asName);
        outError = "BuildModule failed for " + logicalName;
        return false;
    }
    asIScriptModule* mod = m_engine.Ref().GetModule(asName.c_str(), asGM_ONLY_IF_EXISTS);
    if (mod == nullptr) {
        outError = "Module missing after build: " + logicalName;
        return false;
    }

    const asUINT funcCount = mod->GetFunctionCount();
    for (asUINT i = 0; i < funcCount; ++i) {
        asIScriptFunction* fn = mod->GetFunctionByIndex(i);
        if (fn == nullptr) {
            continue;
        }
        const auto rawMeta = builder.GetMetadataForFunc(fn);
        if (rawMeta.empty()) {
            continue;
        }
        ParsedMetadata pm;
        if (!ScriptMetadataParser::ParseList(rawMeta, pm, outError)) {
            RemoveHooksAndCommandsForModule(modId);
            m_pool.DiscardModuleBounded(asName);
            outError = std::string("Client metadata error on '") + fn->GetName() + "': " + outError;
            return false;
        }
        if (pm.overrideTarget.has_value() || pm.entityClassname.has_value() || pm.factoryFunc.has_value() ||
            pm.keyValue.has_value() || pm.range.has_value() || pm.save || pm.priority.has_value() || pm.serverOnly ||
            pm.clientAllowed) {
            RemoveHooksAndCommandsForModule(modId);
            m_pool.DiscardModuleBounded(asName);
            outError = std::string("Unsupported client function metadata on '") + fn->GetName() + "'";
            return false;
        }
        if (pm.hookName.has_value()) {
            ClientHookType ht = ClientHookType::VidInit;
            const std::string& hn = *pm.hookName;
            bool known = true;
            if (hn == "VidInit")
                ht = ClientHookType::VidInit;
            else if (hn == "MapLoad")
                ht = ClientHookType::MapLoad;
            else if (hn == "Redraw")
                ht = ClientHookType::Redraw;
            else if (hn == "Frame")
                ht = ClientHookType::Frame;
            else if (hn == "Shutdown")
                ht = ClientHookType::Shutdown;
            else
                known = false;
            if (!known) {
                RemoveHooksAndCommandsForModule(modId);
                m_pool.DiscardModuleBounded(asName);
                outError = "Unknown client hook: " + hn;
                return false;
            }
            bool sigOk = fn->GetReturnTypeId() == asTYPEID_VOID;
            if (ht == ClientHookType::Redraw) {
                int t0 = 0, t1 = 0;
                sigOk = sigOk && fn->GetParamCount() == 2 && fn->GetParam(0, &t0) >= 0 && t0 == asTYPEID_FLOAT &&
                        fn->GetParam(1, &t1) >= 0 && t1 == asTYPEID_INT32;
            } else if (ht == ClientHookType::Frame) {
                int t0 = 0;
                sigOk = sigOk && fn->GetParamCount() == 1 && fn->GetParam(0, &t0) >= 0 && t0 == asTYPEID_DOUBLE;
            } else {
                sigOk = sigOk && fn->GetParamCount() == 0;
            }
            if (!sigOk) {
                RemoveHooksAndCommandsForModule(modId);
                m_pool.DiscardModuleBounded(asName);
                outError = std::string("Invalid signature for client hook '") + hn + "' on '" + fn->GetName() + "'";
                return false;
            }
            fn->AddRef();
            m_hooks[static_cast<std::size_t>(ht)].push_back({modId, fn});
        }
        if (pm.commandName.has_value()) {
            if (fn->GetReturnTypeId() != asTYPEID_VOID || fn->GetParamCount() != 0) {
                RemoveHooksAndCommandsForModule(modId);
                m_pool.DiscardModuleBounded(asName);
                outError = std::string("Client command '") + *pm.commandName + "' must have signature void f()";
                return false;
            }
            for (const auto& existing : m_commands) {
                if (existing.name == *pm.commandName) {
                    RemoveHooksAndCommandsForModule(modId);
                    m_pool.DiscardModuleBounded(asName);
                    outError = "Duplicate client command: " + *pm.commandName;
                    return false;
                }
            }
            fn->AddRef();
            m_commands.push_back({modId, *pm.commandName, fn});
        }
    }

    if (m_jit.IsAttached() && m_host != nullptr) {
        const std::filesystem::path aotRoot =
            std::filesystem::path(m_host->GetGameDir()) / "scripts" / "client" / "aot";
        std::filesystem::path aotBase;
        if (ResolveConfinedPath(aotRoot, logicalName, aotBase)) {
            std::string diag;
            m_jit.TryLoadAot(*mod, aotBase.string(), diag);
            if (!diag.empty()) {
                m_host->LogInfo("[cl_as][jit] " + logicalName + ": " + diag);
            }
        }
    }

    ExecutionResult gr = m_pool.ResetGlobalVars(*mod, modId, true);
    if (gr.status != ExecutionStatus::Ok) {
        RemoveHooksAndCommandsForModule(modId);
        m_pool.DiscardModuleBounded(asName);
        outError = "Global init failed: " + gr.diagnostic;
        return false;
    }

    const char* initName = isMapModule ? "MapInit" : "PluginInit";
    if (asIScriptFunction* initFn = mod->GetFunctionByName(initName)) {
        if (initFn->GetParamCount() != 0) {
            RemoveHooksAndCommandsForModule(modId);
            m_pool.DiscardModuleBounded(asName);
            outError = std::string(initName) + " must take 0 parameters";
            return false;
        }
        ExecutionResult ir = m_pool.ExecuteFunction(*initFn, modId, true);
        if (ir.status != ExecutionStatus::Ok) {
            RemoveHooksAndCommandsForModule(modId);
            m_pool.DiscardModuleBounded(asName);
            outError = std::string(initName) + " failed: " + ir.diagnostic;
            return false;
        }
    }

    m_modules.push_back({modId, logicalName, asName, absPath, isMapModule});
    return true;
}

void ClientScriptRuntime::RemoveHooksAndCommandsForModule(std::uint64_t moduleId) noexcept {
    for (auto& vec : m_hooks) {
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [&](const ClientHookEntry& e) {
                                     if (e.moduleId == moduleId) {
                                         if (e.func != nullptr)
                                             e.func->Release();
                                         return true;
                                     }
                                     return false;
                                 }),
                  vec.end());
    }
    m_commands.erase(std::remove_if(m_commands.begin(), m_commands.end(),
                                    [&](const ClientCommandEntry& e) {
                                        if (e.moduleId == moduleId) {
                                            if (e.func != nullptr)
                                                e.func->Release();
                                            return true;
                                        }
                                        return false;
                                    }),
                     m_commands.end());
}

void ClientScriptRuntime::DispatchSimpleHook(ClientHookType type) {
    std::vector<ClientHookEntry> snapshot = m_hooks[static_cast<std::size_t>(type)];
    for (auto& entry : snapshot) {
        if (entry.func != nullptr)
            entry.func->AddRef();
    }
    struct ReleaseGuard {
        std::vector<ClientHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items) {
                if (e.func != nullptr)
                    e.func->Release();
            }
        }
    } guard{snapshot};
    for (const auto& entry : snapshot) {
        if (entry.func != nullptr) {
            ExecutionResult res = m_pool.ExecuteFunction(*entry.func, entry.moduleId, false);
            if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
                m_host->LogError("[cl_as][hook] " + res.diagnostic);
            }
        }
    }
}

void ClientScriptRuntime::DispatchRedrawHook(float time, int intermission) {
    std::vector<ClientHookEntry> snapshot = m_hooks[static_cast<std::size_t>(ClientHookType::Redraw)];
    for (auto& entry : snapshot) {
        if (entry.func != nullptr)
            entry.func->AddRef();
    }
    struct ReleaseGuard {
        std::vector<ClientHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items) {
                if (e.func != nullptr)
                    e.func->Release();
            }
        }
    } guard{snapshot};
    for (const auto& entry : snapshot) {
        if (entry.func != nullptr) {
            ExecutionResult res =
                m_pool.ExecuteFunction(*entry.func, entry.moduleId, false, [time, intermission](asIScriptContext& ctx) {
                    ctx.SetArgFloat(0, time);
                    ctx.SetArgDWord(1, static_cast<asDWORD>(intermission));
                });
            if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
                m_host->LogError("[cl_as][redraw] " + res.diagnostic);
            }
        }
    }
}

void ClientScriptRuntime::DispatchFrameHook(double time) {
    std::vector<ClientHookEntry> snapshot = m_hooks[static_cast<std::size_t>(ClientHookType::Frame)];
    for (auto& entry : snapshot) {
        if (entry.func != nullptr)
            entry.func->AddRef();
    }
    struct ReleaseGuard {
        std::vector<ClientHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items) {
                if (e.func != nullptr)
                    e.func->Release();
            }
        }
    } guard{snapshot};
    for (const auto& entry : snapshot) {
        if (entry.func != nullptr) {
            ExecutionResult res = m_pool.ExecuteFunction(*entry.func, entry.moduleId, false,
                                                         [time](asIScriptContext& ctx) { ctx.SetArgDouble(0, time); });
            if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
                m_host->LogError("[cl_as][frame] " + res.diagnostic);
            }
        }
    }
}

void ClientScriptRuntime::SyncBudgetFromHost() noexcept {
    if (m_host != nullptr) {
        m_pool.UpdateBudget(m_host->GetBudgetMs(), m_host->GetBudgetSteps());
    }
}

} // namespace hl::scripting::client
