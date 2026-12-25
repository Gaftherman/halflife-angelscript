#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "as_hooks_gen.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptAiBindings.h"
#include "scripting/hl1/ScriptRuntime.h"
#include "scripting/hl1/ScriptScheduleRegistry.h"
#include "scripting/hl1/ScriptSkillData.h"

namespace hl::scripting::tests::stage8_bench {

using namespace hl::scripting;

#if defined(_MSC_VER)
#define HL_NOINLINE __declspec(noinline)
#else
#define HL_NOINLINE __attribute__((noinline))
#endif

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage8_universal_api_bench] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

struct MockRawEntVars {
    float health = 100.0f;
    float maxHealth = 100.0f;
    float yawSpeed = 90.0f;
    float nextThink = 0.0f;
    int deadFlag = 0;
    int flags = 0;
    int body = 0;
    int effects = 0;
    int weapons = 0;
    int spawnFlags = 0;
    Vec3Value origin{};
    Vec3Value angles{};
    Vec3Value vAngle{};
    Vec3Value velocity{};
    Vec3Value punchAngle{};
};

struct MockEntity {
    bool live = false;
    int freeFlag = 1;
    int serial = 1;
    std::string classname;
    MockRawEntVars v{};
    int ammo[32]{};
    std::uint32_t randomSeed = 42u;
    float nextAttack = 0.0f;
    int weaponVolume = 0;
    int weaponFlash = 0;
    int primaryAmmoType = 1;
    int clip = 17;
    int id = 2;
    int defaultAmmo = 17;
    bool fireOnEmpty = true;
    float nextPrimaryAttack = 0.0f;
    float nextSecondaryAttack = 0.0f;
    float timeWeaponIdle = 0.0f;
};

struct NetMsgRecord {
    int dest = 0;
    int msgType = 0;
    std::vector<std::string> strings;
    std::vector<int> ints;
    bool ended = false;
};

class Stage8Host final : public IGoldSrcHost {
public:
    std::string gameDir;
    std::string genDir;
    float time = 10.0f;
    int budgetMs = 500;
    std::uint64_t budgetSteps = 500000;
    int jitMode = 1;
    bool multiplayer = false;
    ScriptSkillData skillData{};
    MockEntity ents[16];

    int precacheModelCount = 0;
    int precacheSoundCount = 0;
    int precacheEventCount = 0;
    int emitSoundCount = 0;
    std::string lastEmitSound;
    int removeCount = 0;
    int respawnCount = 0;
    int playbackEventCount = 0;
    std::uint32_t lastPlaybackEvent = 0;
    int lastPlaybackEmpty = -1;
    int fireBulletsPlayerCount = 0;
    int playerAnimCount = 0;
    int suitUpdateCount = 0;
    std::string lastSuitUpdate;
    int emptySoundCount = 0;
    int defaultReloadCount = 0;
    int sendWeaponAnimCount = 0;
    int giveAmmoCount = 0;
    int takeHealthCount = 0;
    int msgAbortCount = 0;
    int msgBeginCalls = 0;
    bool msgOpen = false;
    NetMsgRecord curMsg{};
    std::vector<NetMsgRecord> sentMsgs;

    Stage8Host() {
        skillData.plrDmgCrowbar = 10.0f;
        skillData.plrDmg9MM = 8.0f;
        skillData.hgruntHealth = 50.0f;
        skillData.hgruntDmgKick = 10.0f;
        skillData.hgruntShotgunPellets = 5.0f;
        skillData.hgruntGrenadeSpeed = 600.0f;
        skillData.healthkitCapacity = 15.0f;
        ResetEntities();
    }

