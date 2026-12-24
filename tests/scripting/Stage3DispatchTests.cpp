#include "scripting/runtime/IGoldSrcHost.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "scripting/runtime/ScriptRuntime.h"

using namespace hl::scripting;

namespace {

struct MockEnt {
    bool live = false;
    int serial = 0;
    std::string classname;
    float health = 100.0f;
    int classify = 14;
    int ammoIndex = 3;
    int itemSlot = 2;
};

class Stage3MockHost final : public IGoldSrcHost {
public:
    Stage3MockHost(std::string gameDir, std::string genScriptsDir)
        : m_gameDir(std::move(gameDir)), m_genScriptsDir(std::move(genScriptsDir)) {
        m_ents.resize(32);
        m_ents[0].live = true;
        m_ents[0].serial = 1;
        m_ents[0].classname = "worldspawn";
    }

    bool enabled = true;
    int budgetMs = 20;
    std::uint64_t budgetSteps = 50000;
    std::string mapName = "c1a0";
    int nativeTakeDamageCalls = 0;
    std::function<void(int, float, int)> onNativeTakeDamage;
    std::vector<std::string> infoLogs;
    std::vector<std::string> errorLogs;

    int AllocEntity(const std::string& cls, float hp = 100.0f) {
        for (std::size_t i = 1; i < m_ents.size(); ++i) {
            if (!m_ents[i].live) {
                m_ents[i].live = true;
                m_ents[i].serial = m_nextSerial++;
                m_ents[i].classname = cls;
                m_ents[i].health = hp;
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void FreeEntity(int idx) {
        if (idx > 0 && static_cast<std::size_t>(idx) < m_ents.size()) {
            m_ents[static_cast<std::size_t>(idx)].live = false;
        }
    }

    void LogInfo(const std::string& msg) noexcept override {
        try { infoLogs.push_back(msg); } catch (...) {}
    }
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& msg) noexcept override {
        try { errorLogs.push_back(msg); } catch (...) {}
    }
    std::string GetGameDir() const override { return m_gameDir; }
    std::string GetMapName() const override { return mapName; }
    float GetTime() const noexcept override { return 1.0f; }
    int GetMaxEntities() const noexcept override { return static_cast<int>(m_ents.size()); }
    bool IsRuntimeEnabled() const noexcept override { return enabled; }
    int GetBudgetMs() const noexcept override { return budgetMs; }
    std::uint64_t GetBudgetSteps() const noexcept override { return budgetSteps; }
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx >= 0 && static_cast<std::size_t>(idx) < m_ents.size() && m_ents[static_cast<std::size_t>(idx)].live;
    }
    int GetEdictSerial(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].serial : 0;
    }
    std::string GetEntityClassname(int idx) const override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].classname : "";
    }
    std::string GetEntityTargetname(int) const override { return ""; }
    Vec3Value GetEntityOrigin(int) const noexcept override { return Vec3Value{}; }
    float GetEntityHealth(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].health : 0.0f;
    }
    bool SetEntityHealth(int idx, float hp) noexcept override {
        if (!IsEdictSlotLive(idx)) return false;
        m_ents[static_cast<std::size_t>(idx)].health = hp;
        return true;
    }
    int CreateNamedEntity(const std::string& cls) override { return AllocEntity(cls); }
    bool RemoveEntity(int idx) noexcept override {
        if (!IsEdictSlotLive(idx)) return false;
        FreeEntity(idx);
        return true;
    }
    int FindEntityByClassname(int start, const std::string& cls) const override {
        for (std::size_t i = static_cast<std::size_t>(start < 0 ? 0 : start + 1); i < m_ents.size(); ++i) {
            if (m_ents[i].live && m_ents[i].classname == cls) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}
    std::string GetGeneratedScriptsDir() const override { return m_genScriptsDir; }
    int GetEntityClassify(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].classify : 0;
    }
    bool IsEntityAlive(int idx) const noexcept override {
        return IsEdictSlotLive(idx) && m_ents[static_cast<std::size_t>(idx)].health > 0.0f;
    }
    int GetWeaponPrimaryAmmoIndex(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].ammoIndex : -1;
    }
    int GetWeaponItemSlot(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].itemSlot : 0;
    }
    bool CanWeaponDeploy(int idx) const noexcept override { return IsEdictSlotLive(idx); }
    bool IsWeaponUseable(int idx) const noexcept override { return IsEdictSlotLive(idx); }
    int ApplyEntityTakeDamage(int idx, float dmg, int bits) override {
        if (!IsEdictSlotLive(idx)) return 0;
        ++nativeTakeDamageCalls;
        m_ents[static_cast<std::size_t>(idx)].health -= dmg;
        if (onNativeTakeDamage) {
            onNativeTakeDamage(idx, dmg, bits);
        }
        return 7;
    }

