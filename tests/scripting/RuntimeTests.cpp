#include "scripting/hl1/IGoldSrcHost.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "scripting/hl1/ScriptRuntime.h"

using namespace hl::scripting;

namespace hl::scripting::tests::runtime {

struct MockEntity {
    bool live = false;
    int serial = 0;
    std::string classname;
    std::string targetname;
    Vec3Value origin{};
    float health = 100.0f;
};

class MockGoldSrcHost : public IGoldSrcHost {
public:
    explicit MockGoldSrcHost(std::string gameDir) : m_gameDir(std::move(gameDir)) {
        m_entities.resize(64);
        m_entities[0].live = true;
        m_entities[0].serial = 1;
        m_entities[0].classname = "worldspawn";
    }

    bool enabled = true;
    int budgetMs = 25;
    std::uint64_t budgetSteps = 250000;
    std::string mapName = "crossfire";
    float time = 1.0f;
    int createCalls = 0;
    int removeCalls = 0;
    int setHealthCalls = 0;
    int printCalls = 0;
    std::function<void(int)> onCreateEntity;
    std::vector<std::string> infoLogs;
    std::vector<std::string> warnLogs;
    std::vector<std::string> errorLogs;

    void ResetLogs() {
        infoLogs.clear();
        warnLogs.clear();
        errorLogs.clear();
    }

