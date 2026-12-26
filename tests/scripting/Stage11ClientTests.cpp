#include "scripting/client/ClientMsgReader.h"
#include "scripting/client/ClientScriptRuntime.h"
#include "scripting/client/IClientHost.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace hl::scripting::tests::stage11_client {

using namespace hl::scripting;
using namespace hl::scripting::client;

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage11] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

class Stage11MockHost final : public IClientHost {
public:
    std::string gameDir;
    int jitMode = 1;
    int sprSetCalls = 0;
    int sprDrawAddCalls = 0;
    int hudDrawNumCalls = 0;
    int lastHudNum = -1;
    int efxMuzzleCalls = 0;
    int efxBulletCalls = 0;
    int efxDlightCalls = 0;
    int evPlaySoundCalls = 0;
    int evWeaponAnimSeq = -1;
    int evMuzzleCalls = 0;
    int evPunchCalls = 0;
    int evBrassCalls = 0;
    int triBeginCalls = 0;
    int triEndCalls = 0;
    int pmPushCalls = 0;
    int pmPopCalls = 0;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;

    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string& m) noexcept override {
        try {
            warnings.push_back(m);
        } catch (...) {
        }
    }
    void LogError(const std::string& m) noexcept override {
        try {
            errors.push_back(m);
        } catch (...) {
        }
    }
    std::string GetGameDir() const override {
        return gameDir;
    }
    std::string GetMapName() const override {
        return "c1a3a";
    }
    float GetTime() const noexcept override {
        return 10.0f;
    }
    int GetScreenWidth() const noexcept override {
        return 1280;
    }
    int GetScreenHeight() const noexcept override {
        return 720;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetJitMode() const noexcept override {
        return jitMode;
    }
    int GetBudgetMs() const noexcept override {
        return 100;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 10000000ULL;
    }
    float GetCvarFloat(const std::string&) const noexcept override {
        return 90.0f;
    }
    std::string GetCvarString(const std::string&) const override {
        return "hl1";
    }
    void ConsolePrint(const std::string&) noexcept override {}
    void PlaySound(const std::string&, float) noexcept override {}
    void DrawString(int, int, const std::string&, int, int, int) noexcept override {}
    void FillRGBA(int, int, int, int, int, int, int, int) noexcept override {}

    int SprLoad(const std::string&) noexcept override {
        return 7;
    }
    int SprFrames(int) noexcept override {
        return 4;
    }
    int SprHeight(int, int) noexcept override {
        return 32;
    }
    int SprWidth(int, int) noexcept override {
        return 32;
    }
    void SprSet(int, int, int, int) noexcept override {
        ++sprSetCalls;
    }
    void SprDrawAdditive(int, int, int, const ClientRect*) noexcept override {
        ++sprDrawAddCalls;
    }
    int HudGetSpriteIndex(const std::string& n) const noexcept override {
        if (n == "cross")
            return 5;
        if (n == "dmg_bio")
            return 9;
        return -1;
    }
    int HudGetSprite(int idx) const noexcept override {
        return idx == 5 ? 12 : 0;
    }
    bool HudGetSpriteRect(int idx, ClientRect& outRc) const noexcept override {
        if (idx != 5)
            return false;
        outRc = {0, 24, 0, 24};
        return true;
    }
    int HudDrawNumber(int, int, int, int num, int, int, int) noexcept override {
        ++hudDrawNumCalls;
        lastHudNum = num;
        return 1;
    }
    void EfxMuzzleFlash(const Vec3Value&, int) noexcept override {
        ++efxMuzzleCalls;
    }
    void EfxBulletImpactParticles(const Vec3Value&) noexcept override {
        ++efxBulletCalls;
    }
    void EfxAllocDlight(int, const Vec3Value&, float, int, int, int, float, float) noexcept override {
        ++efxDlightCalls;
    }
    void EvPlaySound(int, const Vec3Value&, int, const std::string&, float, float, int, int) noexcept override {
        ++evPlaySoundCalls;
    }
    int EvFindModelIndex(const std::string&) const noexcept override {
        return 42;
    }
    int EvIsLocal(int idx) const noexcept override {
        return idx == 1 ? 1 : 0;
    }
    Vec3Value EvLocalPlayerViewheight() const noexcept override {
        return {0.0f, 0.0f, 17.0f};
    }
    void EvWeaponAnimation(int seq, int) noexcept override {
        evWeaponAnimSeq = seq;
    }
    void EvPushPMStates() noexcept override {
        ++pmPushCalls;
    }
    void EvPopPMStates() noexcept override {
        ++pmPopCalls;
    }
    void EvPlayerTrace(const Vec3Value& s, const Vec3Value& e, int, int, ClientPmTrace& out) noexcept override {
        out = ClientPmTrace{};
        out.fraction = 0.5f;
        out.endpos = {(s.x + e.x) * 0.5f, (s.y + e.y) * 0.5f, (s.z + e.z) * 0.5f};
        out.ent = 0;
    }
    void EvMuzzleFlash() noexcept override {
        ++evMuzzleCalls;
    }
    void EvPunchAxis(int, float) noexcept override {
        ++evPunchCalls;
    }
    void EvEjectBrass(const Vec3Value&, const Vec3Value&, float, int, int) noexcept override {
        ++evBrassCalls;
    }
    void TriBegin(int) noexcept override {
        ++triBeginCalls;
    }
    void TriEnd() noexcept override {
        ++triEndCalls;
    }
    int TriWorldToScreen(const Vec3Value& world, Vec3Value& outScreen) noexcept override {
        outScreen = {world.x * 0.5f, world.y * 0.5f, 0.0f};
        return 0;
    }
    float RandomFloat(float lo, float hi) noexcept override {
        return (lo + hi) * 0.5f;
    }
    int RandomLong(int lo, int hi) noexcept override {
        return (lo + hi) / 2;
    }
};

