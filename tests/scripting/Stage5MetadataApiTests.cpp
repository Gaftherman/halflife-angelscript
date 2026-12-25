#include "scripting/hl1/IGoldSrcHost.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

#include "scripting/core/ScriptMetadata.h"
#include "scripting/hl1/ScriptRuntime.h"
#include "stage5_fields_gen.h"

using namespace hl::scripting;

namespace hl::scripting::tests::stage5_metadata {

bool Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        return false;
    }
    std::cout << "[PASS] " << msg << "\n";
    return true;
}

class Stage5MockHost final : public IGoldSrcHost {
public:
    Stage5MockHost(std::string gameDir, std::string genDir, int jitMode = 0)
        : m_gameDir(std::move(gameDir)), m_genDir(std::move(genDir)), m_jitMode(jitMode) {
        m_live.resize(16, false);
        m_serial.resize(16, 0);
        m_hp.resize(16, 100.0f);
        m_live[0] = true;
        m_serial[0] = 1;
    }

    int m_jitMode = 0;
    std::vector<bool> m_live;
    std::vector<int> m_serial;
    std::vector<float> m_hp;
    std::unordered_map<int, int> m_intFields;
    std::unordered_map<int, float> m_floatFields;
    std::vector<std::string> infoLogs;
    std::vector<std::string> errorLogs;

    int AllocEntity(float hp = 100.0f) {
        for (int i = 1; i < 16; ++i) {
            if (!m_live[i]) {
                m_live[i] = true;
                m_serial[i] = m_nextSerial++;
                m_hp[i] = hp;
                return i;
            }
        }
        return -1;
    }

    void FreeEntity(int idx) {
        if (idx > 0 && idx < 16)
            m_live[idx] = false;
    }

    void LogInfo(const std::string& m) noexcept override {
        try {
            infoLogs.push_back(m);
        } catch (...) {
        }
    }
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        try {
            errorLogs.push_back(m);
        } catch (...) {
        }
    }
    std::string GetGameDir() const override {
        return m_gameDir;
    }
    std::string GetMapName() const override {
        return "c1a1b";
    }
    float GetTime() const noexcept override {
        return 42.5f;
    }
    float GetGlobalFrametime() const noexcept override {
        return 0.016f;
    }
    int GetGlobalMaxClients() const noexcept override {
        return 16;
    }
    int GetMaxEntities() const noexcept override {
        return 16;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return 50;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 250000;
    }
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx >= 0 && idx < 16 && m_live[idx];
    }
    int GetEdictSerial(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_serial[idx] : 0;
    }
    std::string GetEntityClassname(int idx) const override {
        return idx == 0 ? "worldspawn" : "monster_zombie";
    }
    std::string GetEntityTargetname(int) const override {
        return "z_target";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return Vec3Value{1.0f, 2.0f, 3.0f};
    }
    float GetEntityHealth(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? m_hp[idx] : 0.0f;
    }
    bool SetEntityHealth(int idx, float hp) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        m_hp[idx] = hp;
        return true;
    }
    int CreateNamedEntity(const std::string&) override {
        return AllocEntity();
    }
    bool RemoveEntity(int idx) noexcept override {
        FreeEntity(idx);
        return true;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}
    std::string GetGeneratedScriptsDir() const override {
        return m_genDir;
    }
    int GetJitMode() const noexcept override {
        return m_jitMode;
    }
    int GetEntityFieldInt(int idx, int fid) const noexcept override {
        auto it = m_intFields.find(idx * 1000 + fid);
        return it != m_intFields.end() ? it->second : 0;
    }
    bool SetEntityFieldInt(int idx, int fid, int v) noexcept override {
        m_intFields[idx * 1000 + fid] = v;
        return true;
    }
    float GetEntityFieldFloat(int idx, int fid) const noexcept override {
        auto it = m_floatFields.find(idx * 1000 + fid);
        return it != m_floatFields.end() ? it->second : 0.0f;
    }
    bool SetEntityFieldFloat(int idx, int fid, float v) noexcept override {
        m_floatFields[idx * 1000 + fid] = v;
        return true;
    }
    int ApplyEntityTakeDamage(int idx, float dmg, int) override {
        if (!IsEdictSlotLive(idx))
            return 0;
        m_hp[idx] -= dmg;
        return 1;
    }