    int AllocEntity(const std::string& classname, const std::string& targetname = "") {
        for (std::size_t i = 1; i < m_entities.size(); ++i) {
            if (!m_entities[i].live) {
                m_entities[i].live = true;
                m_entities[i].serial = m_nextSerial++;
                m_entities[i].classname = classname;
                m_entities[i].targetname = targetname;
                m_entities[i].health = 100.0f;
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void FreeEntity(int index) {
        if (index > 0 && static_cast<std::size_t>(index) < m_entities.size()) {
            m_entities[static_cast<std::size_t>(index)].live = false;
            m_entities[static_cast<std::size_t>(index)].classname.clear();
            m_entities[static_cast<std::size_t>(index)].targetname.clear();
        }
    }

    void ClearMapEntities() {
        for (std::size_t i = 1; i < m_entities.size(); ++i) {
            FreeEntity(static_cast<int>(i));
        }
    }

    void LogInfo(const std::string& message) noexcept override {
        try {
            infoLogs.push_back(message);
        } catch (...) {
        }
    }
    void LogWarning(const std::string& message) noexcept override {
        try {
            warnLogs.push_back(message);
        } catch (...) {
        }
    }
    void LogError(const std::string& message) noexcept override {
        try {
            errorLogs.push_back(message);
        } catch (...) {
        }
    }

    std::string GetGameDir() const override {
        return m_gameDir;
    }
    std::string GetMapName() const override {
        return mapName;
    }
    float GetTime() const noexcept override {
        return time;
    }
    int GetMaxEntities() const noexcept override {
        return static_cast<int>(m_entities.size());
    }

    bool IsRuntimeEnabled() const noexcept override {
        return enabled;
    }
    int GetBudgetMs() const noexcept override {
        return budgetMs;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return budgetSteps;
    }

    bool IsEdictSlotLive(int index) const noexcept override {
        return index >= 0 && static_cast<std::size_t>(index) < m_entities.size() &&
               m_entities[static_cast<std::size_t>(index)].live;
    }

    int GetEdictSerial(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return 0;
        }
        return m_entities[static_cast<std::size_t>(index)].serial;
    }

    std::string GetEntityClassname(int index) const override {
        return IsEdictSlotLive(index) ? m_entities[static_cast<std::size_t>(index)].classname : "";
    }

    std::string GetEntityTargetname(int index) const override {
        return IsEdictSlotLive(index) ? m_entities[static_cast<std::size_t>(index)].targetname : "";
    }

    Vec3Value GetEntityOrigin(int index) const noexcept override {
        return IsEdictSlotLive(index) ? m_entities[static_cast<std::size_t>(index)].origin : Vec3Value{};
    }

    float GetEntityHealth(int index) const noexcept override {
        return IsEdictSlotLive(index) ? m_entities[static_cast<std::size_t>(index)].health : 0.0f;
    }

    bool SetEntityHealth(int index, float health) noexcept override {
        ++setHealthCalls;
        if (!IsEdictSlotLive(index)) {
            return false;
        }
        m_entities[static_cast<std::size_t>(index)].health = health;
        return true;
    }

    int CreateNamedEntity(const std::string& classname) override {
        ++createCalls;
        const int idx = AllocEntity(classname);
        if (idx >= 0 && onCreateEntity) {
            onCreateEntity(idx);
        }
        return idx;
    }

    bool RemoveEntity(int index) noexcept override {
        ++removeCalls;
        if (index <= 0 || !IsEdictSlotLive(index)) {
            return false;
        }
        FreeEntity(index);
        return true;
    }

    int FindEntityByClassname(int startIndex, const std::string& classname) const override {
        for (int i = startIndex + 1; i < static_cast<int>(m_entities.size()); ++i) {
            if (IsEdictSlotLive(i) && m_entities[static_cast<std::size_t>(i)].classname == classname) {
                return i;
            }
        }
        return -1;
    }

    void ClientPrint(int, const std::string&) noexcept override {
        ++printCalls;
    }

private:
    std::string m_gameDir;
    std::vector<MockEntity> m_entities;
    int m_nextSerial = 2;
};

int g_failures = 0;

bool Check(bool cond, const char* name, const std::string& detail = "") {
    if (!cond) {
        std::cerr << "[runtime-test] FAIL: " << name;
        if (!detail.empty()) {
            std::cerr << " (" << detail << ")";
        }
        std::cerr << "\n";
        ++g_failures;
        return false;
    }
    return true;
}

bool ContainsText(const std::vector<std::string>& lines, const std::string& needle) {
    for (const std::string& line : lines) {
        if (line.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

void WriteTextFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

void TestDisabledMode(const std::filesystem::path& fixturesDir) {
    MockGoldSrcHost host(fixturesDir.string());
    host.enabled = false;
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), "disabled.ensure_init", err);
    Check(!rt.IsInitialized(), "disabled.no_vm");
    rt.OnWorldSpawnBegin();
    rt.OnWorldPrecache(true);
    rt.OnServerActivate(64, 8);
    rt.OnStartFrame();
    Check(!rt.IsInitialized(), "disabled.still_no_vm");
    rt.OnServerDeactivate();
    Check(rt.Shutdown() == 0, "disabled.shutdown_zero");
    std::cout << "[runtime-test] disabled-mode: PASS\n";
}

void TestInitShutdownCycles(const std::filesystem::path& fixturesDir) {
    for (int i = 0; i < 3; ++i) {
        MockGoldSrcHost host(fixturesDir.string());
        ScriptRuntime rt;
        rt.AttachHost(host);
        std::string err;
        Check(rt.EnsureInitialized(err), "cycles.init", err);
        Check(rt.IsInitialized(), "cycles.is_init");
        rt.OnWorldSpawnBegin();
        rt.OnWorldPrecache(true);
        rt.OnServerActivate(64, 8);
        rt.OnStartFrame();
        rt.OnServerDeactivate();
        const int refs = rt.Shutdown();
        Check(refs == 0, "cycles.remaining_refs_zero", std::to_string(refs));
    }
    std::cout << "[runtime-test] init-shutdown-3x: PASS\n";
}

void TestPrecacheRestoreAndAbortedMapLoad(const std::filesystem::path& fixturesDir) {
    MockGoldSrcHost host(fixturesDir.string());
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), "lifecycle.init", err);

    rt.OnWorldSpawnBegin();
    const std::uint64_t epoch1 = rt.GetMapEpoch();
    rt.OnWorldPrecache(true);
    Check(rt.GetModuleManager().GetActiveMapModuleName() == "crossfire", "lifecycle.map_loaded_from_spawn");
    rt.OnServerActivate(64, 8);
    const std::uint64_t epochBeforeRestore = rt.GetMapEpoch();
    rt.OnWorldPrecache(false);
    Check(rt.GetMapEpoch() == epochBeforeRestore, "lifecycle.restore_precache_no_epoch_bump");
    rt.OnServerDeactivate();
    Check(rt.GetModuleManager().GetActiveMapModuleName().empty(), "lifecycle.map_unloaded_on_deactivate");

    rt.OnWorldSpawnBegin();
    Check(rt.GetMapEpoch() == epoch1 + 1, "lifecycle.next_spawn_bumps_epoch");
    rt.OnWorldPrecache(true);
    Check(rt.GetModuleManager().GetActiveMapModuleName() == "crossfire", "lifecycle.map_loaded_before_abort");
    rt.OnServerDeactivate();
    Check(!rt.IsMapSessionOpen(), "lifecycle.aborted_load_cleaned_idempotent");
    Check(rt.GetModuleManager().GetActiveMapModuleName().empty(), "lifecycle.aborted_load_unloaded_map");
    rt.OnServerDeactivate();
    Check(!rt.IsMapSessionOpen(), "lifecycle.double_deactivate_idempotent");

    Check(rt.Shutdown() == 0, "lifecycle.shutdown_zero");
    std::cout << "[runtime-test] precache-restore-and-abort: PASS\n";
}

void TestTransactionalLoadAndReload(const std::filesystem::path& workDir) {
    WriteTextFile(workDir / "scripts" / "plugins.cfg", "");
    WriteTextFile(workDir / "scripts" / "plugins" / "mutator.as", R"(
void PluginInit() {
    EHANDLE h = Server::CreateEntity("info_target");
    Log::Info("create_in_load_empty=" + (h.IsEmpty() ? "1" : "0"));
    Commands::Register("tx_cmd", CommandScope::ClientAllowed, @OnTx);
    Hooks::Register(HookType::StartFrame, @OnTick);
}
void OnTx(const string &in cmd, int client) {
    Log::Info("tx_v1_ran");
}
void OnTick() {
    Log::Info("tx_v1_tick");
}
)");

    MockGoldSrcHost host(workDir.string());
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), "tx.init", err);
    rt.OnWorldSpawnBegin();
    rt.OnServerActivate(64, 8);