    void ResetEntities() {
        for (auto& e : ents) {
            e = MockEntity{};
        }
        auto setup = [&](int idx, const char* cls, float hp) {
            ents[idx].live = true;
            ents[idx].freeFlag = 0;
            ents[idx].serial = 1;
            ents[idx].classname = cls;
            ents[idx].v.health = hp;
            ents[idx].v.maxHealth = 100.0f;
        };
        setup(1, "weapon_glock", 100.0f);
        setup(2, "player", 60.0f);
        ents[2].v.origin = {0.0f, 0.0f, 0.0f};
        ents[2].v.vAngle = {0.0f, 0.0f, 0.0f};
        ents[2].ammo[1] = 34;
        setup(3, "item_healthkit", 1.0f);
        setup(4, "ammo_9mmclip", 1.0f);
        setup(5, "monster_human_grunt", 50.0f);
        ents[5].v.origin = {100.0f, 20.0f, 0.0f};
        ents[5].v.velocity = {3.0f, 4.0f, 0.0f};
        setup(6, "weapon_crowbar", 100.0f);
        setup(7, "monster_barney", 35.0f);
        setup(8, "monster_ichthyosaur", 200.0f);
        setup(9, "grenade", 10.0f);
        setup(10, "func_button", 10.0f);
    }

    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& msg) noexcept override {
        std::cerr << "[host-err] " << msg << "\n";
    }
    std::string GetGameDir() const override {
        return gameDir;
    }
    std::string GetMapName() const override {
        return "c1a3a";
    }
    float GetTime() const noexcept override {
        return time;
    }
    int GetMaxEntities() const noexcept override {
        return 16;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return budgetMs;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return budgetSteps;
    }
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx >= 0 && idx < 16 && ents[idx].live && ents[idx].freeFlag == 0;
    }
    int GetEdictSerial(int idx) const noexcept override {
        return (idx >= 0 && idx < 16) ? ents[idx].serial : 0;
    }
    std::string GetEntityClassname(int idx) const override {
        return IsEdictSlotLive(idx) ? ents[idx].classname : "";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? ents[idx].v.origin : Vec3Value{};
    }
    float GetEntityHealth(int idx) const noexcept override {
        return IsEdictSlotLive(idx) ? ents[idx].v.health : 0.0f;
    }
    bool SetEntityHealth(int idx, float h) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        ents[idx].v.health = h;
        return true;
    }
    int CreateNamedEntity(const std::string&) override {
        return -1;
    }
    bool RemoveEntity(int idx) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        ents[idx].live = false;
        ents[idx].freeFlag = 1;
        ++removeCount;
        return true;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}
    std::string GetGeneratedScriptsDir() const override {
        return genDir;
    }
    int GetJitMode() const noexcept override {
        return jitMode;
    }
    bool IsMultiplayer() const noexcept override {
        return multiplayer;
    }
    Vec3Value GetGlobalVForward() const noexcept override {
        return {1.0f, 0.0f, 0.0f};
    }

    ScriptSkillData* GetSkillDataPtr() noexcept override {
        return &skillData;
    }
    bool GetRawEntVarsBinding(int idx, RawEntVarsBinding& out) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        out.rawPtr = const_cast<MockRawEntVars*>(&ents[idx].v);
        out.liveFreePtr = &ents[idx].freeFlag;
        out.liveSerialPtr = &ents[idx].serial;
        out.cachedSerial = ents[idx].serial;
        return true;
    }
    const EntVarsLayoutDesc* GetEntVarsLayoutDesc() const noexcept override {
        static const EntVarsLayoutDesc kDesc = []() {
            EntVarsLayoutDesc d;
            ScriptEntVars::FillIntrinsicLayout(d);
            using K = EntVarsIntrinsicKind;
            d.fields = {
                {"health", K::Float, offsetof(MockRawEntVars, health)},
                {"max_health", K::Float, offsetof(MockRawEntVars, maxHealth)},
                {"yaw_speed", K::Float, offsetof(MockRawEntVars, yawSpeed)},
                {"nextthink", K::Float, offsetof(MockRawEntVars, nextThink)},
                {"deadflag", K::Int, offsetof(MockRawEntVars, deadFlag)},
                {"flags", K::Int, offsetof(MockRawEntVars, flags)},
                {"body", K::Int, offsetof(MockRawEntVars, body)},
                {"effects", K::Int, offsetof(MockRawEntVars, effects)},
                {"weapons", K::Int, offsetof(MockRawEntVars, weapons)},
                {"spawnflags", K::Int, offsetof(MockRawEntVars, spawnFlags)},
                {"origin", K::Vec, offsetof(MockRawEntVars, origin)},
                {"angles", K::Vec, offsetof(MockRawEntVars, angles)},
                {"v_angle", K::Vec, offsetof(MockRawEntVars, vAngle)},
                {"velocity", K::Vec, offsetof(MockRawEntVars, velocity)},
                {"punchangle", K::Vec, offsetof(MockRawEntVars, punchAngle)},
            };
            d.valid = true;
            return d;
        }();
        return &kDesc;
    }

    float GetEntVarsFloat(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return 0.0f;
        const auto& v = ents[idx].v;
        if (f == EntVarsFieldId::Health)
            return v.health;
        if (f == EntVarsFieldId::MaxHealth)
            return v.maxHealth;
        if (f == EntVarsFieldId::YawSpeed)
            return v.yawSpeed;
        if (f == EntVarsFieldId::NextThink)
            return v.nextThink;
        return 0.0f;
    }
    bool SetEntVarsFloat(int idx, EntVarsFieldId f, float val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        auto& v = ents[idx].v;
        if (f == EntVarsFieldId::Health)
            v.health = val;
        else if (f == EntVarsFieldId::MaxHealth)
            v.maxHealth = val;
        else if (f == EntVarsFieldId::YawSpeed)
            v.yawSpeed = val;
        else if (f == EntVarsFieldId::NextThink)
            v.nextThink = val;
        else
            return false;
        return true;
    }
    int GetEntVarsInt(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return 0;
        const auto& v = ents[idx].v;
        if (f == EntVarsFieldId::DeadFlag)
            return v.deadFlag;
        if (f == EntVarsFieldId::Flags)
            return v.flags;
        if (f == EntVarsFieldId::Body)
            return v.body;
        if (f == EntVarsFieldId::Effects)
            return v.effects;
        if (f == EntVarsFieldId::Weapons)
            return v.weapons;
        if (f == EntVarsFieldId::SpawnFlags)
            return v.spawnFlags;
        return 0;
    }
    bool SetEntVarsInt(int idx, EntVarsFieldId f, int val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        auto& v = ents[idx].v;
        if (f == EntVarsFieldId::DeadFlag)
            v.deadFlag = val;
        else if (f == EntVarsFieldId::Flags)
            v.flags = val;
        else if (f == EntVarsFieldId::Body)
            v.body = val;
        else if (f == EntVarsFieldId::Effects)
            v.effects = val;
        else if (f == EntVarsFieldId::Weapons)
            v.weapons = val;
        else if (f == EntVarsFieldId::SpawnFlags)
            v.spawnFlags = val;
        else
            return false;
        return true;
    }
    Vec3Value GetEntVarsVec(int idx, EntVarsFieldId f) const noexcept override {
        if (!IsEdictSlotLive(idx))
            return {};
        const auto& v = ents[idx].v;
        if (f == EntVarsFieldId::Origin)
            return v.origin;
        if (f == EntVarsFieldId::Angles)
            return v.angles;
        if (f == EntVarsFieldId::VAngle)
            return v.vAngle;
        if (f == EntVarsFieldId::Velocity)
            return v.velocity;
        if (f == EntVarsFieldId::PunchAngle)
            return v.punchAngle;
        return {};
    }
    bool SetEntVarsVec(int idx, EntVarsFieldId f, const Vec3Value& val) noexcept override {
        if (!IsEdictSlotLive(idx))
            return false;
        auto& v = ents[idx].v;
        if (f == EntVarsFieldId::Origin)
            v.origin = val;
        else if (f == EntVarsFieldId::Angles)
            v.angles = val;
        else if (f == EntVarsFieldId::VAngle)
            v.vAngle = val;
        else if (f == EntVarsFieldId::Velocity)
            v.velocity = val;
        else if (f == EntVarsFieldId::PunchAngle)
            v.punchAngle = val;
        else
            return false;
        return true;
    }
    bool SetEntVarsString(int idx, EntVarsFieldId f, const std::string& val) override {
        if (!IsEdictSlotLive(idx))
            return false;
        if (f == EntVarsFieldId::Classname) {
            ents[idx].classname = val;
            return true;
        }
        return false;
    }

    int GetUserMsgId(const char* name) const noexcept override {
        if (name != nullptr && std::strcmp(name, "ItemPickup") == 0)
            return 77;
        return 0;
    }
    bool MessageBegin(int dest, int msgType, const Vec3Value*, int) noexcept override {
        if (msgOpen || msgType <= 0)
            return false;
        msgOpen = true;
        ++msgBeginCalls;
        curMsg = NetMsgRecord{};
        curMsg.dest = dest;
        curMsg.msgType = msgType;
        return true;
    }
    void WriteByte(int v) noexcept override {
        if (msgOpen)
            curMsg.ints.push_back(v);
    }
    void WriteString(const std::string& v) noexcept override {
        if (msgOpen)
            curMsg.strings.push_back(v);
    }
    void MessageEnd() noexcept override {
        if (msgOpen) {
            msgOpen = false;
            curMsg.ended = true;
            sentMsgs.push_back(curMsg);
        }
    }
    void MessageAbort() noexcept override {
        if (msgOpen) {
            msgOpen = false;
            ++msgAbortCount;
        }
    }

    int PrecacheModel(const std::string&) override {
        return ++precacheModelCount;
    }
    int PrecacheSound(const std::string&) override {
        return ++precacheSoundCount;
    }
    std::uint32_t PrecacheEvent(int, const std::string&) override {
        return static_cast<std::uint32_t>(++precacheEventCount);
    }
    void EmitSound(int, int, const std::string& sample, float, float, int, int) override {
        ++emitSoundCount;
        lastEmitSound = sample;
    }
    void PlaybackEvent(int, int, std::uint32_t ev, float, const Vec3Value&, const Vec3Value&, float, float, int, int,
                       int b1, int) override {
        ++playbackEventCount;
        lastPlaybackEvent = ev;
        lastPlaybackEmpty = b1;
    }
    int GameRulesItemShouldRespawn(int) const noexcept override {
        return multiplayer ? 1 : 0;
    }
    void ItemRespawn(int) override {
        ++respawnCount;
    }
    int EntityTakeHealth(int idx, float amt, int) override {
        if (!IsEdictSlotLive(idx))
            return 0;
        if (ents[idx].v.health >= ents[idx].v.maxHealth)
            return 0;
        ents[idx].v.health = std::min(ents[idx].v.maxHealth, ents[idx].v.health + amt);
        ++takeHealthCount;
        return 1;
    }
    int EntityGiveAmmo(int idx, int count, const std::string&, int maxAmmo) override {
        if (!IsEdictSlotLive(idx))
            return -1;
        if (ents[idx].ammo[1] >= maxAmmo)
            return -1;
        ents[idx].ammo[1] = std::min(maxAmmo, ents[idx].ammo[1] + count);
        ++giveAmmoCount;
        return 1;
    }
    int WeaponGetPlayer(int) const noexcept override {
        return 2;
    }
    bool WeaponDefaultDeploy(int, const std::string&, const std::string&, int, const std::string&, int, int) override {
        return true;
    }
    bool WeaponDefaultReload(int idx, int clipSize, int, float, int) override {
        if (!IsEdictSlotLive(idx))
            return false;
        const int need = clipSize - ents[idx].clip;
        const int take = std::min(need, ents[2].ammo[1]);
        if (take <= 0)
            return false;
        ents[idx].clip += take;
        ents[2].ammo[1] -= take;
        ++defaultReloadCount;
        return true;
    }
    void WeaponSendAnim(int, int, int, int) override {
        ++sendWeaponAnimCount;
    }
    void WeaponPlayEmptySound(int) override {
        ++emptySoundCount;
    }
    int WeaponGetPrimaryAmmoType(int idx) const noexcept override {
        return ents[idx].primaryAmmoType;
    }
    void WeaponSetPrimaryAmmoType(int idx, int v) noexcept override {
        ents[idx].primaryAmmoType = v;
    }
    int WeaponGetClip(int idx) const noexcept override {
        return ents[idx].clip;
    }
    void WeaponSetClip(int idx, int v) noexcept override {
        ents[idx].clip = v;
    }
    int WeaponGetId(int idx) const noexcept override {
        return ents[idx].id;
    }
    void WeaponSetId(int idx, int v) noexcept override {
        ents[idx].id = v;
    }
    int WeaponGetDefaultAmmo(int idx) const noexcept override {
        return ents[idx].defaultAmmo;
    }
    void WeaponSetDefaultAmmo(int idx, int v) noexcept override {
        ents[idx].defaultAmmo = v;
    }
    bool WeaponGetFireOnEmpty(int idx) const noexcept override {
        return ents[idx].fireOnEmpty;
    }
    void WeaponSetFireOnEmpty(int idx, bool v) noexcept override {
        ents[idx].fireOnEmpty = v;
    }
    float WeaponGetNextPrimaryAttack(int idx) const noexcept override {
        return ents[idx].nextPrimaryAttack;
    }
    void WeaponSetNextPrimaryAttack(int idx, float v) noexcept override {
        ents[idx].nextPrimaryAttack = v;
    }
    float WeaponGetNextSecondaryAttack(int idx) const noexcept override {
        return ents[idx].nextSecondaryAttack;
    }
    void WeaponSetNextSecondaryAttack(int idx, float v) noexcept override {
        ents[idx].nextSecondaryAttack = v;
    }
    float WeaponGetTimeWeaponIdle(int idx) const noexcept override {
        return ents[idx].timeWeaponIdle;
    }
    void WeaponSetTimeWeaponIdle(int idx, float v) noexcept override {
        ents[idx].timeWeaponIdle = v;
    }
    void PlayerSetAnimation(int, int) override {
        ++playerAnimCount;
    }
    Vec3Value PlayerFireBulletsPlayer(int, std::uint32_t, const Vec3Value&, const Vec3Value& dir, const Vec3Value&,
                                      float, int, int, int, int, int) override {
        ++fireBulletsPlayerCount;
        return dir;
    }
    void PlayerSetSuitUpdate(int, const std::string& name, bool, int) override {
        ++suitUpdateCount;
        lastSuitUpdate = name;
    }
    void PlayerSetNextAttack(int idx, float v) override {
        ents[idx].nextAttack = v;
    }
    float PlayerGetNextAttack(int idx) const noexcept override {
        return ents[idx].nextAttack;
    }
    void PlayerSetWeaponVolume(int idx, int v) override {
        ents[idx].weaponVolume = v;
    }
    int PlayerGetWeaponVolume(int idx) const noexcept override {
        return ents[idx].weaponVolume;
    }
    void PlayerSetWeaponFlash(int idx, int v) noexcept override {
        ents[idx].weaponFlash = v;
    }
    int PlayerGetWeaponFlash(int idx) const noexcept override {
        return ents[idx].weaponFlash;
    }
    std::uint32_t PlayerGetRandomSeed(int idx) const noexcept override {
        return ents[idx].randomSeed;
    }
    int PlayerGetAmmo(int idx, int slot) const noexcept override {
        return (idx >= 0 && idx < 16 && slot >= 0 && slot < 32) ? ents[idx].ammo[slot] : 0;
    }
    void PlayerSetAmmo(int idx, int slot, int val) noexcept override {
        if (idx >= 0 && idx < 16 && slot >= 0 && slot < 32)
            ents[idx].ammo[slot] = val;
    }
};