private:
    std::string m_gameDir;
    std::string m_genDir;
    int m_nextSerial = 10;
};

Stage5MockHost* g_curHost = nullptr;
int g_curEdict = -1;
int MockOrigTakeDamage(void*, void*, void*, float dmg, int bits) {
    return g_curHost ? g_curHost->ApplyEntityTakeDamage(g_curEdict, dmg, bits) : 0;
}

void WriteFile(const std::filesystem::path& p, const std::string& content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << content;
}

bool TestMetadataParser() {
    ParsedMetadata pm;
    std::string err;
    if (!Require(
            ScriptMetadataParser::ParseList({"Name(\"mod::z\")", "Override(\"CZombie::TakeDamage\")", "Priority(-5)",
                                             "range [0, 250.5]", "factory func = MakeEnt", "KeyValue(\"hp\")", "Save"},
                                            pm, err),
            "parser accepts valid tags"))
        return false;
    if (!Require(pm.name == "mod::z" && pm.overrideTarget == "CZombie::TakeDamage" && pm.priority == -5 && pm.range &&
                     pm.range->minVal == 0.0 && pm.range->maxVal == 250.5 && pm.factoryFunc == "MakeEnt" &&
                     pm.keyValue == "hp" && pm.save,
                 "parser extracted all fields"))
        return false;

    if (!Require(!ScriptMetadataParser::ParseOne("range [10, 5]", pm, err), "parser rejects min > max"))
        return false;
    if (!Require(!ScriptMetadataParser::ParseList({"ServerOnly", "ClientAllowed"}, pm, err),
                 "parser rejects conflicting scope flags"))
        return false;
    if (!Require(!ScriptMetadataParser::ParseOne("BogusTag(1)", pm, err), "parser rejects unknown tag"))
        return false;
    if (!Require(!ScriptMetadataParser::ParseList({"Name(\"a\")", "Name(\"b\")"}, pm, err),
                 "parser rejects duplicate [Name]"))
        return false;
    return true;
}