    Check(rt.LoadPlugin("plugins/mutator.as", err), "tx.load_mutator", err);
    Check(host.createCalls == 0, "tx.blocked_create_during_load");
    Check(ContainsText(host.infoLogs, "create_in_load_empty=1"), "tx.script_saw_invalid_handle");
    Check(ContainsText(host.warnLogs, "Blocked mutating host call"), "tx.warn_logged");

    host.ResetLogs();
    WriteTextFile(workDir / "scripts" / "plugins" / "mutator.as", R"(
void PluginInit() {
    Commands::Register("tx_cmd", CommandScope::ClientAllowed, @OnTxBad);
    int a = 1;
    int b = 0;
    int c = a / b;
    Log::Info("unreachable=" + c);
}
void OnTxBad(const string &in cmd, int client) {
    Log::Info("tx_v2_should_not_run");
}
)");
    Check(!rt.ReloadPlugin("mutator", err), "tx.bad_reload_fails");
    Check(err.find("EXCEPTION") != std::string::npos, "tx.bad_reload_failed_at_runtime", err);
    Check(rt.ExecuteCommand("tx_cmd", CommandScope::ClientAllowed, 1, err), "tx.old_module_still_callable", err);
    Check(ContainsText(host.infoLogs, "tx_v1_ran"), "tx.old_handler_preserved");
    Check(!ContainsText(host.infoLogs, "tx_v2_should_not_run"), "tx.new_handler_rolled_back");