std::filesystem::path MakeTempGameDir(const std::string& tag) {
    const auto p = std::filesystem::temp_directory_path() / ("hl_stage11_" + tag);
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p / "scripts" / "client" / "maps");
    return p;
}

void WriteFile(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << text;
}

void TestMsgReaderBounds() {
    std::uint8_t buf[25];
    buf[0] = static_cast<std::uint8_t>(static_cast<std::int8_t>(-42));
    buf[1] = 200;
    const std::int16_t s = -300;
    std::memcpy(buf + 2, &s, 2);
    const std::int16_t w = -1234;
    std::memcpy(buf + 4, &w, 2);
    const std::int32_t l = 0x12345678;
    std::memcpy(buf + 6, &l, 4);
    const float fv = 3.5f;
    std::memcpy(buf + 10, &fv, 4);
    buf[14] = 'o';
    buf[15] = 'k';
    buf[16] = 0;
    const std::int16_t coordRaw = 80; // 10.0f
    std::memcpy(buf + 17, &coordRaw, 2);
    buf[19] = 64;                     // 90 deg
    const std::int16_t hrRaw = 16384; // 90 deg
    std::memcpy(buf + 20, &hrRaw, 2);
    buf[22] = 'a';
    buf[23] = 0xFF; // terminates matching parsemsg.cpp
    buf[24] = 'b';

    ClientMsgReader r;
    r.BeginRead(nullptr, 4);
    Require(r.ReadOk() == 0, "BeginRead(nullptr, 4) must fail closed");
    r.BeginRead(buf, -1);
    Require(r.ReadOk() == 0, "BeginRead(buf, -1) must fail closed");

    r.BeginRead(buf, sizeof(buf));
    Require(r.ReadChar() == -42, "ReadChar");
    Require(r.ReadByte() == 200, "ReadByte");
    Require(r.ReadShort() == -300, "ReadShort");
    Require(r.ReadWord() == -1234, "ReadWord signed");
    Require(r.ReadLong() == 0x12345678, "ReadLong");
    Require(std::fabs(r.ReadFloat() - 3.5f) < 1e-5f, "ReadFloat");
    Require(r.ReadString() == "ok", "ReadString");
    Require(std::fabs(r.ReadCoord() - 10.0f) < 1e-4f, "ReadCoord");
    Require(std::fabs(r.ReadAngle() - 90.0f) < 0.01f, "ReadAngle");
    Require(std::fabs(r.ReadHiResAngle() - 90.0f) < 0.01f, "ReadHiResAngle");
    Require(r.ReadString() == "a", "ReadString terminates on 0xFF");
    Require(r.ReadByte() == 'b', "byte after 0xFF remains readable");
    Require(r.ReadOk() == 1, "ReadOk before overrun");
    (void)r.ReadByte();
    Require(r.ReadOk() == 0, "ReadOk must fail closed on overrun");
}