std::filesystem::path MakeTempGameDir(const std::string& tag) {
    const auto p = std::filesystem::temp_directory_path() / ("hl_stage8_" + tag);
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p / "scripts" / "plugins");
    std::filesystem::create_directories(p / "scripts" / "weapons");
    std::filesystem::create_directories(p / "scripts" / "items");
    std::filesystem::create_directories(p / "scripts" / "entities");
    return p;
}

void WriteFile(const std::filesystem::path& p, const std::string& content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << content;
}

struct VirtualBase {
    virtual ~VirtualBase() = default;
    virtual float Compute(MockRawEntVars& v, float dt) = 0;
};

struct VirtualEntity final : VirtualBase {
    HL_NOINLINE float Compute(MockRawEntVars& v, float dt) override {
        float nx = v.origin.x + v.velocity.x * dt;
        float ny = v.origin.y + v.velocity.y * dt;
        float nz = v.origin.z + v.velocity.z * dt;
        float len = std::sqrt(v.velocity.x * v.velocity.x + v.velocity.y * v.velocity.y + v.velocity.z * v.velocity.z);
        v.origin = {nx, ny, nz};
        v.yawSpeed = len + std::fabs(v.angles.y);
        return v.yawSpeed;
    }
};

HL_NOINLINE float BenchCppInlined(MockRawEntVars& v, int iters) {
    float acc = 0.0f;
    for (int i = 0; i < iters; ++i) {
        v.origin.x += v.velocity.x * 0.01f;
        v.origin.y += v.velocity.y * 0.01f;
        v.origin.z += v.velocity.z * 0.01f;
        float len = std::sqrt(v.velocity.x * v.velocity.x + v.velocity.y * v.velocity.y + v.velocity.z * v.velocity.z);
        v.yawSpeed = len + std::fabs(v.angles.y);
        acc += v.yawSpeed;
    }
    return acc;
}