    host.createCalls = 0;
    host.ResetLogs();
    WriteTextFile(workDir / "scripts" / "plugins" / "rollback_dtor.as", R"(
class RollbackMutator {
    ~RollbackMutator() {
        Server::CreateEntity("info_target");
    }
}
RollbackMutator@ g_rb = null;
void PluginInit() {
    @g_rb = RollbackMutator();
    int a = 1;
    int b = 0;
    int c = a / b;
    Log::Info("unreachable=" + c);
}
)");
    Check(!rt.LoadPlugin("plugins/rollback_dtor.as", err), "tx.rollback_dtor_fails");
    Check(host.createCalls == 0, "tx.rollback_dtor_mutation_blocked");

    WriteTextFile(workDir / "scripts" / "plugins" / "cmd_thief.as", R"(
void PluginInit() {
    bool ok = Commands::Register("tx_cmd", CommandScope::ClientAllowed, @Steal);
    Log::Info("steal_ok=" + (ok ? "1" : "0"));
}
void Steal(const string &in cmd, int client) {
    Log::Info("stolen_cmd_ran");
}
)");
    Check(rt.LoadPlugin("plugins/cmd_thief.as", err), "tx.load_thief", err);
    Check(ContainsText(host.infoLogs, "steal_ok=0"), "tx.cross_module_collision_rejected");
    host.ResetLogs();
    Check(rt.ExecuteCommand("tx_cmd", CommandScope::ClientAllowed, 1, err), "tx.owner_kept_cmd", err);
    Check(ContainsText(host.infoLogs, "tx_v1_ran"), "tx.owner_handler_kept");
    Check(!ContainsText(host.infoLogs, "stolen_cmd_ran"), "tx.thief_handler_rejected");

    Check(rt.Shutdown() == 0, "tx.shutdown_zero");
    std::cout << "[runtime-test] transactional-load-and-reload: PASS\n";
}

void TestCommandPermissions(const std::filesystem::path& workDir) {
    WriteTextFile(workDir / "scripts" / "plugins.cfg", "");
    WriteTextFile(workDir / "scripts" / "plugins" / "perms.as", R"(
void PluginInit() {
    bool blockedAdmin = !Commands::Register("as_override", CommandScope::ClientAllowed, @OnAdmin);
    Log::Info("admin_blocked=" + (blockedAdmin ? "1" : "0"));
    Commands::Register("srv_only", CommandScope::ServerOnly, @OnSrv);
    Commands::Register("cli_ok", CommandScope::ClientAllowed, @OnCli);
}
void OnAdmin(const string &in cmd, int client) {}
void OnSrv(const string &in cmd, int client) { Log::Info("srv_ran"); }
void OnCli(const string &in cmd, int client) { Log::Info("cli_ran=" + client); }
)");

    MockGoldSrcHost host(workDir.string());
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), "perm.init", err);
    Check(rt.LoadPlugin("plugins/perms.as", err), "perm.load", err);
    Check(ContainsText(host.infoLogs, "admin_blocked=1"), "perm.as_prefix_rejected");

    Check(!rt.ExecuteCommand("srv_only", CommandScope::ClientAllowed, 1, err), "perm.client_blocked_server_cmd");
    Check(rt.ExecuteCommand("srv_only", CommandScope::ServerOnly, 0, err), "perm.server_runs_server_cmd", err);
    Check(rt.ExecuteCommand("cli_ok", CommandScope::ClientAllowed, 3, err), "perm.client_runs_allowed_cmd", err);
    Check(ContainsText(host.infoLogs, "srv_ran"), "perm.srv_ran");
    Check(ContainsText(host.infoLogs, "cli_ran=3"), "perm.cli_ran");

    Check(rt.Shutdown() == 0, "perm.shutdown_zero");
    std::cout << "[runtime-test] command-permissions: PASS\n";
}

