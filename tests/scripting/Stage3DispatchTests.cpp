#include "scripting/hl1/IGoldSrcHost.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "scripting/hl1/ScriptRuntime.h"

using namespace hl::scripting;

namespace hl::scripting::tests::stage3_dispatch {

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
        try {
            infoLogs.push_back(msg);
        } catch (...) {
        }
    }
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& msg) noexcept override {
        try {
            errorLogs.push_back(msg);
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
        return 1.0f;
    }
    int GetMaxEntities() const noexcept override {
        return static_cast<int>(m_ents.size());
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
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx >= 0 && static_cast<std::size_t>(idx) < m_ents.size() && m_ents[static_cast<std::size_t>(idx)].live;
    }
    int GetEdictSerial(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].serial : 0;
    }
    std::string GetEntityClassname(int idx) const override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].classname : "";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return Vec3Value{};
    }
    float GetEntityHealth(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_ents[static_cast<std::size_t>(idx)].health : 0.0f;
    }
    bool SetEntityHealth(int idx, float hp) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        m_ents[static_cast<std::size_t>(idx)].health = hp;
        return true;
    }
    int CreateNamedEntity(const std::string& cls) override {
        return AllocEntity(cls);
    }
    bool RemoveEntity(int idx) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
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
    std::string GetGeneratedScriptsDir() const override {
        return m_genScriptsDir;
    }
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
    bool CanWeaponDeploy(int idx) const noexcept override {
        return IsEdictSlotLive(idx);
    }
    bool IsWeaponUseable(int idx) const noexcept override {
        return IsEdictSlotLive(idx);
    }
    int ApplyEntityTakeDamage(int idx, float dmg, int bits) override {
        if (!IsEdictSlotLive(idx))
            return 0;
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
        std::cerr << "[FAIL] " << msg << "\n";
        return false;
    }
    std::cout << "[PASS] " << msg << "\n";
    return true;
}

int FireDamage(ScriptRuntime& rt, Stage3MockHost& host, int zIdx, float dmg, int bits = 0) {
    OrigBridge bridge{&host, zIdx};
    OrigBridge* prev = g_origBridge;
    g_origBridge = &bridge;
    const int rc =
        rt.DispatchZombieTakeDamage(zIdx, 0, 0, dmg, bits, NativeZombieTakeDamage, &bridge, nullptr, nullptr);
    g_origBridge = prev;
    return rc;
}

bool SetMode(ScriptRuntime& rt, const std::string& cmd) {
    std::string err;
    return rt.ExecuteCommand(cmd, CommandScope::ServerOnly, 0, err);
}