void RunModeTest(const std::filesystem::path& modClientDir, int mode) {
    const auto gameDir = MakeTempGameDir("m" + std::to_string(mode));
    const auto clDir = gameDir / "scripts" / "client";

    std::filesystem::copy_file(modClientDir / "hud_health_1to1.as", clDir / "hud_health_1to1.as");
    std::filesystem::copy_file(modClientDir / "ev_glock_1to1.as", clDir / "ev_glock_1to1.as");

    WriteFile(clDir / "client_hooks.as", R"(
ref_params_t@ g_savedRp = null;
usercmd_t@ g_savedUc = null;
cl_entity_t@ g_savedEnt = null;

[Hook("CalcRefdef")]
void OnCalcRefdef(ref_params_t@ rp) {
    @g_savedRp = rp;
    rp.vieworg = rp.vieworg + Vector(1.0f, 2.0f, 3.0f);
    rp.viewsize = 110.0f;
}

[Hook("CreateMove")]
void OnCreateMove(float ft, usercmd_t@ cmd, int active) {
    @g_savedUc = cmd;
    cmd.forwardmove = 250.0f;
    cmd.buttons |= IN_ATTACK;
}

[Hook("AddEntity")]
int OnAddEntity(int type, cl_entity_t@ ent, const string &in model) {
    @g_savedEnt = ent;
    ent.renderamt = 128;
    return model == "hide_me.mdl" ? 0 : 1;
}

[Hook("KeyEvent")]
int OnKeyEvent(int down, int keynum, const string &in binding) {
    return binding == "consume_key" ? 0 : 1;
}

[Command("check_guards")]
void CmdCheckGuards() {
    gEngfuncs.pTriAPI.Begin(TRI_TRIANGLES);
    gEngfuncs.pTriAPI.Color4f(1.0f, 0.0f, 0.0f, 1.0f);
    gEngfuncs.pTriAPI.Vertex3f(0.0f, 0.0f, 0.0f);
    gEngfuncs.pEventAPI.EV_PushPMStates();
    // Intentionally leave both open to test RAII auto-cleanup.
}

[Command("check_cached_handles")]
void CmdCheckCachedHandles() {
    if ((@g_savedRp != null && g_savedRp.IsValid()) ||
        (@g_savedUc != null && g_savedUc.IsValid()) ||
        (@g_savedEnt != null && g_savedEnt.IsValid())) {
        Log::Error("STALE_HANDLE_VALID");
    }
}

[Command("check_math")]
void CmdCheckMath() {
    Vector f, r, u;
    AngleVectors(Vector(0.0f, 90.0f, 0.0f), f, r, u);
    if (fabs(f.y - 1.0f) > 0.01f || fabs(f.x) > 0.01f) {
        Log::Error("ANGLEVECTORS_BAD");
    }
    Vector scr;
    gEngfuncs.pTriAPI.WorldToScreen(Vector(4.0f, 6.0f, 0.0f), scr);
    if (fabs(scr.x - 2.0f) > 0.01f || fabs(scr.y - 3.0f) > 0.01f) {
        Log::Error("W2S_BAD");
    }
    if (gHUD.m_scrinfo.iWidth != 1280 || gHUD.m_scrinfo.iHeight != 720 ||
        ScreenWidth != 1280 || ScreenHeight != 720) {
        Log::Error("HUD_SCRINFO_BAD");
    }
    SCREENINFO si;
    if (gEngfuncs.pfnGetScreenInfo(si) == 0 || si.iWidth != 1280 || si.iHeight != 720) {
        Log::Error("ENG_SCRINFO_BAD");
    }
    if (fabs(gEngfuncs.GetClientTime() - 10.0f) > 0.01f) {
        Log::Error("ENG_TIME_BAD");
    }
    wrect_t rc = gHUD.GetSpriteRect(gHUD.GetSpriteIndex("cross"));
    if (rc.right != 24 || rc.bottom != 24) {
        Log::Error("HUD_SPRRECT_BAD");
    }
    int ur = 0, ug = 0, ub = 0;
    UnpackRGB(ur, ug, ub, RGB_YELLOWISH);
    if (ur != 255 || ug != 160 || ub != 0) {
        Log::Error("UNPACK_RGB_BAD");
    }
}
)");

    WriteFile(clDir / "plugins.json", R"({"plugins":["hud_health_1to1.as","ev_glock_1to1.as","client_hooks.as"]})");

    Stage11MockHost host;
    host.gameDir = gameDir.string();
    host.jitMode = mode;

    ClientScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Require(rt.EnsureInitialized(err), "EnsureInitialized mode=" + std::to_string(mode) + ": " + err);
    Require(rt.IsHudElementReplaced(HudElementId::Health), "Health HUD element must be replaced");
    Require(!rt.IsHudElementReplaced(HudElementId::Battery), "Battery HUD element must stay stock");

    rt.OnVidInit();

    std::uint8_t hpBuf[1] = {73};
    Require(rt.DispatchUserMessage("Health", hpBuf, sizeof(hpBuf)) == 1, "Health message consumed");
    std::uint8_t shortBuf[1] = {73};
    Require(rt.DispatchUserMessage("Damage", shortBuf, sizeof(shortBuf)) == 0, "Truncated Damage rejected");

    rt.OnRedraw(10.0f, 0);
    Require(host.hudDrawNumCalls >= 1 && host.lastHudNum == 73, "Scripted CHudHealth drew 73");
    Require(host.sprSetCalls >= 1 && host.sprDrawAddCalls >= 1, "SPR_Set/SPR_DrawAdditive called");

    ClientEventArgs ea{};
    ea.entindex = 1;
    ea.origin = {10.0f, 20.0f, 30.0f};
    ea.angles = {0.0f, 90.0f, 0.0f};
    ea.bparam1 = 0;
    Require(rt.DispatchEvent("events/glock1.sc", ea), "events/glock1.sc dispatched");
    Require(host.evMuzzleCalls == 1 && host.evPunchCalls == 1 && host.evBrassCalls == 1, "glock predicted FX");
    Require(host.evWeaponAnimSeq == 5 && host.evPlaySoundCalls == 1 && host.efxDlightCalls == 1,
            "glock anim/sound/dlight");
    Require(host.efxBulletCalls == 1, "glock trace bullet impact");
    Require(host.pmPushCalls == host.pmPopCalls, "glock balanced PM states");

    ClientRefParams rp{};
    rp.vieworg = {5.0f, 6.0f, 7.0f};
    rt.OnCalcRefdef(rp);
    Require(rp.vieworg.x == 6.0f && rp.vieworg.z == 10.0f && rp.viewsize == 110.0f, "CalcRefdef mutated ref_params");

    ClientUserCmd uc{};
    rt.OnCreateMove(0.016f, uc, 1);
    Require(uc.forwardmove == 250.0f && (uc.buttons & 1) != 0, "CreateMove mutated usercmd");

    ClientEntityView ev{};
    Require(rt.OnAddEntity(0, ev, "show_me.mdl") == 1 && ev.renderamt == 128, "AddEntity keep");
    Require(rt.OnAddEntity(0, ev, "hide_me.mdl") == 0, "AddEntity filter");
    Require(rt.OnKeyEvent(1, 32, "consume_key") == 0, "KeyEvent consume");
    Require(rt.OnKeyEvent(1, 32, "+jump") == 1, "KeyEvent passthrough");

    Require(rt.ExecuteCommand("check_cached_handles", err), "check_cached_handles: " + err);
    Require(rt.ExecuteCommand("check_math", err), "check_math: " + err);
    Require(host.errors.empty(), "Unexpected script errors");

    const int triBefore = host.triEndCalls;
    const int pmBefore = host.pmPopCalls;
    Require(rt.ExecuteCommand("check_guards", err), "check_guards: " + err);
    Require(host.triEndCalls == triBefore + 1, "Auto-closed dangling TriBegin");
    Require(host.pmPopCalls == pmBefore + 1, "Auto-popped dangling EV_PushPMStates");

    // Verify unbalanced End/Pop and nested TriBegin are ignored safely
    WriteFile(clDir / "unbalanced.as", R"(
[Command("check_unbalanced")]
void CmdUnbalanced() {
    gEngfuncs.pTriAPI.End();
    gEngfuncs.pEventAPI.EV_PopPMStates();
    gEngfuncs.pTriAPI.Begin(TRI_TRIANGLES);
    gEngfuncs.pTriAPI.Begin(TRI_LINES);
    gEngfuncs.pTriAPI.End();
    gEngfuncs.pTriAPI.End();
}
[HookMessage("OuterMsg")]
int OnOuterMsg(const string &in name, int size) {
    int a = READ_BYTE();
    if (a != 11) Log::Error("OUTER_BAD_A");
    return 1;
}
)");
    WriteFile(clDir / "plugins.json",
              R"({"plugins":["hud_health_1to1.as","ev_glock_1to1.as","client_hooks.as","unbalanced.as"]})");
    Require(rt.ReloadAll(err), "ReloadAll: " + err);
    const int tb0 = host.triBeginCalls;
    const int te0 = host.triEndCalls;
    const int pp0 = host.pmPopCalls;
    Require(rt.ExecuteCommand("check_unbalanced", err), "check_unbalanced: " + err);
    Require(host.triBeginCalls == tb0 + 1, "Nested TriBegin must be ignored");
    Require(host.triEndCalls == te0 + 1, "Unbalanced TriEnd must be ignored");
    Require(host.pmPopCalls == pp0, "Unbalanced EV_PopPMStates must be ignored");
    rt.OnHudReset();

    // Read-only property enforcement on engine-owned metadata
    asITypeInfo* rpType = rt.GetEngine().Ref().GetTypeInfoByName("ref_params_t");
    Require(rpType != nullptr && rpType->GetMethodByName("set_time") == nullptr, "ref_params_t::time must be RO");
    asITypeInfo* ceType = rt.GetEngine().Ref().GetTypeInfoByName("cl_entity_t");
    Require(ceType != nullptr && ceType->GetMethodByName("set_index") == nullptr, "cl_entity_t::index must be RO");
    Require(host.errors.empty(), "Unexpected script errors after reload/unbalanced checks");

    // Reject duplicate [ReplaceHud], unknown element, and wrong-signature Draw
    if (mode == 1) {
        WriteFile(clDir / "bad_dup.as", "[ReplaceHud(\"Health\")]\nclass DupHud { void Draw(float t) {} }\n");
        WriteFile(clDir / "plugins.json", R"({"plugins":["hud_health_1to1.as","bad_dup.as"]})");
        Require(rt.ReloadAll(err), "ReloadAll dup check");
        Require(rt.IsHudElementReplaced(HudElementId::Health), "Original Health HUD kept after dup reject");

        WriteFile(clDir / "bad_sig.as", "[ReplaceHud(\"Battery\")]\nclass BadSigHud { void Draw(int x) {} }\n");
        WriteFile(clDir / "plugins.json", R"({"plugins":["bad_sig.as"]})");
        Require(rt.ReloadAll(err), "ReloadAll bad_sig check");
        Require(!rt.IsHudElementReplaced(HudElementId::Battery), "Wrong-sig Draw must reject replacement");
    }

    const int rem = rt.Shutdown();
    Require(rem == 0, "Shutdown remaining_refs=" + std::to_string(rem));
    Require(!rt.IsHudElementReplaced(HudElementId::Health), "Health restored after shutdown");

    std::error_code ec;
    std::filesystem::remove_all(gameDir, ec);
}