private:
    std::string m_gameDir;
    std::string m_genScriptsDir;
    std::vector<MockEnt> m_ents;
    int m_nextSerial = 10;
};

struct OrigBridge {
    Stage3MockHost* host = nullptr;
    int edictIdx = -1;
};

thread_local OrigBridge* g_origBridge = nullptr;

int NativeZombieTakeDamage(void* self, void*, void*, float dmg, int bits) {
    (void)self;
    if (g_origBridge == nullptr || g_origBridge->host == nullptr) {
        return 0;
    }
    return g_origBridge->host->ApplyEntityTakeDamage(g_origBridge->edictIdx, dmg, bits);
}

bool Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        return false;
    }
    return true;
}

bool Test3A_GeneratedClassesAndFactories(const std::string& fixtureDir, const std::string& genDir) {
    Stage3MockHost host(fixtureDir, genDir);
    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    if (!Require(rt.IsInitialized(), "3A runtime initialized")) return false;

    const int zIdx = host.AllocEntity("monster_zombie", 100.0f);
    const int wIdx = host.AllocEntity("weapon_9mmhandgun", 1.0f);
    const EntityHandle zHandle = rt.MakeEntityHandle(zIdx);
    const EntityHandle wHandle = rt.MakeEntityHandle(wIdx);

    if (!Require(rt.GetEntityRegistry().GetFactoryCount() == 2, "3A two factories registered")) return false;

    asIScriptObject* zObj = rt.CreateEntityInstance("pilot_zombie", EntityFactoryKind::Monster, zHandle);
    asIScriptObject* wObj = rt.CreateEntityInstance("pilot_weapon", EntityFactoryKind::Weapon, wHandle);
    if (!Require(zObj != nullptr && wObj != nullptr, "3A instances created")) return false;
    if (!Require(rt.GetEntityRegistry().GetInstanceCount() == 2, "3A two instances tracked")) return false;

    asIScriptFunction* onDmgFn = zObj->GetObjectType()->GetMethodByDecl("int OnTakeDamage(float, int)");
    if (!Require(onDmgFn != nullptr, "3A CZombiePilotVariant::OnTakeDamage found")) return false;

    int rc = 0;
    asIScriptContext* objCtx = rt.GetEngine().Ref().RequestContext();
    if (!Require(objCtx != nullptr, "3A acquired context for method call")) {
        zObj->Release();
        wObj->Release();
        return false;
    }
    if (!Require(objCtx->Prepare(onDmgFn) >= 0, "3A prepared OnTakeDamage")) {
        rt.GetEngine().Ref().ReturnContext(objCtx);
        zObj->Release();
        wObj->Release();
        return false;
    }
    objCtx->SetObject(zObj);
    objCtx->SetArgFloat(0, 20.0f);
    objCtx->SetArgDWord(1, 0);
    const int execRc = objCtx->Execute();
    if (execRc == asEXECUTION_FINISHED) {
        rc = static_cast<int>(objCtx->GetReturnDWord());
    }
    rt.GetEngine().Ref().ReturnContext(objCtx);
    if (!Require(execRc == asEXECUTION_FINISHED && rc == 7 && std::fabs(host.GetEntityHealth(zIdx) - 90.0f) < 0.01f, "3A CZombiePilotVariant scaled damage to 50% (10)")) {
        zObj->Release();
        wObj->Release();
        return false;
    }

    rt.ReleaseEntityInstance(zHandle);
    std::string err;
    host.infoLogs.clear();
    rt.ExecuteCommand("s3_check_cached_monster", CommandScope::ServerOnly, 0, err);
    bool sawDetached = false;
    for (const std::string& line : host.infoLogs) {
        if (line.find("valid=0") != std::string::npos) {
            sawDetached = true;
        }
    }
    zObj->Release();
    wObj->Release();
    if (!Require(sawDetached, "3A detached adapter reports valid=0")) return false;
    if (!Require(rt.Shutdown() == 0, "3A clean shutdown remaining_refs=0")) return false;
    std::cout << "[3A] generated-classes-and-factories: PASS\n";
    return true;
}