void TestBudgetsAndDestructors(const std::filesystem::path& workDir) {
    WriteTextFile(workDir / "scripts" / "plugins.cfg", "");
    WriteTextFile(workDir / "scripts" / "plugins" / "inf_global.as", R"(
int Spin() {
    int x = 0;
    while (true) { x++; }
    return x;
}
int g_bad = Spin();
)");
    WriteTextFile(workDir / "scripts" / "plugins" / "exc_and_timeout.as", R"(
class SpinDtorSync {
    int x;
    ~SpinDtorSync() {
        Log::Info("dtor_sync_entered");
        int i = 0;
        while (true) { i++; }
    }
}
class SpinDtorGC {
    SpinDtorGC@ self;
    ~SpinDtorGC() {
        int i = 0;
        while (true) { i++; }
    }
}
SpinDtorGC@ g_gcHolder = null;
void PluginInit() {
    Commands::Register("do_exc", CommandScope::ServerOnly, @OnExc);
    Commands::Register("do_timeout", CommandScope::ServerOnly, @OnTimeout);
    Commands::Register("do_dtor_push", CommandScope::ServerOnly, @OnDtorPush);
    Commands::Register("do_gc_dtor", CommandScope::ServerOnly, @OnGcDtor);
    Commands::Register("do_ok", CommandScope::ServerOnly, @OnOk);
}
void OnExc(const string &in c, int i) {
    int a = 1;
    int b = 0;
    int d = a / b;
    Log::Info("unreachable=" + d);
}
void OnTimeout(const string &in c, int i) {
    int k = 0;
    while (true) { k++; }
}
    void OnDtorPush(const string &in c, int i) {
    {
        SpinDtorSync d;
        d.x = 42;
    }
    Log::Info("after_dtor_sync");
}
void OnGcDtor(const string &in c, int i) {
    SpinDtorGC@ obj = SpinDtorGC();
    @obj.self = obj;
    @g_gcHolder = obj;
}
void OnOk(const string &in c, int i) {
    Log::Info("recovered_ok");
}
)");

    MockGoldSrcHost host(workDir.string());
    host.budgetMs = 20;
    host.budgetSteps = 50000;
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), "budget.init", err);

    Check(!rt.LoadPlugin("plugins/inf_global.as", err), "budget.inf_global_aborted");
    Check(err.find("TIMEOUT") != std::string::npos, "budget.inf_global_timeout_msg", err);

    Check(rt.LoadPlugin("plugins/exc_and_timeout.as", err), "budget.load_probe", err);

    Check(!rt.ExecuteCommand("do_exc", CommandScope::ServerOnly, 0, err), "budget.exc_failed");
    Check(err.find("EXCEPTION") != std::string::npos, "budget.exc_classified", err);

    Check(!rt.ExecuteCommand("do_timeout", CommandScope::ServerOnly, 0, err), "budget.timeout_failed");
    Check(err.find("TIMEOUT") != std::string::npos, "budget.timeout_classified", err);

    const bool pushOk = rt.ExecuteCommand("do_dtor_push", CommandScope::ServerOnly, 0, err);
    Check(!pushOk, "budget.pushstate_dtor_aborted",
          err + " dtor_entered=" + (ContainsText(host.infoLogs, "dtor_sync_entered") ? "1" : "0") +
              " after=" + (ContainsText(host.infoLogs, "after_dtor_sync") ? "1" : "0"));
    Check(err.find("TIMEOUT") != std::string::npos, "budget.pushstate_dtor_timeout", err);

    Check(rt.ExecuteCommand("do_ok", CommandScope::ServerOnly, 0, err), "budget.recovery_ok", err);
    Check(ContainsText(host.infoLogs, "recovered_ok"), "budget.recovery_logged");

    Check(rt.ExecuteCommand("do_gc_dtor", CommandScope::ServerOnly, 0, err), "budget.setup_gc_dtor", err);
    const auto t0 = std::chrono::steady_clock::now();
    const int refs = rt.Shutdown();
    const auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    Check(refs == 0, "budget.shutdown_refs_zero_after_gc_dtor", std::to_string(refs));
    Check(elapsedMs < 3000, "budget.shutdown_bounded_time", std::to_string(elapsedMs) + "ms");
    std::cout << "[runtime-test] budgets-and-destructors: PASS (shutdown_ms=" << elapsedMs << ")\n";
}