HL_NOINLINE float BenchCppVirtual(VirtualBase* ent, MockRawEntVars& v, int iters) {
    float acc = 0.0f;
    for (int i = 0; i < iters; ++i) {
        acc += ent->Compute(v, 0.01f);
    }
    return acc;
}

void TestParityAndSafety(const std::filesystem::path& genDir, const std::filesystem::path& modScriptsDir) {
    const auto gameDir = MakeTempGameDir("parity");
    std::filesystem::copy_file(modScriptsDir / "weapons" / "weapon_glock.as",
                               gameDir / "scripts" / "weapons" / "weapon_glock.as",
                               std::filesystem::copy_options::overwrite_existing);
    std::filesystem::copy_file(modScriptsDir / "items" / "item_healthkit.as",
                               gameDir / "scripts" / "items" / "item_healthkit.as",
                               std::filesystem::copy_options::overwrite_existing);

    const std::string familiesAs = R"(#include "hl_generated_extern.as"

[ReplaceEntity("func_button")]
class TestButton : CBaseToggle {
    void Spawn() {}
}
[ReplaceEntity("monster_barney")]
class TestBarney : CTalkMonster {
    int Classify() { return CLASS_PLAYER_ALLY; }
}
[ReplaceEntity("monster_ichthyosaur")]
class TestIcky : CFlyingMonster {
    int Classify() { return CLASS_ALIEN_PREY; }
}
[ReplaceEntity("grenade")]
class TestGrenade : CGrenade {
    void Spawn() {}
}
void TestNetMsgAbort() {
    MESSAGE_BEGIN(MSG_ONE, gmsgItemPickup, g_vecZero, EHANDLE());
    WRITE_STRING("before_fault");
    MESSAGE_BEGIN(MSG_ONE, gmsgItemPickup, g_vecZero, EHANDLE());
    array<int> a(1);
    a[99] = 1;
}
void TestNetMsgClean() {
    MESSAGE_BEGIN(MSG_ONE, gmsgItemPickup, g_vecZero, EHANDLE());
    WRITE_STRING("clean_ok");
    MESSAGE_END();
}
void TestNetMsgUnclosed() {
    MESSAGE_BEGIN(MSG_ONE, gmsgItemPickup, g_vecZero, EHANDLE());
    WRITE_STRING("unclosed");
}
)";
    WriteFile(gameDir / "scripts" / "plugins" / "stage8_families.as", familiesAs);
    WriteFile(gameDir / "scripts" / "plugins" / "stage8_bad_player.as",
              R"(#include "hl_generated_extern.as"
[ReplaceEntity("player")]
class BadPlayer : CBaseEntity {
    void Spawn() {}
}
)");

    Stage8Host host;
    host.gameDir = gameDir.string();
    host.genDir = genDir.string();
    host.jitMode = 1;

    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Require(rt.EnsureInitialized(err), "EnsureInitialized: " + err);
    rt.OnWorldSpawnBegin();
    rt.OnWorldPrecache(true);

    Require(rt.LoadPlugin("weapons/weapon_glock.as", err), "load weapon_glock.as: " + err);
    Require(rt.LoadPlugin("items/item_healthkit.as", err), "load item_healthkit.as: " + err);
    Require(rt.LoadPlugin("plugins/stage8_families.as", err), "load stage8_families.as: " + err);
    Require(!rt.LoadPlugin("plugins/stage8_bad_player.as", err), "expected [ReplaceEntity(\"player\")] rejection");
    Require(rt.GetEntityReplacements().Find("player") == nullptr, "player must not be replaceable");

    const char* kClasses[] = {"weapon_glock", "weapon_9mmhandgun", "ammo_9mmclip",        "item_healthkit",
                              "func_button",  "monster_barney",    "monster_ichthyosaur", "grenade"};
    for (const char* cls : kClasses) {
        Require(rt.GetEntityReplacements().Find(cls) != nullptr, std::string("missing replacement: ") + cls);
    }

    // Exercise 1:1 weapon_glock.as
    EntityHandle glockH = rt.MakeEntityHandle(1);
    asIScriptObject* glockObj = rt.CreateReplacedEntityInstance("weapon_glock", glockH);
    Require(glockObj != nullptr, "create weapon_glock");
    const auto* glockEntry = rt.GetEntityReplacements().Find("weapon_glock");
    auto callObj = [&](const EntityReplacementEntry* e, asIScriptObject* o, EntityVirtualSlot slot,
                       const std::function<void(asIScriptContext&)>& prep = {},
                       const std::function<void(asIScriptContext&)>& cap = {}) {
        asIScriptFunction* fn = e->vtable.Get(slot);
        Require(fn != nullptr, "missing virtual slot");
        rt.GetModuleManager().EnterModuleInvocation(e->moduleId);
        auto res = rt.GetContextPool().ExecuteFunction(
            *fn, e->moduleId, false,
            [o, &prep](asIScriptContext& ctx) {
                ctx.SetObject(o);
                if (prep)
                    prep(ctx);
            },
            cap);
        rt.GetModuleManager().ExitModuleInvocation(e->moduleId);
        Require(res.status == ExecutionStatus::Ok, "virtual call failed: " + res.diagnostic);
    };

    callObj(glockEntry, glockObj, EntityVirtualSlot::Spawn);
    Require(host.ents[1].classname == "weapon_9mmhandgun", "glock classname alias");
    Require(host.ents[1].id == 2 && host.ents[1].defaultAmmo == 17, "glock spawn fields");
    Require(host.precacheEventCount >= 2, "glock precache events");

    callObj(glockEntry, glockObj, EntityVirtualSlot::PrimaryAttack);
    Require(host.ents[1].clip == 16 && host.fireBulletsPlayerCount == 1 && host.playbackEventCount == 1 &&
                host.playerAnimCount == 1 && host.ents[2].weaponVolume == 1000 && (host.ents[2].v.effects & 2) != 0,
            "glock primary attack parity");

    callObj(glockEntry, glockObj, EntityVirtualSlot::SecondaryAttack);
    Require(host.ents[1].clip == 15 && host.fireBulletsPlayerCount == 2 && host.playbackEventCount == 2,
            "glock secondary attack parity");

    callObj(glockEntry, glockObj, EntityVirtualSlot::Reload);
    Require(host.defaultReloadCount == 1 && host.ents[1].clip == 17, "glock tactical reload parity");

    // Exhaust clip + reserve ammo -> verify HEV suit update
    host.ents[1].clip = 1;
    host.ents[2].ammo[1] = 0;
    callObj(glockEntry, glockObj, EntityVirtualSlot::PrimaryAttack);
    Require(host.ents[1].clip == 0 && host.suitUpdateCount == 1 && host.lastSuitUpdate == "!HEV_AMO0" &&
                host.lastPlaybackEmpty == 1,
            "glock empty HEV suit update");

    callObj(glockEntry, glockObj, EntityVirtualSlot::PrimaryAttack);
    Require(host.emptySoundCount == 1, "glock dry fire empty sound");
    glockObj->Release();

    // Exercise CGlockAmmo::AddAmmo
    EntityHandle ammoH = rt.MakeEntityHandle(4);
    asIScriptObject* ammoObj = rt.CreateReplacedEntityInstance("ammo_9mmclip", ammoH);
    const auto* ammoEntry = rt.GetEntityReplacements().Find("ammo_9mmclip");
    asIScriptObject* playerProxy = rt.GetEntityProxy(rt.MakeEntityHandle(2), true);
    asIScriptObject* playerProxy2 = rt.GetEntityProxy(rt.MakeEntityHandle(2), true);
    Require(playerProxy != nullptr && playerProxy == playerProxy2, "player proxy cache hit");
    playerProxy2->Release();
    bool added = false;
    callObj(
        ammoEntry, ammoObj, EntityVirtualSlot::AddAmmo,
        [playerProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, playerProxy); },
        [&added](asIScriptContext& ctx) { added = ctx.GetReturnByte() != 0; });
    Require(added && host.ents[2].ammo[1] == 17 && host.giveAmmoCount == 1, "glock ammo pickup parity");
    ammoObj->Release();

    // Exercise 1:1 item_healthkit.as
    EntityHandle kitH = rt.MakeEntityHandle(3);
    asIScriptObject* kitObj = rt.CreateReplacedEntityInstance("item_healthkit", kitH);
    const auto* kitEntry = rt.GetEntityReplacements().Find("item_healthkit");
    host.ents[2].v.deadFlag = 2;
    bool touched = true;
    callObj(
        kitEntry, kitObj, EntityVirtualSlot::MyTouch,
        [playerProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, playerProxy); },
        [&touched](asIScriptContext& ctx) { touched = ctx.GetReturnByte() != 0; });
    Require(!touched && host.takeHealthCount == 0, "healthkit rejects dead player");

    host.ents[2].v.deadFlag = 0;
    host.multiplayer = false;
    callObj(
        kitEntry, kitObj, EntityVirtualSlot::MyTouch,
        [playerProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, playerProxy); },
        [&touched](asIScriptContext& ctx) { touched = ctx.GetReturnByte() != 0; });
    Require(touched && std::fabs(host.ents[2].v.health - 75.0f) < 1e-4f && host.sentMsgs.size() == 1 &&
                host.sentMsgs[0].msgType == 77 && host.sentMsgs[0].strings.size() == 1 &&
                host.sentMsgs[0].strings[0] == "item_healthkit" && host.lastEmitSound == "items/smallmedkit1.wav" &&
                host.removeCount == 1,
            "healthkit SP pickup parity");

    kitObj->Release();
    host.ents[3].live = true;
    host.ents[3].freeFlag = 0;
    host.ents[3].serial = 2;
    host.multiplayer = true;
    EntityHandle kitH2 = rt.MakeEntityHandle(3);
    asIScriptObject* kitObj2 = rt.CreateReplacedEntityInstance("item_healthkit", kitH2);
    Require(kitObj2 != nullptr, "respawn item_healthkit");
    callObj(
        kitEntry, kitObj2, EntityVirtualSlot::MyTouch,
        [playerProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, playerProxy); },
        [&touched](asIScriptContext& ctx) { touched = ctx.GetReturnByte() != 0; });
    Require(touched && host.respawnCount == 1 && std::fabs(host.ents[2].v.health - 90.0f) < 1e-4f,
            "healthkit MP respawn parity");
    kitObj2->Release();
    playerProxy->Release();

    // Test MESSAGE_BEGIN nested rejection + exception MessageAbort recovery
    auto findMod = [&](const char* needle) -> asIScriptModule* {
        asIScriptEngine& eng = rt.GetEngine().Ref();
        for (asUINT i = 0; i < eng.GetModuleCount(); ++i) {
            asIScriptModule* m = eng.GetModuleByIndex(i);
            if (m != nullptr && m->GetName() != nullptr && std::strstr(m->GetName(), needle) != nullptr) {
                return m;
            }
        }
        return nullptr;
    };
    asIScriptModule* famMod = findMod("stage8_families");
    Require(famMod != nullptr, "stage8_families module");
    asIScriptFunction* faultFn = famMod->GetFunctionByName("TestNetMsgAbort");
    asIScriptFunction* cleanFn = famMod->GetFunctionByName("TestNetMsgClean");
    const std::size_t msgsBeforeFault = host.sentMsgs.size();
    auto faultRes = rt.GetContextPool().ExecuteFunction(*faultFn, 0, false);
    Require(faultRes.status == ExecutionStatus::Exception, "expected exception in TestNetMsgAbort");
    Require(host.msgAbortCount == 1 && !rt.GetContextPool().IsScriptMessageOpen(), "MessageAbort recovered");
    auto cleanRes = rt.GetContextPool().ExecuteFunction(*cleanFn, 0, false);
    Require(cleanRes.status == ExecutionStatus::Ok && host.sentMsgs.size() == msgsBeforeFault + 1 &&
                host.sentMsgs.back().strings[0] == "clean_ok",
            "MESSAGE_BEGIN usable after abort");

    asIScriptFunction* unclosedFn = famMod->GetFunctionByName("TestNetMsgUnclosed");
    Require(unclosedFn != nullptr, "TestNetMsgUnclosed fn");
    auto unclosedRes = rt.GetContextPool().ExecuteFunction(*unclosedFn, 0, false);
    Require(unclosedRes.status == ExecutionStatus::Ok && host.msgAbortCount == 2 &&
                !rt.GetContextPool().IsScriptMessageOpen(),
            "unclosed MESSAGE_BEGIN auto-closed on normal return");
    auto cleanRes2 = rt.GetContextPool().ExecuteFunction(*cleanFn, 0, false);
    Require(cleanRes2.status == ExecutionStatus::Ok && host.sentMsgs.size() == msgsBeforeFault + 2,
            "MESSAGE_BEGIN usable after unclosed auto-close");

    // Proxy invalidation across serial change
    asIScriptObject* pOld = rt.GetEntityProxy(rt.MakeEntityHandle(2), true);
    host.ents[2].serial = 2;
    rt.OnEntityFreed(2);
    asIScriptObject* pNew = rt.GetEntityProxy(rt.MakeEntityHandle(2), true);
    Require(pOld != nullptr && pNew != nullptr && pOld != pNew, "proxy cache invalidated on serial change");
    pOld->Release();
    pNew->Release();

    const int rem = rt.Shutdown();
    Require(rem == 0, "parity Shutdown remaining_refs=" + std::to_string(rem));
    std::error_code ec;
    std::filesystem::remove_all(gameDir, ec);
    std::cout << "[stage8] PASS: 7+1 entity families, glock/healthkit 1:1, MESSAGE_BEGIN abort, proxy expiry\n";
}