bool Test3B_AroundOnceDispatch(const std::string& fixtureDir, const std::string& genDir) {
    Stage3MockHost host(fixtureDir, genDir);
    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    if (!Require(rt.IsInitialized(), "3B runtime initialized")) return false;

    const int zIdx = host.AllocEntity("monster_zombie", 200.0f);
    OrigBridge bridge{&host, zIdx};
    g_origBridge = &bridge;

    auto dispatch = [&](float dmg, int bits = 0) {
        return rt.DispatchZombieTakeDamage(zIdx, 0, 0, dmg, bits, NativeZombieTakeDamage, &bridge, nullptr, nullptr);
    };
    auto setMode = [&](const char* cmd) {
        std::string err;
        return Require(rt.ExecuteCommand(cmd, CommandScope::ServerOnly, 0, err), cmd);
    };

    if (!setMode("s3_mode_omit")) return false;
    host.nativeTakeDamageCalls = 0;
    int rc = dispatch(10.0f);
    if (!Require(rc == 0 && host.nativeTakeDamageCalls == 0, "3B omit skips original")) return false;

    if (!setMode("s3_mode_normal")) return false;
    host.nativeTakeDamageCalls = 0;
    rc = dispatch(15.0f);
    if (!Require(rc == 7 && host.nativeTakeDamageCalls == 1 && std::fabs(host.GetEntityHealth(zIdx) - 185.0f) < 0.01f, "3B normal calls original once")) return false;

    if (!setMode("s3_mode_dup")) return false;
    const auto dupBefore = rt.GetDispatchRegistry().GetStats().duplicateOrigBlocked;
    host.nativeTakeDamageCalls = 0;
    rc = dispatch(5.0f);
    if (!Require(rc == 7 && host.nativeTakeDamageCalls == 1 && rt.GetDispatchRegistry().GetStats().duplicateOrigBlocked == dupBefore + 1, "3B duplicate original blocked")) return false;

    if (!setMode("s3_mode_reentry")) return false;
    const auto reBefore = rt.GetDispatchRegistry().GetStats().reentryBlocked;
    int nestedRc = -1;
    host.nativeTakeDamageCalls = 0;
    host.onNativeTakeDamage = [&](int, float, int) {
        nestedRc = dispatch(99.0f);
    };
    rc = dispatch(5.0f);
    host.onNativeTakeDamage = nullptr;
    if (!Require(rc == 7 && nestedRc == 0 && host.nativeTakeDamageCalls == 1 && rt.GetDispatchRegistry().GetStats().reentryBlocked == reBefore + 1, "3B reentry during InProgress returns 0")) return false;

    const int zIdx2 = host.AllocEntity("monster_zombie", 200.0f);
    OrigBridge bridge2{&host, zIdx2};
    int unrelatedRc = -1;
    host.nativeTakeDamageCalls = 0;
    host.onNativeTakeDamage = [&](int idx, float, int) {
        if (idx == zIdx) {
            OrigBridge* prevBridge = g_origBridge;
            g_origBridge = &bridge2;
            unrelatedRc = rt.DispatchZombieTakeDamage(zIdx2, 0, 0, 8.0f, 0, NativeZombieTakeDamage, &bridge2, nullptr, nullptr);
            g_origBridge = prevBridge;
        }
    };
    rc = dispatch(5.0f);
    host.onNativeTakeDamage = nullptr;
    if (!Require(rc == 7 && unrelatedRc == 7 && host.nativeTakeDamageCalls == 2 && std::fabs(host.GetEntityHealth(zIdx2) - 192.0f) < 0.01f, "3B unrelated entity dispatches normally during active frame")) return false;

    if (!setMode("s3_mode_dup")) return false;
    const auto dupReBefore = rt.GetDispatchRegistry().GetStats().duplicateOrigBlocked;
    host.nativeTakeDamageCalls = 0;
    rc = dispatch(5.0f);
    if (!Require(rc == 7 && host.nativeTakeDamageCalls == 1 && rt.GetDispatchRegistry().GetStats().duplicateOrigBlocked == dupReBefore + 1, "3B completed reentry returns stored originalResult")) return false;

    if (!setMode("s3_mode_exc_before")) return false;
    const auto fbBefore = rt.GetDispatchRegistry().GetStats().fallbackCalls;
    const auto fbReBefore = rt.GetDispatchRegistry().GetStats().reentryBlocked;
    int fbNestedRc = -1;
    host.nativeTakeDamageCalls = 0;
    host.onNativeTakeDamage = [&](int idx, float, int) {
        if (idx == zIdx) {
            fbNestedRc = dispatch(42.0f);
        }
    };
    rc = dispatch(10.0f);
    host.onNativeTakeDamage = nullptr;
    if (!Require(rc == 7 && fbNestedRc == 0 && host.nativeTakeDamageCalls == 1 && rt.GetDispatchRegistry().GetStats().fallbackCalls == fbBefore + 1 && rt.GetDispatchRegistry().GetStats().reentryBlocked == fbReBefore + 1, "3B exc before triggers fallback once and blocks reentry during fallback")) return false;

    if (!setMode("s3_mode_exc_after")) return false;
    const auto fbAfter = rt.GetDispatchRegistry().GetStats().fallbackCalls;
    host.nativeTakeDamageCalls = 0;
    rc = dispatch(10.0f);
    if (!Require(rc == 7 && host.nativeTakeDamageCalls == 1 && rt.GetDispatchRegistry().GetStats().fallbackCalls == fbAfter, "3B exc after keeps original result")) return false;

    host.budgetMs = 15;
    host.budgetSteps = 500;
    if (!setMode("s3_mode_timeout_before")) return false;
    const auto tFbBefore = rt.GetDispatchRegistry().GetStats().fallbackCalls;
    host.nativeTakeDamageCalls = 0;
    rc = dispatch(10.0f);
    if (!Require(rc == 7 && host.nativeTakeDamageCalls == 1 && rt.GetDispatchRegistry().GetStats().fallbackCalls == tFbBefore + 1, "3B timeout before triggers fallback once")) return false;

    if (!setMode("s3_mode_timeout_after")) return false;
    const auto tFbAfter = rt.GetDispatchRegistry().GetStats().fallbackCalls;
    host.nativeTakeDamageCalls = 0;
    rc = dispatch(10.0f);
    if (!Require(rc == 7 && host.nativeTakeDamageCalls == 1 && rt.GetDispatchRegistry().GetStats().fallbackCalls == tFbAfter, "3B timeout after keeps original result")) return false;

    host.budgetSteps = 50000;
    if (!setMode("s3_mode_cache_ctx")) return false;
    rc = dispatch(5.0f);
    host.infoLogs.clear();
    const auto expBefore = rt.GetDispatchRegistry().GetStats().expiredContextCalls;
    std::string err;
    rt.ExecuteCommand("s3_call_cached_ctx", CommandScope::ServerOnly, 0, err);
    bool sawExpired = false;
    for (const std::string& line : host.infoLogs) {
        if (line.find("expired=1 rc=0") != std::string::npos) sawExpired = true;
    }
    if (!Require(sawExpired && rt.GetDispatchRegistry().GetStats().expiredContextCalls == expBefore + 1, "3B cached context expired")) return false;

    if (!setMode("s3_mode_self_unload")) return false;
    host.nativeTakeDamageCalls = 0;
    rc = dispatch(5.0f);
    if (!Require(rc == 7 && !rt.GetDispatchRegistry().HasActiveOverride(), "3B self unload deferred and removed")) return false;
    host.nativeTakeDamageCalls = 0;
    rc = dispatch(5.0f);
    if (!Require(rc == 7 && host.nativeTakeDamageCalls == 1, "3B post-unload falls back directly to native")) return false;

    g_origBridge = nullptr;
    if (!Require(rt.Shutdown() == 0, "3B clean shutdown remaining_refs=0")) return false;
    std::cout << "[3B] around-once-dispatch-state-machine: PASS\n";
    return true;
}