bool RunSuite(const std::string& fixtureDir, const std::string& genDir) {
    Stage3MockHost host(fixtureDir, genDir);
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    if (!Require(rt.EnsureInitialized(err), "Stage3 runtime initialized"))
        return false;
    rt.OnWorldSpawnBegin();

    const int zIdx = host.AllocEntity("monster_zombie", 100.0f);
    const int wIdx = host.AllocEntity("weapon_glock", 100.0f);
    const EntityHandle zHandle = rt.MakeEntityHandle(zIdx);
    const EntityHandle wHandle = rt.MakeEntityHandle(wIdx);

    if (!Require(rt.GetEntityRegistry().GetClassCount() == 2, "3A two [Entity] classes registered via metadata")) {
        for (const auto& e : host.errorLogs)
            std::cerr << "  host_err: " << e << "\n";
        return false;
    }
    if (!Require(rt.GetDispatchRegistry().Exists("stage3_zombie_pilot::TakeDamage"),
                 "3B named class override registered"))
        return false;

    asIScriptObject* zObj = rt.CreateEntityInstance("pilot_zombie", zHandle);
    asIScriptObject* wObj = rt.CreateEntityInstance("pilot_weapon", wHandle);
    if (!Require(zObj != nullptr && wObj != nullptr, "3A created script entity instances without adapters"))
        return false;

    if (!Require(rt.ApplyEntityKeyValue(zHandle, "damage_scale", "999", err), "3A KeyValue clamped within [0, 500]"))
        return false;
    int scalePropIdx = -1;
    for (asUINT i = 0; i < zObj->GetObjectType()->GetPropertyCount(); ++i) {
        const char* pn = nullptr;
        zObj->GetObjectType()->GetProperty(i, &pn);
        if (pn && std::string(pn) == "m_damageScalePct") {
            scalePropIdx = static_cast<int>(i);
            break;
        }
    }
    const int clampedVal = scalePropIdx >= 0 ? *static_cast<int*>(zObj->GetAddressOfProperty(scalePropIdx)) : -1;
    if (!Require(clampedVal == 500, "3A [range [0, 500]] clamped 999 to 500"))
        return false;
    zObj->Release();
    wObj->Release();

    rt.OnEntityRestoreBegin(zIdx);
    if (!Require(!rt.IsHandleValid(zHandle), "3D restore invalidated old EHANDLE"))
        return false;
    if (!Require(rt.GetEntityRegistry().GetInstanceCount() == 1,
                 "3D restore cleared zombie instance leaving weapon instance"))
        return false;
    if (!Require(rt.GetDispatchRegistry().HasOverride("CZombie::TakeDamage"),
                 "3D class override remains active after restore"))
        return false;

    const int z2 = host.AllocEntity("monster_zombie", 100.0f);
    host.nativeTakeDamageCalls = 0;
    rt.GetDispatchRegistry().ResetStats();

    if (!Require(SetMode(rt, "s3_mode_omit"), "3B set mode omit"))
        return false;
    int rc = FireDamage(rt, host, z2, 10.0f);
    if (!Require(rc == 0 && host.nativeTakeDamageCalls == 0, "3B omit skips original cleanly"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_normal"), "3B set mode normal"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    rc = FireDamage(rt, host, z2, 15.0f);
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 85.0f) < 0.01f,
                 "3B normal CZombie::TakeDamage applied damage once"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_dup"), "3B set mode duplicate"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    const auto dupBefore = rt.GetDispatchRegistry().GetStats();
    rc = FireDamage(rt, host, z2, 10.0f);
    const auto dupAfter = rt.GetDispatchRegistry().GetStats();
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 90.0f) < 0.01f &&
                     (dupAfter.duplicateOrigBlocked - dupBefore.duplicateOrigBlocked) == 1,
                 "3B duplicate CZombie::TakeDamage blocked"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_reentry"), "3B set mode reentry"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    const auto reBefore = rt.GetDispatchRegistry().GetStats();
    host.onNativeTakeDamage = [&](int idx, float dmg, int bits) { FireDamage(rt, host, idx, dmg, bits); };
    rc = FireDamage(rt, host, z2, 12.0f);
    host.onNativeTakeDamage = nullptr;
    const auto reAfter = rt.GetDispatchRegistry().GetStats();
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 88.0f) < 0.01f &&
                     (reAfter.reentryBlocked - reBefore.reentryBlocked) == 1,
                 "3B same-event reentry blocked"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_exc_before"), "3B set mode exc_before"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    const auto ebBefore = rt.GetDispatchRegistry().GetStats();
    rc = FireDamage(rt, host, z2, 11.0f);
    const auto ebAfter = rt.GetDispatchRegistry().GetStats();
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 89.0f) < 0.01f &&
                     (ebAfter.fallbackCalls - ebBefore.fallbackCalls) == 1,
                 "3B exception before original triggers fallback once"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_exc_after"), "3B set mode exc_after"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    const auto eaBefore = rt.GetDispatchRegistry().GetStats();
    rc = FireDamage(rt, host, z2, 14.0f);
    const auto eaAfter = rt.GetDispatchRegistry().GetStats();
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 86.0f) < 0.01f &&
                     (eaAfter.fallbackCalls - eaBefore.fallbackCalls) == 0,
                 "3B exception after original keeps result without double damage"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_timeout_before"), "3B set mode timeout_before"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    const auto tbBefore = rt.GetDispatchRegistry().GetStats();
    rc = FireDamage(rt, host, z2, 9.0f);
    const auto tbAfter = rt.GetDispatchRegistry().GetStats();
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 91.0f) < 0.01f &&
                     (tbAfter.timeouts - tbBefore.timeouts) == 1 &&
                     (tbAfter.fallbackCalls - tbBefore.fallbackCalls) == 1,
                 "3B timeout before original triggers fallback"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_timeout_after"), "3B set mode timeout_after"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    const auto taBefore = rt.GetDispatchRegistry().GetStats();
    rc = FireDamage(rt, host, z2, 8.0f);
    const auto taAfter = rt.GetDispatchRegistry().GetStats();
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 92.0f) < 0.01f &&
                     (taAfter.timeouts - taBefore.timeouts) == 1 &&
                     (taAfter.fallbackCalls - taBefore.fallbackCalls) == 0,
                 "3B timeout after original keeps result"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_base_monster"), "3B set mode CBaseMonster::TakeDamage"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    rc = FireDamage(rt, host, z2, 13.0f);
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 87.0f) < 0.01f,
                 "3B CBaseMonster::TakeDamage called base cleanly"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_base_exc_after"), "3B set mode base exc_after"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    const auto baBefore = rt.GetDispatchRegistry().GetStats();
    rc = FireDamage(rt, host, z2, 16.0f);
    const auto baAfter = rt.GetDispatchRegistry().GetStats();
    if (!Require(rc == 7 && std::fabs(host.GetEntityHealth(z2) - 84.0f) < 0.01f &&
                     (baAfter.fallbackCalls - baBefore.fallbackCalls) == 0,
                 "3B CBaseMonster::TakeDamage marks frame completed"))
        return false;

    if (!Require(SetMode(rt, "s3_mode_self_unload"), "3B set mode self_unload"))
        return false;
    host.SetEntityHealth(z2, 100.0f);
    rc = FireDamage(rt, host, z2, 10.0f);
    if (!Require(rc == 7 && !rt.GetDispatchRegistry().HasOverride("CZombie::TakeDamage"),
                 "3B deferred self-unload completed safely"))
        return false;

    const int remaining = rt.Shutdown();
    return Require(remaining == 0, "Stage3 shutdown remaining_refs == 0");
}

} // namespace hl::scripting::tests::stage3_dispatch
using namespace hl::scripting::tests::stage3_dispatch;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage: stage3_dispatch_tests <fixtureDir> <genScriptsDir>\n";
        return 2;
    }
    return RunSuite(argv[1], argv[2]) ? 0 : 1;
}