bool TestRuntimeIntegration(const std::string& genDir, int jitMode) {
    const auto tmpRoot = std::filesystem::temp_directory_path() / ("hl_stage5_test_m" + std::to_string(jitMode));
    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);
    const auto pluginsDir = tmpRoot / "scripts" / "plugins";

    WriteFile(
        pluginsDir / "mod_a.as",
        "int g_hits = 0;\n"
        "[Override(\"CZombie\")]\n"
        "class HighPrioZombie : CZombie {\n"
        "    [Priority(10)]\n"
        "    [Override(\"CZombie::TakeDamage\")]\n"
        "    int TakeDamage(entvars_t@ inf, entvars_t@ atk, float dmg, int bits) override {\n"
        "        ++g_hits;\n"
        "        int cond = this.m_afConditions;\n"
        "        this.m_afConditions = cond | bits_COND_LIGHT_DAMAGE;\n"
        "        this.m_flNextFlinch = gpGlobals.time + 2.0f;\n"
        "        if (atk !is null && atk.IsValid()) {\n"
        "            Vector v = atk.origin;\n"
        "            float l = v.Length();\n"
        "            if (l < 0.0f) return 0;\n"
        "        }\n"
        "        return CZombie::TakeDamage(inf, atk, dmg * 0.5f, bits);\n"
        "    }\n"
        "}\n"
        "[Command(\"s5_check\")]\n"
        "[ServerOnly]\n"
        "void CmdCheck(const string &in cmd, int c) {\n"
        "    int pad = 1;\n"
        "    EHANDLE h0 = Server::GetEntityHandle(0);\n"
        "    entvars_t@ ev0 = Server::GetEntVars(h0);\n"
        "    EHANDLE h1 = ev0 !is null ? ev0.GetHandle() : EHANDLE();\n"
        "    Log::Info(\"s5_hits=\" + g_hits + \" t=\" + gpGlobals.time + \" pad=\" + pad + \" ep=\" + h1.mapEpoch);\n"
        "}\n");

    WriteFile(pluginsDir / "mod_b.as",
              "[Override(\"CZombie\")]\n"
              "class LowPrioZombie : CZombie {\n"
              "    [Name(\"custom_low\")]\n"
              "    [Priority(1)]\n"
              "    [Override(\"CZombie::TakeDamage\")]\n"
              "    int TakeDamage(entvars_t@ inf, entvars_t@ atk, float dmg, int bits) override {\n"
              "        return CZombie::TakeDamage(inf, atk, dmg + 4.0f, bits);\n"
              "    }\n"
              "}\n");

    WriteFile(pluginsDir / "mod_collide.as",
              "[Override(\"CZombie\")]\n"
              "class CollideZombie : CZombie {\n"
              "    [Name(\"custom_low\")]\n"
              "    [Override(\"CZombie::TakeDamage\")]\n"
              "    int TakeDamage(entvars_t@ inf, entvars_t@ atk, float dmg, int bits) override { return 0; }\n"
              "}\n");

    WriteFile(pluginsDir / "mod_free_override.as",
              "[Override(\"CZombie::TakeDamage\")]\n"
              "int BadFree(entvars_t@ inf, entvars_t@ atk, float dmg, int bits) { return 0; }\n");

    WriteFile(pluginsDir / "mod_access_mask.as", "void PluginInit() {\n"
                                                 "    EHANDLE h;\n"
                                                 "    int x = __hl_native::GetFieldInt(h, 0);\n"
                                                 "    Log::Info(\"\" + x);\n"
                                                 "}\n");

    WriteFile(pluginsDir / "mod_bad_factory.as", "entvars_t@ BadFactory() { return null; }\n"
                                                 "[Entity(\"bad_ent\")]\n"
                                                 "[factory func = BadFactory]\n"
                                                 "class BadEnt : CBaseEntity {}\n");

    WriteFile(pluginsDir / "mod_dup_kv.as", "[Entity(\"dup_kv_ent\")]\n"
                                            "class DupKvEnt : CBaseEntity {\n"
                                            "    [KeyValue(\"k\")] int a = 1;\n"
                                            "    [KeyValue(\"k\")] int b = 2;\n"
                                            "}\n");

    WriteFile(pluginsDir / "mod_misplaced_meta.as", "[Entity(\"wrong_spot\")]\n"
                                                    "void NotAClass() {}\n");

    Stage5MockHost host(tmpRoot.string(), genDir, jitMode);
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    if (!Require(rt.EnsureInitialized(err), "Stage5 runtime initialized"))
        return false;
    rt.OnWorldSpawnBegin();

    if (!Require(rt.LoadPlugin("plugins/mod_a.as", err), "mod_a loaded with fallback [Name]")) {
        std::cerr << "  mod_a err: " << err << "\n";
        for (const auto& e : host.errorLogs)
            std::cerr << "  host_err: " << e << "\n";
        return false;
    }
    if (!Require(rt.GetDispatchRegistry().Exists("mod_a::HighPrioZombie::TakeDamage"),
                 "fallback [Name] format matches module::Class::Method"))
        return false;
    if (!Require(rt.LoadPlugin("plugins/mod_b.as", err), "mod_b loaded with explicit [Name]"))
        return false;
    if (!Require(!rt.LoadPlugin("plugins/mod_collide.as", err), "duplicate [Name] collision rejected atomically"))
        return false;
    if (!Require(rt.GetDispatchRegistry().Exists("custom_low"), "existing mod_b survived collision rollback"))
        return false;
    if (!Require(!rt.LoadPlugin("plugins/mod_free_override.as", err), "free-function [Override] rejected"))
        return false;
    if (!Require(!rt.LoadPlugin("plugins/mod_access_mask.as", err), "AccessMask blocked direct __hl_native call"))
        return false;
    if (!Require(!rt.LoadPlugin("plugins/mod_bad_factory.as", err),
                 "custom [factory] returning native handle rejected"))
        return false;
    if (!Require(!rt.LoadPlugin("plugins/mod_dup_kv.as", err), "duplicate [KeyValue] rejected"))
        return false;
    if (!Require(!rt.LoadPlugin("plugins/mod_misplaced_meta.as", err), "misplaced [Entity] on free function rejected"))
        return false;

    const int zIdx = host.AllocEntity(100.0f);
    g_curHost = &host;
    g_curEdict = zIdx;
    const int rc = rt.DispatchZombieTakeDamage(zIdx, 0, 0, 20.0f, 0, MockOrigTakeDamage, &host, nullptr, nullptr);
    g_curHost = nullptr;
    if (!Require(rc == 1 && std::fabs(host.GetEntityHealth(zIdx) - 86.0f) < 0.01f,
                 "priority chain 10->1 applied (20*0.5)+4=14 damage"))
        return false;

    const int afId = static_cast<int>(generated::EntityFieldId::CBaseMonster_m_afConditions);
    const int flId = static_cast<int>(generated::EntityFieldId::CZombie_m_flNextFlinch);
    if (!Require((host.GetEntityFieldInt(zIdx, afId) & (1 << 8)) != 0,
                 "private CBaseMonster::m_afConditions written via virtual property"))
        return false;
    if (!Require(std::fabs(host.GetEntityFieldFloat(zIdx, flId) - 44.5f) < 0.01f,
                 "CZombie::m_flNextFlinch read gpGlobals.time + 2.0f"))
        return false;

    if (!Require(rt.GetDispatchRegistry().SetEnabled("custom_low", false), "Dispatch::SetEnabled(false) succeeded"))
        return false;
    host.SetEntityHealth(zIdx, 100.0f);
    g_curHost = &host;
    g_curEdict = zIdx;
    rt.DispatchZombieTakeDamage(zIdx, 0, 0, 20.0f, 0, MockOrigTakeDamage, &host, nullptr, nullptr);
    g_curHost = nullptr;
    if (!Require(std::fabs(host.GetEntityHealth(zIdx) - 90.0f) < 0.01f, "disabled low-priority override skipped"))
        return false;

    if (!Require(rt.GetDispatchRegistry().Unregister("custom_low") && !rt.GetDispatchRegistry().Exists("custom_low"),
                 "Dispatch::Unregister removed entry"))
        return false;

    if (!Require(rt.ExecuteCommand("s5_check", CommandScope::ServerOnly, 0, err), "[Command] + gpGlobals.time ran"))
        return false;

    host.FreeEntity(zIdx);
    rt.OnEntityFreed(zIdx);
    const int rem = rt.Shutdown();
    std::filesystem::remove_all(tmpRoot, ec);
    return Require(rem == 0, "Stage5 runtime shutdown remaining_refs == 0");
}

} // namespace hl::scripting::tests::stage5_metadata
using namespace hl::scripting::tests::stage5_metadata;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: stage5_metadata_api_tests <genScriptsDir> [metadata.json]\n";
        return 2;
    }
    bool ok = TestMetadataParser();
    ok = ok && TestRuntimeIntegration(argv[1], 0);
    ok = ok && TestRuntimeIntegration(argv[1], 1);
    ok = ok && TestRuntimeIntegration(argv[1], 2);
    return ok ? 0 : 1;
}