void TestHandlesAndSelfUnload20Cycles(const std::filesystem::path& fixturesDir, const std::filesystem::path& workDir) {
    WriteTextFile(workDir / "scripts" / "plugins.cfg", "");
    WriteTextFile(workDir / "scripts" / "plugins" / "self_unload.as", R"(
void PluginInit() {
    Hooks::Register(HookType::StartFrame, @OnTick);
}
void OnTick() {
    Log::Info("self_unload_tick");
    Modules::RequestSelfUnload();
}
)");

    MockGoldSrcHost host(workDir.string());
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), "handles.init", err);

    rt.OnWorldSpawnBegin();
    const int slot = host.AllocEntity("info_target", "probe");
    const EntityHandle h1 = rt.MakeEntityHandle(slot);
    Check(rt.IsHandleValid(h1), "handles.valid_initial");

    host.FreeEntity(slot);
    rt.OnEntityFreed(slot);
    Check(!rt.IsHandleValid(h1), "handles.expired_on_free");

    const int slotReused = host.AllocEntity("info_target", "reused");
    Check(slotReused == slot, "handles.slot_reused");
    Check(!rt.IsHandleValid(h1), "handles.expired_after_reuse");
    const EntityHandle h2 = rt.MakeEntityHandle(slotReused);
    Check(rt.IsHandleValid(h2), "handles.new_handle_valid");

    rt.OnServerDeactivate();
    rt.OnWorldSpawnBegin();
    Check(!rt.IsHandleValid(h2), "handles.expired_across_map_epoch");

    Check(rt.LoadPlugin("plugins/self_unload.as", err), "self_unload.load", err);
    rt.OnServerActivate(64, 8);
    rt.OnStartFrame();
    Check(rt.GetModuleManager().GetPluginCount() == 0, "self_unload.removed_after_tick");
    Check(rt.GetHookRegistry().GetCounts().hooks == 0, "self_unload.hooks_zero");

    Check(rt.Shutdown() == 0, "self_unload.shutdown_zero");

    MockGoldSrcHost host20(fixturesDir.string());
    ScriptRuntime rt20;
    rt20.AttachHost(host20);
    Check(rt20.EnsureInitialized(err), "cycles20.init", err);
    for (int i = 0; i < 20; ++i) {
        host20.mapName = (i % 2 == 0) ? "crossfire" : "boot_camp";
        rt20.OnWorldSpawnBegin();
        rt20.OnWorldPrecache(true);
        rt20.OnServerActivate(64, 8);
        rt20.OnStartFrame();
        rt20.OnServerDeactivate();
    }
    const RegistryCounts counts = rt20.GetHookRegistry().GetCounts();
    Check(rt20.GetModuleManager().GetActiveMapModuleName().empty(), "cycles20.no_leaked_map_mod");
    Check(rt20.GetContextPool().GetStats().activeContexts == 0, "cycles20.zero_active_ctx");
    Check(rt20.GetContextPool().GetStats().pooledContexts <= 16, "cycles20.bounded_pool");
    Check(counts.stagedHooks == 0 && counts.stagedCommands == 0, "cycles20.no_staged_leaks");
    Check(rt20.Shutdown() == 0, "cycles20.shutdown_zero");
    std::cout << "[runtime-test] handles-selfunload-and-20-cycles: PASS\n";
}