#if defined(_MSC_VER)
#define HL_S11_NOINLINE __declspec(noinline)
#else
#define HL_S11_NOINLINE __attribute__((noinline))
#endif

HL_S11_NOINLINE float BenchTickCpp(float px, float py, float pz, float vx, float vy, float vz, int iters) {
    float acc = 0.0f;
    for (int i = 0; i < iters; ++i) {
        px += vx * 0.125f;
        py += vy * 0.125f;
        pz += vz * 0.125f;
        acc += px * vx + py * vy + pz * vz;
    }
    return acc;
}

void RunClientBench() {
    const std::string benchSrc = R"(
float g_px = 1.0f, g_py = 2.0f, g_pz = 3.0f;
float g_vx = 0.5f, g_vy = -0.25f, g_vz = 0.75f;
int g_iters = 64;
float g_sink = 0.0f;
void BenchTick() {
    Vector pos(g_px, g_py, g_pz);
    Vector vel(g_vx, g_vy, g_vz);
    float acc = 0.0f;
    for (int i = 0; i < g_iters; ++i) {
        pos = pos + vel * 0.125f;
        acc += pos.DotProduct(vel);
    }
    g_sink = acc;
}
)";
    const auto gameDir = MakeTempGameDir("bench");
    const auto scriptPath = gameDir / "scripts" / "client" / "bench_client.as";
    WriteFile(scriptPath, benchSrc);
    WriteFile(gameDir / "scripts" / "client" / "plugins.json", R"({"plugins":["bench_client.as"]})");

    const int iters = 2000;
    volatile float inPx = 1.0f, inPy = 2.0f, inPz = 3.0f;
    volatile float inVx = 0.5f, inVy = -0.25f, inVz = 0.75f;
    volatile int inIters = 64;
    volatile float cppVol = 0.0f;
    for (int w = 0; w < 50; ++w) {
        cppVol = BenchTickCpp(inPx, inPy, inPz, inVx, inVy, inVz, inIters);
    }
    const auto ct0 = std::chrono::steady_clock::now();
    for (int i = 0; i < iters; ++i) {
        cppVol = BenchTickCpp(inPx, inPy, inPz, inVx, inVy, inVz, inIters);
    }
    const auto cppNsTotal =
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - ct0).count();
    const double cppNs = static_cast<double>(cppNsTotal) / static_cast<double>(iters);
    const float cppSink = cppVol;

    auto measure = [&](int mode, float& outSink) -> double {
        Stage11MockHost host;
        host.gameDir = gameDir.string();
        host.jitMode = mode;
        ClientScriptRuntime rt;
        rt.AttachHost(host);
        std::string err;
        Require(rt.EnsureInitialized(err), "bench init mode=" + std::to_string(mode));
        asIScriptEngine& eng = rt.GetEngine().Ref();
        asIScriptModule* mod = nullptr;
        for (asUINT i = 0; i < eng.GetModuleCount(); ++i) {
            asIScriptModule* m = eng.GetModuleByIndex(i);
            if (m && std::strstr(m->GetName(), "bench_client"))
                mod = m;
        }
        Require(mod != nullptr, "bench mod missing");
        *static_cast<float*>(mod->GetAddressOfGlobalVar(mod->GetGlobalVarIndexByName("g_px"))) = inPx;
        *static_cast<float*>(mod->GetAddressOfGlobalVar(mod->GetGlobalVarIndexByName("g_py"))) = inPy;
        *static_cast<float*>(mod->GetAddressOfGlobalVar(mod->GetGlobalVarIndexByName("g_pz"))) = inPz;
        *static_cast<float*>(mod->GetAddressOfGlobalVar(mod->GetGlobalVarIndexByName("g_vx"))) = inVx;
        *static_cast<float*>(mod->GetAddressOfGlobalVar(mod->GetGlobalVarIndexByName("g_vy"))) = inVy;
        *static_cast<float*>(mod->GetAddressOfGlobalVar(mod->GetGlobalVarIndexByName("g_vz"))) = inVz;
        *static_cast<int*>(mod->GetAddressOfGlobalVar(mod->GetGlobalVarIndexByName("g_iters"))) = inIters;
        asIScriptFunction* fn = mod->GetFunctionByName("BenchTick");
        Require(fn != nullptr, "BenchTick missing");
        for (int w = 0; w < 50; ++w) {
            rt.GetContextPool().ExecuteVoidNoArgFast(*fn, nullptr, 1);
        }
        bool ok = true;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < iters; ++i) {
            ok = ok && (rt.GetContextPool().ExecuteVoidNoArgFast(*fn, nullptr, 1) == ExecutionStatus::Ok);
        }
        const auto ns =
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
        Require(ok, "BenchTick returned non-Ok status");
        const int sinkIdx = mod->GetGlobalVarIndexByName("g_sink");
        Require(sinkIdx >= 0, "g_sink missing");
        outSink = *static_cast<const float*>(mod->GetAddressOfGlobalVar(static_cast<asUINT>(sinkIdx)));
        if (mode >= 1) {
            std::cout << "[stage11][jit_post] mode=" << mode << " " << rt.GetJitManager().FormatStatus() << "\n";
        }
        Require(rt.Shutdown() == 0, "bench shutdown");
        return static_cast<double>(ns) / static_cast<double>(iters);
    };

    float sink0 = 0.0f, sink1 = 0.0f, sink2 = 0.0f;
    const double vmNs = measure(0, sink0);
    const double m1Ns = measure(1, sink1);
    const double m2Ns = measure(2, sink2);
    Require(std::fabs(sink0 - sink1) < 1e-3f && std::fabs(sink0 - sink2) < 1e-3f && std::fabs(sink0 - cppSink) < 1e-2f,
            "g_sink parity mismatch across cpp and modes 0/1/2");
    std::cout << "[stage11][bench] backend=" << ScriptJitManager::BackendName() << " cpp_native=" << cppNs
              << "ns as_vm=" << vmNs << "ns as_jit_safefast=" << m1Ns << "ns as_jit_maxperf=" << m2Ns
              << "ns m1_vs_vm=" << (vmNs / (m1Ns > 0.0 ? m1Ns : 1.0)) << "x"
              << " m2_vs_vm=" << (vmNs / (m2Ns > 0.0 ? m2Ns : 1.0)) << "x"
              << " m2_vs_cpp=" << (m2Ns / (cppNs > 0.0 ? cppNs : 1.0)) << "x\n";

    std::error_code ec;
    std::filesystem::remove_all(gameDir, ec);
}