void RunJit008AndBench(const std::filesystem::path& genDir) {
    const auto gameDir = MakeTempGameDir("bench");
    const std::string benchAs = R"(#include "hl_generated_extern.as"

float BenchTick(entvars_t@ pev, int iters) {
    float acc = 0.0f;
    for (int i = 0; i < iters; ++i) {
        Vector orig = pev.origin;
        Vector vel = pev.velocity;
        Vector ang = pev.angles;
        Vector next = orig + vel * 0.01f;
        float len = vel.Length();
        float ys = len + fabsf(ang.y);
        pev.origin = next;
        pev.yaw_speed = ys;
        acc += ys;
    }
    return acc;
}

float TestIntrinsics(entvars_t@ pev) {
    Vector a(1.0f, 2.0f, 3.0f);
    Vector b(4.0f, 5.0f, 6.0f);
    Vector c = (a + b) - (b * 0.5f);
    Vector d = -c;
    float dp = DotProduct(a, b) + a.DotProduct(b);
    float l2 = a.Length2D();
    Vector n = Vector(3.0f, 4.0f, 0.0f).Normalize();
    float m = sqrtf(16.0f) + fabsf(-3.5f) + sinf(0.0f) + cosf(0.0f) + atan2f(0.0f, 1.0f);
    pev.health = 77.5f;
    pev.flags = 123;
    pev.origin = Vector(9.0f, 8.0f, 7.0f);
    float h = pev.health;
    int fl = pev.flags;
    Vector o = pev.origin;
    bool eq = (a == a) && !(a == b);
    return d.x + dp + l2 + n.x + n.y + m + h + float(fl) + o.x + o.z + (eq ? 1.0f : 0.0f);
}

float ReadHealth(entvars_t@ pev) { return pev.health; }
void WriteHealth(entvars_t@ pev, float v) { pev.health = v; }
Vector ReadOrigin(entvars_t@ pev) { return pev.origin; }
)";
    WriteFile(gameDir / "scripts" / "plugins" / "stage8_bench.as", benchAs);

    constexpr int kIters = 20000;
    float refResult = 0.0f;
    double modeNs[3]{};

    MockRawEntVars cppInlV{};
    cppInlV.velocity = {3.0f, 4.0f, 0.0f};
    cppInlV.angles = {0.0f, -12.5f, 0.0f};
    auto t0 = std::chrono::steady_clock::now();
    volatile float sinkInl = BenchCppInlined(cppInlV, kIters);
    auto t1 = std::chrono::steady_clock::now();
    (void)sinkInl;
    const double cppInlNs = std::chrono::duration<double, std::nano>(t1 - t0).count() / kIters;

    VirtualEntity virtEnt;
    MockRawEntVars cppVirtV{};
    cppVirtV.velocity = {3.0f, 4.0f, 0.0f};
    cppVirtV.angles = {0.0f, -12.5f, 0.0f};
    t0 = std::chrono::steady_clock::now();
    volatile float sinkVirt = BenchCppVirtual(&virtEnt, cppVirtV, kIters);
    t1 = std::chrono::steady_clock::now();
    (void)sinkVirt;
    const double cppVirtNs = std::chrono::duration<double, std::nano>(t1 - t0).count() / kIters;

    for (int mode = 0; mode <= 2; ++mode) {
        Stage8Host host;
        host.gameDir = gameDir.string();
        host.genDir = genDir.string();
        host.jitMode = mode;
        host.budgetMs = 5000;
        host.budgetSteps = 10000000;
        host.ents[5].v.velocity = {3.0f, 4.0f, 0.0f};
        host.ents[5].v.angles = {0.0f, -12.5f, 0.0f};

        ScriptRuntime rt;
        rt.AttachHost(host);
        std::string err;
        Require(rt.EnsureInitialized(err), "bench init mode=" + std::to_string(mode) + ": " + err);
        rt.OnWorldSpawnBegin();
        Require(rt.LoadPlugin("plugins/stage8_bench.as", err), "bench load: " + err);
        asIScriptModule* mod = nullptr;
        {
            asIScriptEngine& eng = rt.GetEngine().Ref();
            for (asUINT i = 0; i < eng.GetModuleCount(); ++i) {
                asIScriptModule* m = eng.GetModuleByIndex(i);
                if (m != nullptr && m->GetName() != nullptr && std::strstr(m->GetName(), "stage8_bench") != nullptr) {
                    mod = m;
                    break;
                }
            }
        }
        Require(mod != nullptr, "bench mod");

        if (mode >= 1) {
            if (const char* expDir = std::getenv("HL_STAGE8_EXPORT_AOT_DIR"); expDir != nullptr && *expDir != '\0') {
                std::filesystem::create_directories(expDir);
                const std::string base =
                    (std::filesystem::path(expDir) / ("stage8_bench_m" + std::to_string(mode))).string();
                std::string expErr;
                Require(rt.GetJitManager().ExportModuleC(*mod, base, expErr), "ExportModuleC: " + expErr);
                std::cout << "[stage8][aot] exported " << base << ".c\n";
            }
            if (const char* aotDir = std::getenv("HL_STAGE8_AOT_DIR"); aotDir != nullptr && *aotDir != '\0') {
                const std::string base =
                    (std::filesystem::path(aotDir) / ("stage8_bench_m" + std::to_string(mode))).string();
                std::string aotDiag;
                const std::size_t loaded = rt.GetJitManager().TryLoadAot(*mod, base, aotDiag);
                std::cout << "[stage8][aot] mode=" << mode << " loaded=" << loaded << " diag=" << aotDiag << "\n";
            }
        }

        asIScriptFunction* testFn = mod->GetFunctionByName("TestIntrinsics");
        asIScriptFunction* tickFn = mod->GetFunctionByName("BenchTick");
        asIScriptFunction* readHFn = mod->GetFunctionByName("ReadHealth");
        asIScriptFunction* writeHFn = mod->GetFunctionByName("WriteHealth");
        asIScriptFunction* readOFn = mod->GetFunctionByName("ReadOrigin");

        EntityHandle h = rt.MakeEntityHandle(5);
        ScriptEntVars* ev = new ScriptEntVars(&rt, h);
        float testOut = 0.0f;
        auto res = rt.GetContextPool().ExecuteFunction(
            *testFn, 0, false, [ev](asIScriptContext& ctx) { ctx.SetArgObject(0, ev); },
            [&testOut](asIScriptContext& ctx) { testOut = ctx.GetReturnFloat(); });
        Require(res.status == ExecutionStatus::Ok,
                "TestIntrinsics failed mode=" + std::to_string(mode) + ": " + res.diagnostic);
        if (mode == 0) {
            refResult = testOut;
        } else {
            Require(std::fabs(testOut - refResult) < 1e-3f, "JIT-008 numerical mismatch mode=" + std::to_string(mode) +
                                                                " got=" + std::to_string(testOut) +
                                                                " ref=" + std::to_string(refResult));
        }

        // Mode 1 inline UAF & load-guard checks
        if (mode == 1) {
            host.ents[5].v.health = 55.0f;
            host.ents[5].freeFlag = 1;
            float staleH = -1.0f;
            Vec3Value staleO{1.0f, 1.0f, 1.0f};
            rt.GetContextPool().ExecuteFunction(
                *readHFn, 0, false, [ev](asIScriptContext& ctx) { ctx.SetArgObject(0, ev); },
                [&staleH](asIScriptContext& ctx) { staleH = ctx.GetReturnFloat(); });
            rt.GetContextPool().ExecuteFunction(
                *readOFn, 0, false, [ev](asIScriptContext& ctx) { ctx.SetArgObject(0, ev); },
                [&staleO](asIScriptContext& ctx) {
                    if (auto* p = static_cast<Vec3Value*>(ctx.GetReturnObject()))
                        staleO = *p;
                });
            rt.GetContextPool().ExecuteFunction(*writeHFn, 0, false, [ev](asIScriptContext& ctx) {
                ctx.SetArgObject(0, ev);
                ctx.SetArgFloat(1, 999.0f);
            });
            Require(staleH == 0.0f && staleO.x == 0.0f && host.ents[5].v.health == 55.0f,
                    "Mode 1 inline UAF guard failed");
            host.ents[5].freeFlag = 0;

            rt.GetContextPool().ExecuteFunction(*writeHFn, 0, true, [ev](asIScriptContext& ctx) {
                ctx.SetArgObject(0, ev);
                ctx.SetArgFloat(1, 888.0f);
            });
            Require(host.ents[5].v.health == 55.0f, "Mode 1 inline load guard failed");
        }

        // Warmup for lazy JIT compilation
        float warmOut = 0.0f;
        rt.GetContextPool().ExecuteFunction(
            *tickFn, 0, false,
            [ev](asIScriptContext& ctx) {
                ctx.SetArgObject(0, ev);
                ctx.SetArgDWord(1, 500);
            },
            [&warmOut](asIScriptContext& ctx) { warmOut = ctx.GetReturnFloat(); });

        host.ents[5].v.origin = {};
        float benchOut = 0.0f;
        auto bt0 = std::chrono::steady_clock::now();
        res = rt.GetContextPool().ExecuteFunction(
            *tickFn, 0, false,
            [ev](asIScriptContext& ctx) {
                ctx.SetArgObject(0, ev);
                ctx.SetArgDWord(1, kIters);
            },
            [&benchOut](asIScriptContext& ctx) { benchOut = ctx.GetReturnFloat(); });
        auto bt1 = std::chrono::steady_clock::now();
        Require(res.status == ExecutionStatus::Ok, "BenchTick failed mode=" + std::to_string(mode));
        modeNs[mode] = std::chrono::duration<double, std::nano>(bt1 - bt0).count() / kIters;

        ev->Release();
        const int rem = rt.Shutdown();
        Require(rem == 0, "bench Shutdown remaining_refs=" + std::to_string(rem));
    }

    std::error_code ec;
    std::filesystem::remove_all(gameDir, ec);

    std::cout << std::fixed << std::setprecision(2) << "[stage8][bench] backend=" << ScriptJitManager::BackendName()
              << " cpp_inlined=" << cppInlNs << "ns"
              << " cpp_virtual_hl1=" << cppVirtNs << "ns"
              << " as_vm=" << modeNs[0] << "ns"
              << " as_jit_safefast=" << modeNs[1] << "ns"
              << " as_jit_maxperf=" << modeNs[2] << "ns"
              << " speedup_m1_vs_vm=" << (modeNs[0] / std::max(0.001, modeNs[1])) << "x"
              << " speedup_m2_vs_vm=" << (modeNs[0] / std::max(0.001, modeNs[2])) << "x"
              << " ratio_m2_vs_cpp_virt=" << (modeNs[2] / std::max(0.001, cppVirtNs)) << "x\n";
}

} // namespace hl::scripting::tests::stage8_bench
using namespace hl::scripting::tests::stage8_bench;

int main(int argc, char** argv) {
    Require(argc >= 3, "Usage: stage8_universal_api_bench <gen_scripts_dir> <mod_scripts_dir>");
    const std::filesystem::path genDir = argv[1];
    const std::filesystem::path modScriptsDir = argv[2];
    TestParityAndSafety(genDir, modScriptsDir);
    RunJit008AndBench(genDir);
    return 0;
}