void TestNestedCallsAndDepthCap(const std::filesystem::path& workDir) {
    WriteTextFile(workDir / "scripts" / "plugins.cfg", "");
    WriteTextFile(workDir / "scripts" / "plugins" / "nested.as", R"(
int g_depth = 0;
int g_maxSeen = 0;
int g_mode = 0;
void PluginInit() {
    Hooks::RegisterEntity(HookType::EntitySpawn, @OnSpawn);
    Commands::Register("test_depth", CommandScope::ServerOnly, @CmdDepth);
    Commands::Register("test_shared", CommandScope::ServerOnly, @CmdShared);
}
void OnSpawn(EHANDLE h) {
    g_depth++;
    if (g_depth > g_maxSeen) {
        g_maxSeen = g_depth;
    }
    if (g_mode == 1) {
        if (g_depth < 12) {
            Server::CreateEntity("info_target");
        }
    } else if (g_mode == 2) {
        Log::Info("inner_entered");
        int acc = 0;
        for (int i = 0; i < 4000; i++) {
            acc += i;
        }
        Log::Info("inner_done=" + acc);
    }
    g_depth--;
}
void CmdDepth(const string &in c, int i) {
    g_depth = 0;
    g_maxSeen = 0;
    g_mode = 1;
    Server::CreateEntity("info_target");
    Log::Info("depth_max=" + g_maxSeen);
}
void CmdShared(const string &in c, int i) {
    g_depth = 0;
    g_mode = 2;
    int acc = 0;
    for (int k = 0; k < 200; k++) {
        acc += k;
    }
    Server::CreateEntity("info_target");
    Log::Info("outer_done=" + acc);
}
)");

    MockGoldSrcHost host(workDir.string());
    host.budgetMs = 500;
    host.budgetSteps = 2000;
    ScriptRuntime rt;
    rt.AttachHost(host);
    host.onCreateEntity = [&rt](int idx) { rt.OnEntitySpawn(idx); };
    std::string err;
    Check(rt.EnsureInitialized(err), "nested.init", err);
    rt.OnWorldSpawnBegin();
    rt.OnServerActivate(64, 8);
    Check(rt.LoadPlugin("plugins/nested.as", err), "nested.load", err);

    host.budgetSteps = 50000;
    host.ResetLogs();
    Check(rt.ExecuteCommand("test_depth", CommandScope::ServerOnly, 0, err), "nested.depth_cmd_returned", err);
    Check(ContainsText(host.errorLogs, "Maximum script reentry depth exceeded"), "nested.depth_cap_logged");
    Check(ContainsText(host.infoLogs, "depth_max=7"), "nested.depth_stopped_at_cap");
    Check(rt.GetContextPool().GetStats().activeContexts == 0, "nested.depth_zero_active_ctx");

    host.budgetSteps = 2000;
    host.ResetLogs();
    Check(!rt.ExecuteCommand("test_shared", CommandScope::ServerOnly, 0, err), "nested.shared_budget_aborted");
    Check(err.find("TIMEOUT") != std::string::npos, "nested.shared_budget_timeout_msg", err);
    Check(ContainsText(host.infoLogs, "inner_entered"), "nested.inner_actually_entered");
    Check(ContainsText(host.errorLogs, "TIMEOUT"), "nested.inner_timeout_logged");
    Check(!ContainsText(host.infoLogs, "inner_done="), "nested.inner_did_not_finish");
    Check(!ContainsText(host.infoLogs, "outer_done="), "nested.outer_did_not_finish");
    Check(rt.GetContextPool().GetStats().activeContexts == 0, "nested.shared_zero_active_ctx");

    Check(rt.Shutdown() == 0, "nested.shutdown_zero");
    std::cout << "[runtime-test] nested-calls-and-depth-cap: PASS\n";
}

} // namespace hl::scripting::tests::runtime
using namespace hl::scripting::tests::runtime;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: script_runtime_tests <fixtures-dir>\n";
        return 2;
    }

    const std::filesystem::path fixturesDir = argv[1];
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "hl_as_stage2_runtime_tests";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    TestDisabledMode(fixturesDir);
    TestInitShutdownCycles(fixturesDir);
    TestPrecacheRestoreAndAbortedMapLoad(fixturesDir);
    TestTransactionalLoadAndReload(tempDir / "tx");
    TestCommandPermissions(tempDir / "perm");
    TestBudgetsAndDestructors(tempDir / "budget");
    TestHandlesAndSelfUnload20Cycles(fixturesDir, tempDir / "handles");
    TestNestedCallsAndDepthCap(tempDir / "nested");

    std::filesystem::remove_all(tempDir, ec);

    if (g_failures != 0) {
        std::cerr << "[runtime-test] TOTAL FAILURES: " << g_failures << "\n";
        return 1;
    }
    std::cout << "[runtime-test] ALL PASS\n";
    return 0;
}