void TestRejectGameRulesOnClient() {
    const std::filesystem::path gameDir = std::filesystem::temp_directory_path() / "hl_stage11_reject_gamerules_test";
    std::error_code ec;
    std::filesystem::remove_all(gameDir, ec);
    const std::filesystem::path cliDir = gameDir / "scripts" / "client";
    std::filesystem::create_directories(cliDir);
    WriteFile(cliDir / "plugins.json", "{\"plugins\":[\"bad_gamerules.as\"]}\n");
    WriteFile(cliDir / "bad_gamerules.as", "[GameRules]\n"
                                           "class CClientBadRules {}\n");
    Stage11MockHost host;
    host.gameDir = gameDir.string();
    host.jitMode = 0;
    ClientScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Require(rt.EnsureInitialized(err), "reject gamerules client init");
    bool sawReject = false;
    for (const std::string& e : host.errors) {
        if (e.find("Unsupported client class metadata") != std::string::npos ||
            e.find("bad_gamerules") != std::string::npos) {
            sawReject = true;
            break;
        }
    }
    Require(sawReject, "Client must reject [GameRules] metadata");
    Require(rt.Shutdown() == 0, "reject gamerules client shutdown");
    std::filesystem::remove_all(gameDir, ec);
}

void TestRejectLegacyClientShortcuts() {
    const std::filesystem::path gameDir = std::filesystem::temp_directory_path() / "hl_stage13_reject_shortcuts";
    std::error_code ec;
    std::filesystem::remove_all(gameDir, ec);
    const std::filesystem::path cliDir = gameDir / "scripts" / "client";
    std::filesystem::create_directories(cliDir);
    const std::string badSnippets[] = {
        std::string("void Bad() { gHUD") + "_DrawHudNumber(0, 0, 0, 1, 255, 255, 255); }\n",
        std::string("void Bad() { ") + "Client" + "::GetTime(); }\n",
        std::string("void Bad() { ") + "Hud" + "::FillRGBA(0, 0, 1, 1, 0, 0, 0, 0); }\n",
        std::string("void Bad() { ") + "pEfxAPI" + "::R_SparkShower(Vector()); }\n",
        std::string("void Bad() { ") + "pEventAPI" + "::EV_PushPMStates(); }\n",
        std::string("void Bad() { ") + "pTriAPI" + "::End(); }\n",
    };
    for (std::size_t i = 0; i < sizeof(badSnippets) / sizeof(badSnippets[0]); ++i) {
        const std::string name = "bad_" + std::to_string(i) + ".as";
        WriteFile(cliDir / name, badSnippets[i]);
        WriteFile(cliDir / "plugins.json", "{\"plugins\":[\"" + name + "\"]}\n");
        Stage11MockHost host;
        host.gameDir = gameDir.string();
        host.jitMode = 0;
        ClientScriptRuntime rt;
        rt.AttachHost(host);
        std::string err;
        Require(rt.EnsureInitialized(err), "reject shortcuts init " + std::to_string(i));
        Require(!host.errors.empty(), "Removed client shortcut must fail to compile: " + badSnippets[i]);
        Require(rt.Shutdown() == 0, "reject shortcuts shutdown");
    }
    std::filesystem::remove_all(gameDir, ec);
}

} // namespace hl::scripting::tests::stage11_client
using namespace hl::scripting::tests::stage11_client;

int main(int argc, char** argv) {
    Require(argc >= 2, "usage: stage11_client_tests <mod_client_scripts_dir>");
    const std::filesystem::path modClientDir = argv[1];

    TestMsgReaderBounds();
    TestRejectGameRulesOnClient();
    TestRejectLegacyClientShortcuts();
    for (int mode = 0; mode <= 2; ++mode) {
        RunModeTest(modClientDir, mode);
    }

    RunClientBench();

    std::cout << "[stage11] PASS: 1:1 client API, msg reader, SPR/Efx/Event/Tri, scoped proxies, [ReplaceHud], "
                 "hud_health_1to1, ev_glock_1to1\n";
    return 0;
}