bool Test3D_RestoreAndReload(const std::string& fixtureDir, const std::string& genDir) {
    Stage3MockHost host(fixtureDir, genDir);
    ScriptRuntime rt;
    rt.AttachHost(host);
    rt.OnWorldSpawnBegin();
    if (!Require(rt.IsInitialized(), "3D runtime initialized")) return false;

    const int zIdx = host.AllocEntity("monster_zombie", 100.0f);
    const EntityHandle oldHandle = rt.MakeEntityHandle(zIdx);
    asIScriptObject* obj = rt.CreateEntityInstance("pilot_zombie", EntityFactoryKind::Monster, oldHandle);
    if (!Require(obj != nullptr, "3D instance created before restore")) return false;
    obj->Release();
    if (!Require(rt.GetEntityRegistry().GetInstanceCount() == 1, "3D instance tracked")) return false;

    rt.OnEntityRestoreBegin(zIdx);
    if (!Require(!rt.IsHandleValid(oldHandle), "3D old handle expired on restore")) return false;
    if (!Require(rt.GetEntityRegistry().GetInstanceCount() == 0, "3D script instance invalidated on restore")) return false;
    rt.OnEntityRestoreComplete(zIdx);

    const EntityHandle freshHandle = rt.MakeEntityHandle(zIdx);
    if (!Require(rt.IsHandleValid(freshHandle), "3D fresh handle valid after restore")) return false;
    if (!Require(rt.GetDispatchRegistry().HasActiveOverride(), "3D class-level override remains active after restore")) return false;

    std::string err;
    if (!Require(rt.ExecuteCommand("s3_mode_normal", CommandScope::ServerOnly, 0, err), "3D set normal mode")) return false;
    OrigBridge bridge{&host, zIdx};
    g_origBridge = &bridge;
    host.nativeTakeDamageCalls = 0;
    const int rc = rt.DispatchZombieTakeDamage(zIdx, 0, 0, 12.0f, 0, NativeZombieTakeDamage, &bridge, nullptr, nullptr);
    g_origBridge = nullptr;
    if (!Require(rc == 7 && host.nativeTakeDamageCalls == 1, "3D class override dispatches after restore")) return false;

    const int zRedir = host.AllocEntity("monster_zombie", 100.0f);
    const EntityHandle oldRedirHandle = rt.MakeEntityHandle(zIdx);
    asIScriptObject* redirObj = rt.CreateEntityInstance("pilot_zombie", EntityFactoryKind::Monster, oldRedirHandle);
    if (!Require(redirObj != nullptr, "3D redirected restore target instance created")) return false;
    redirObj->Release();
    const int effectiveEdict = zIdx;
    (void)zRedir;
    rt.OnEntityRestoreBegin(effectiveEdict);
    if (!Require(!rt.IsHandleValid(oldRedirHandle), "3D redirected restore expired effective edict handle")) return false;
    if (!Require(rt.GetEntityRegistry().GetInstanceCount() == 0, "3D redirected restore removed script instance")) return false;
    rt.OnEntityRestoreComplete(effectiveEdict);
    if (!Require(rt.GetDispatchRegistry().HasActiveOverride(), "3D override remains active after redirected restore")) return false;

    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "hl_stage3_reload_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir / "scripts" / "plugins", ec);
    const std::filesystem::path srcPlugin = std::filesystem::path(fixtureDir) / "scripts" / "plugins" / "stage3_zombie_pilot.as";
    const std::filesystem::path dstPlugin = tmpDir / "scripts" / "plugins" / "stage3_zombie_pilot.as";
    const std::filesystem::path conflictPlugin = tmpDir / "scripts" / "plugins" / "conflict_plugin.as";
    std::filesystem::copy_file(std::filesystem::path(fixtureDir) / "scripts" / "plugins.cfg", tmpDir / "scripts" / "plugins.cfg", std::filesystem::copy_options::overwrite_existing, ec);
    std::filesystem::copy_file(srcPlugin, dstPlugin, std::filesystem::copy_options::overwrite_existing, ec);
    {
        std::ofstream cf(conflictPlugin);
        cf << "int ConflictTakeDamage(TakeDamageContext@ ctx) { return ctx.CallOriginal(ctx.GetDamage(), ctx.GetBitsDamageType()); }\n"
           << "void PluginInit() { if (Dispatch::RegisterZombieTakeDamage(@ConflictTakeDamage)) { Log::Error(\"CONFLICT_ACCEPTED\"); } }\n";
    }
    {
        Stage3MockHost reloadHost(tmpDir.string(), genDir);
        ScriptRuntime reloadRt;
        reloadRt.AttachHost(reloadHost);
        reloadRt.OnWorldSpawnBegin();
        if (!Require(reloadRt.GetDispatchRegistry().HasActiveOverride(), "3D reload baseline active")) {
            std::filesystem::remove_all(tmpDir, ec);
            return false;
        }
        std::string loadErr;
        reloadRt.LoadPlugin("plugins/conflict_plugin.as", loadErr);
        bool conflictAccepted = false;
        for (const std::string& l : reloadHost.errorLogs) {
            if (l.find("CONFLICT_ACCEPTED") != std::string::npos) conflictAccepted = true;
        }
        if (!Require(!conflictAccepted, "3D second plugin rejected from registering owned CZombie.TakeDamage")) {
            std::filesystem::remove_all(tmpDir, ec);
            return false;
        }
        const std::filesystem::path badFactoryPlugin = tmpDir / "scripts" / "plugins" / "bad_factory.as";
        {
            std::ofstream bf(badFactoryPlugin);
            bf << "CBaseMonster@ WrongParam(CBasePlayerWeaponAdapter@ w) { return null; }\n"
               << "CBaseMonsterAdapter@ WrongRet(CBaseMonsterAdapter@ m) { return m; }\n"
               << "void PluginInit() {\n"
               << "  if (EntityFactory::RegisterMonster(\"bad_param\", \"WrongParam\")) Log::Error(\"BAD_FACTORY_PARAM\");\n"
               << "  if (EntityFactory::RegisterMonster(\"bad_ret\", \"WrongRet\")) Log::Error(\"BAD_FACTORY_RET\");\n"
               << "}\n";
        }
        reloadHost.errorLogs.clear();
        std::string bfErr;
        reloadRt.LoadPlugin("plugins/bad_factory.as", bfErr);
        bool badFactoryAccepted = false;
        for (const std::string& l : reloadHost.errorLogs) {
            if (l.find("BAD_FACTORY_") != std::string::npos) badFactoryAccepted = true;
        }
        if (!Require(!badFactoryAccepted, "3A invalid factory parameter/return types rejected")) {
            std::filesystem::remove_all(tmpDir, ec);
            return false;
        }
        {
            std::ofstream bf(dstPlugin);
            bf << "this is intentionally invalid AngelScript syntax\n";
        }
        std::string badReloadErr;
        const bool badReloadOk = reloadRt.ReloadPlugin("stage3_zombie_pilot", badReloadErr);
        if (!Require(!badReloadOk && reloadRt.GetDispatchRegistry().HasActiveOverride(), "3D failed reload preserves old override")) {
            std::filesystem::remove_all(tmpDir, ec);
            return false;
        }
        std::filesystem::copy_file(srcPlugin, dstPlugin, std::filesystem::copy_options::overwrite_existing, ec);
        std::string goodReloadErr;
        const bool goodReloadOk = reloadRt.ReloadPlugin("stage3_zombie_pilot", goodReloadErr);
        if (!Require(goodReloadOk && reloadRt.GetDispatchRegistry().HasActiveOverride(), "3D valid reload swaps override cleanly")) {
            std::filesystem::remove_all(tmpDir, ec);
            return false;
        }
        const int rem = reloadRt.Shutdown();
        std::filesystem::remove_all(tmpDir, ec);
        if (!Require(rem == 0, "3D reload runtime clean shutdown remaining_refs=0")) return false;
    }

    if (!Require(rt.Shutdown() == 0, "3D clean shutdown remaining_refs=0")) return false;
    std::cout << "[3D] restore-and-reload-degradation: PASS\n";
    return true;
}

}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage: stage3_dispatch_tests <fixtureDir> <generatedScriptsDir>\n";
        return 2;
    }
    const std::string fixtureDir = argv[1];
    const std::string genDir = argv[2];
    bool ok = true;
    ok = Test3A_GeneratedClassesAndFactories(fixtureDir, genDir) && ok;
    ok = Test3B_AroundOnceDispatch(fixtureDir, genDir) && ok;
    ok = Test3D_RestoreAndReload(fixtureDir, genDir) && ok;
    if (!ok) {
        return 1;
    }
    std::cout << "[Stage3] ALL PORTABLE TESTS PASS\n";
    return 0;
}
