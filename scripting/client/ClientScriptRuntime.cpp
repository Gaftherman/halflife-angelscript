#include "scripting/client/ClientScriptRuntime.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <sstream>

#include <scriptbuilder/scriptbuilder.h>

#include "scripting/core/ScriptMathBindings.h"
#include "scripting/core/ScriptMetadata.h"

namespace hl::scripting::client {

inline constexpr asPWORD kClientRuntimeUserDataId = 0x434C4153u;

struct ClientScriptRuntime::GuardScope {
    ClientScriptRuntime& rt;
    int prevTri = 0;
    int prevTriFloor = 0;
    int prevPm = 0;
    int prevPmFloor = 0;
    explicit GuardScope(ClientScriptRuntime& r) noexcept
        : rt(r), prevTri(r.m_triInBegin), prevTriFloor(r.m_triFloor), prevPm(r.m_pmStatesDepth),
          prevPmFloor(r.m_pmFloor) {
        r.m_triFloor = r.m_triInBegin;
        r.m_pmFloor = r.m_pmStatesDepth;
    }
    ~GuardScope() noexcept {
        if (rt.m_triInBegin > rt.m_triFloor) {
            while (rt.m_triInBegin > rt.m_triFloor) {
                --rt.m_triInBegin;
                if (rt.m_host != nullptr) {
                    rt.m_host->TriEnd();
                }
            }
            if (rt.m_host != nullptr) {
                rt.m_host->LogWarning("[cl_as] Auto-closed dangling pTriAPI::Begin()");
            }
        }
        if (rt.m_pmStatesDepth > rt.m_pmFloor) {
            while (rt.m_pmStatesDepth > rt.m_pmFloor) {
                --rt.m_pmStatesDepth;
                if (rt.m_host != nullptr) {
                    rt.m_host->EvPopPMStates();
                }
            }
            if (rt.m_host != nullptr) {
                rt.m_host->LogWarning("[cl_as] Auto-popped dangling pEventAPI::EV_PushPMStates()");
            }
        }
        rt.m_triFloor = prevTriFloor;
        rt.m_pmFloor = prevPmFloor;
        if (rt.m_triInBegin > prevTri) {
            rt.m_triInBegin = prevTri;
        }
        if (rt.m_pmStatesDepth > prevPm) {
            rt.m_pmStatesDepth = prevPm;
        }
    }
};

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
void ClClientCmd(const std::string& cmd) {
    if (auto* r = ActiveClientRuntime())
        r->GetHost().ClientCmd(cmd);
}
void ClServerCmd(const std::string& cmd) {
    if (auto* r = ActiveClientRuntime())
        r->GetHost().ServerCmd(cmd);
}
void ClCenterPrint(const std::string& text) {
    if (auto* r = ActiveClientRuntime())
        r->GetHost().CenterPrint(text);
}
float ClRandomFloat(float lo, float hi) {
    auto* r = ActiveClientRuntime();
    return r ? r->GetHost().RandomFloat(lo, hi) : lo;
}
int ClRandomLong(int lo, int hi) {
    auto* r = ActiveClientRuntime();
    return r ? r->GetHost().RandomLong(lo, hi) : lo;
}
int ClGetLocalPlayerIndex() {
    auto* r = ActiveClientRuntime();
    return r ? r->GetHost().GetLocalPlayerIndex() : 0;
}

void HudDrawString(int x, int y, const std::string& text, int r, int g, int b) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().DrawString(x, y, text, r, g, b);
}
void HudFillRGBA(int x, int y, int w, int h, int r, int g, int b, int a) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().FillRGBA(x, y, w, h, r, g, b, a);
}

int ClSprLoad(const std::string& name) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().SprLoad(name) : 0;
}
int ClSprFrames(int h) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().SprFrames(h) : 0;
}
int ClSprHeight(int h, int f) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().SprHeight(h, f) : 0;
}
int ClSprWidth(int h, int f) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().SprWidth(h, f) : 0;
}
void ClSprSet(int h, int r, int g, int b) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprSet(h, r, g, b);
}
void ClSprDraw(int f, int x, int y) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprDraw(f, x, y, nullptr);
}
void ClSprDrawRect(int f, int x, int y, const ClientRect& rc) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprDraw(f, x, y, &rc);
}
void ClSprDrawHoles(int f, int x, int y) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprDrawHoles(f, x, y, nullptr);
}
void ClSprDrawHolesRect(int f, int x, int y, const ClientRect& rc) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprDrawHoles(f, x, y, &rc);
}
void ClSprDrawAdditive(int f, int x, int y) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprDrawAdditive(f, x, y, nullptr);
}
void ClSprDrawAdditiveRect(int f, int x, int y, const ClientRect& rc) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprDrawAdditive(f, x, y, &rc);
}
void ClSprEnableScissor(int x, int y, int w, int h) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprEnableScissor(x, y, w, h);
}
void ClSprDisableScissor() {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().SprDisableScissor();
}

int ClHudGetSpriteIndex(const std::string& name) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().HudGetSpriteIndex(name) : -1;
}
int ClHudGetSprite(int idx) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().HudGetSprite(idx) : 0;
}
bool ClHudGetSpriteRect(int idx, ClientRect& outRc) {
    auto* rt = ActiveClientRuntime();
    if (!rt) {
        outRc = {};
        return false;
    }
    return rt->GetHost().HudGetSpriteRect(idx, outRc);
}
int ClHudDrawHudNumber(int x, int y, int flags, int num, int r, int g, int b) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().HudDrawNumber(x, y, flags, num, r, g, b) : 0;
}

int ClReadChar() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadChar() : -1;
}
int ClReadByte() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadByte() : -1;
}
int ClReadShort() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadShort() : -1;
}
int ClReadWord() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadWord() : -1;
}
int ClReadLong() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadLong() : -1;
}
float ClReadFloat() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadFloat() : -1.0f;
}
float ClReadCoord() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadCoord() : 0.0f;
}
float ClReadAngle() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadAngle() : 0.0f;
}
float ClReadHiResAngle() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadHiResAngle() : 0.0f;
}
std::string ClReadString() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadString() : std::string();
}
int ClReadOk() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetMsgReader().ReadOk() : 0;
}

void EfxMuzzleFlash(const Vec3Value& pos, int type) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxMuzzleFlash(pos, type);
}
void EfxBulletImpactParticles(const Vec3Value& pos) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxBulletImpactParticles(pos);
}
void EfxSparkEffect(const Vec3Value& pos, int count, int vmin, int vmax) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxSparkEffect(pos, count, vmin, vmax);
}
void EfxSparkShower(const Vec3Value& pos) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxSparkShower(pos);
}
void EfxBloodSprite(const Vec3Value& org, int colorIdx, int m1, int m2, float size) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxBloodSprite(org, colorIdx, m1, m2, size);
}
void EfxExplosion(const Vec3Value& pos, int model, float scale, float fps, int flags) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxExplosion(pos, model, scale, fps, flags);
}
void EfxParticleBurst(const Vec3Value& pos, int size, int color, float life) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxParticleBurst(pos, size, color, life);
}
void EfxParticleLine(const Vec3Value& s, const Vec3Value& e, int r, int g, int b, float life) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxParticleLine(s, e, r, g, b, life);
}
void EfxRocketTrail(const Vec3Value& s, const Vec3Value& e, int type) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxRocketTrail(s, e, type);
}
void EfxBlobExplosion(const Vec3Value& org) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxBlobExplosion(org);
}
void EfxLavaSplash(const Vec3Value& org) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxLavaSplash(org);
}
void EfxRicochetSound(const Vec3Value& pos) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxRicochetSound(pos);
}
void EfxBeamPoints(const Vec3Value& start, const Vec3Value& end, int modelIdx, float life, float width, float amp,
                   float brightness, float speed, int startFrame, float fps, float r, float g, float b) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxBeamPoints(start, end, modelIdx, life, width, amp, brightness, speed, startFrame, fps, r, g,
                                    b);
}
void EfxAllocDlight(int key, const Vec3Value& org, float radius, int r, int g, int b, float die, float decay) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EfxAllocDlight(key, org, radius, r, g, b, die, decay);
}

void EvPlaySound(int ent, const Vec3Value& origin, int channel, const std::string& sample, float volume, float attn,
                 int flags, int pitch) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvPlaySound(ent, origin, channel, sample, volume, attn, flags, pitch);
}
void EvStopSound(int ent, int channel, const std::string& sample) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvStopSound(ent, channel, sample);
}
int EvFindModelIndex(const std::string& model) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().EvFindModelIndex(model) : 0;
}
int EvIsLocal(int playernum) {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().EvIsLocal(playernum) : 0;
}
int EvLocalPlayerDucking() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().EvLocalPlayerDucking() : 0;
}
Vec3Value EvLocalPlayerViewheight() {
    auto* rt = ActiveClientRuntime();
    return rt ? rt->GetHost().EvLocalPlayerViewheight() : Vec3Value{};
}
void EvWeaponAnimation(int seq, int body) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvWeaponAnimation(seq, body);
}
void EvSetUpPlayerPrediction(int dopred, int bIncludeLocal) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvSetUpPlayerPrediction(dopred, bIncludeLocal);
}
void EvPushPMStates() {
    if (auto* rt = ActiveClientRuntime()) {
        rt->NotifyPushPmStates();
        rt->GetHost().EvPushPMStates();
    }
}
void EvPopPMStates() {
    if (auto* rt = ActiveClientRuntime()) {
        if (rt->NotifyPopPmStates()) {
            rt->GetHost().EvPopPMStates();
        }
    }
}
void EvSetSolidPlayers(int playernum) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvSetSolidPlayers(playernum);
}
void EvSetTraceHull(int hull) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvSetTraceHull(hull);
}
void EvPlayerTrace(const Vec3Value& start, const Vec3Value& end, int traceFlags, int ignorePe, ClientPmTrace& outTr) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvPlayerTrace(start, end, traceFlags, ignorePe, outTr);
    else
        outTr = {};
}
void EvMuzzleFlash() {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvMuzzleFlash();
}
void EvPunchAxis(int axis, float punch) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvPunchAxis(axis, punch);
}
void EvEjectBrass(const Vec3Value& origin, const Vec3Value& velocity, float rotation, int model, int soundType) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().EvEjectBrass(origin, velocity, rotation, model, soundType);
}

void TriRenderMode(int mode) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().TriRenderMode(mode);
}
void TriBegin(int prim) {
    if (auto* rt = ActiveClientRuntime()) {
        if (rt->NotifyTriBegin()) {
            rt->GetHost().TriBegin(prim);
        }
    }
}
void TriEnd() {
    if (auto* rt = ActiveClientRuntime()) {
        if (rt->NotifyTriEnd()) {
            rt->GetHost().TriEnd();
        }
    }
}
void TriColor4f(float r, float g, float b, float a) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().TriColor4f(r, g, b, a);
}
void TriColor4ub(int r, int g, int b, int a) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().TriColor4ub(r, g, b, a);
}
void TriTexCoord2f(float u, float v) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().TriTexCoord2f(u, v);
}
void TriVertex3f(float x, float y, float z) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().TriVertex3f(x, y, z);
}
void TriBrightness(float b) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().TriBrightness(b);
}
void TriCullFace(int style) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().TriCullFace(style);
}
int TriWorldToScreen(const Vec3Value& world, Vec3Value& outScreen) {
    auto* rt = ActiveClientRuntime();
    if (!rt) {
        outScreen = {};
        return 1;
    }
    return rt->GetHost().TriWorldToScreen(world, outScreen);
}
void TriFog(const Vec3Value& color, float start, float end, int on) {
    if (auto* rt = ActiveClientRuntime())
        rt->GetHost().TriFog(color, start, end, on);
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

void ConstructRect(ClientRect* self) {
    new (self) ClientRect{};
}
void ConstructEventArgs(ClientEventArgs* self) {
    new (self) ClientEventArgs{};
}
void ConstructPmTrace(ClientPmTrace* self) {
    new (self) ClientPmTrace{};
}

#define RP_GET_VEC(name)                                                                                               \
    Vec3Value RpGet_##name(const ClientRefParamsProxy* p) {                                                            \
        return p && p->Ptr() ? p->Ptr()->name : Vec3Value{};                                                           \
    }
#define RP_SET_VEC(name)                                                                                               \
    void RpSet_##name(ClientRefParamsProxy* p, const Vec3Value& v) {                                                   \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }
#define RP_VEC(name)                                                                                                   \
    RP_GET_VEC(name)                                                                                                   \
    RP_SET_VEC(name)
#define RP_GET_F(name)                                                                                                 \
    float RpGet_##name(const ClientRefParamsProxy* p) {                                                                \
        return p && p->Ptr() ? p->Ptr()->name : 0.0f;                                                                  \
    }
#define RP_SET_F(name)                                                                                                 \
    void RpSet_##name(ClientRefParamsProxy* p, float v) {                                                              \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }
#define RP_F(name)                                                                                                     \
    RP_GET_F(name)                                                                                                     \
    RP_SET_F(name)
#define RP_GET_I(name)                                                                                                 \
    int RpGet_##name(const ClientRefParamsProxy* p) {                                                                  \
        return p && p->Ptr() ? p->Ptr()->name : 0;                                                                     \
    }
#define RP_SET_I(name)                                                                                                 \
    void RpSet_##name(ClientRefParamsProxy* p, int v) {                                                                \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }
#define RP_I(name)                                                                                                     \
    RP_GET_I(name)                                                                                                     \
    RP_SET_I(name)

RP_VEC(vieworg)
RP_VEC(viewangles)
RP_VEC(forward)
RP_VEC(right)
RP_VEC(up)
RP_F(frametime)
RP_F(time)
RP_I(intermission)
RP_I(paused)
RP_I(spectator)
RP_I(onground)
RP_I(waterlevel)
RP_VEC(simvel)
RP_VEC(simorg)
RP_VEC(viewheight)
RP_F(idealpitch)
RP_VEC(cl_viewangles)
RP_I(health)
RP_VEC(crosshairangle)
RP_F(viewsize)
RP_VEC(punchangle)
RP_I(maxclients)
RP_I(viewentity)
RP_I(playernum)
RP_I(max_entities)
RP_I(demoplayback)
RP_I(hardware)
RP_I(smoothing)
RP_I(nextView)
RP_I(onlyClientDraw)

#define UC_VEC(name)                                                                                                   \
    Vec3Value UcGet_##name(const ClientUserCmdProxy* p) {                                                              \
        return p && p->Ptr() ? p->Ptr()->name : Vec3Value{};                                                           \
    }                                                                                                                  \
    void UcSet_##name(ClientUserCmdProxy* p, const Vec3Value& v) {                                                     \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }
#define UC_F(name)                                                                                                     \
    float UcGet_##name(const ClientUserCmdProxy* p) {                                                                  \
        return p && p->Ptr() ? p->Ptr()->name : 0.0f;                                                                  \
    }                                                                                                                  \
    void UcSet_##name(ClientUserCmdProxy* p, float v) {                                                                \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }
#define UC_I(name)                                                                                                     \
    int UcGet_##name(const ClientUserCmdProxy* p) {                                                                    \
        return p && p->Ptr() ? p->Ptr()->name : 0;                                                                     \
    }                                                                                                                  \
    void UcSet_##name(ClientUserCmdProxy* p, int v) {                                                                  \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }

UC_I(lerp_msec)
UC_I(msec)
UC_VEC(viewangles)
UC_F(forwardmove)
UC_F(sidemove)
UC_F(upmove)
UC_I(lightlevel)
UC_I(buttons)
UC_I(impulse)
UC_I(weaponselect)
UC_I(impact_index)
UC_VEC(impact_position)

#define CE_VEC(name)                                                                                                   \
    Vec3Value CeGet_##name(const ClientEntityProxy* p) {                                                               \
        return p && p->Ptr() ? p->Ptr()->name : Vec3Value{};                                                           \
    }                                                                                                                  \
    void CeSet_##name(ClientEntityProxy* p, const Vec3Value& v) {                                                      \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }
#define CE_F(name)                                                                                                     \
    float CeGet_##name(const ClientEntityProxy* p) {                                                                   \
        return p && p->Ptr() ? p->Ptr()->name : 0.0f;                                                                  \
    }                                                                                                                  \
    void CeSet_##name(ClientEntityProxy* p, float v) {                                                                 \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }
#define CE_I(name)                                                                                                     \
    int CeGet_##name(const ClientEntityProxy* p) {                                                                     \
        return p && p->Ptr() ? p->Ptr()->name : 0;                                                                     \
    }                                                                                                                  \
    void CeSet_##name(ClientEntityProxy* p, int v) {                                                                   \
        if (p && p->Ptr())                                                                                             \
            p->Ptr()->name = v;                                                                                        \
    }

CE_I(index)
CE_I(player)
CE_VEC(origin)
CE_VEC(angles)
CE_I(modelindex)
CE_I(sequence)
CE_F(frame)
CE_I(rendermode)
CE_I(renderamt)
CE_I(renderfx)
CE_I(effects)
CE_I(solid)
CE_I(movetype)

bool RpIsValid(const ClientRefParamsProxy* p) {
    return p != nullptr && p->Ptr() != nullptr;
}
bool UcIsValid(const ClientUserCmdProxy* p) {
    return p != nullptr && p->Ptr() != nullptr;
}
bool CeIsValid(const ClientEntityProxy* p) {
    return p != nullptr && p->Ptr() != nullptr;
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
bool ClRegHookCalcRefdef(ClientHookType type, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (type == ClientHookType::CalcRefdef) {
        if (auto* rt = ActiveClientRuntime())
            ok = rt->RegisterHook(type, fn);
    }
    fn->Release();
    return ok;
}
bool ClRegHookCreateMove(ClientHookType type, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (type == ClientHookType::CreateMove) {
        if (auto* rt = ActiveClientRuntime())
            ok = rt->RegisterHook(type, fn);
    }
    fn->Release();
    return ok;
}
bool ClRegHookAddEntity(ClientHookType type, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (type == ClientHookType::AddEntity) {
        if (auto* rt = ActiveClientRuntime())
            ok = rt->RegisterHook(type, fn);
    }
    fn->Release();
    return ok;
}
bool ClRegHookKeyEvent(ClientHookType type, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (type == ClientHookType::KeyEvent) {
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
bool ClHookMessage(const std::string& name, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (auto* rt = ActiveClientRuntime())
        ok = rt->RegisterMessageHook(name, fn);
    fn->Release();
    return ok;
}
bool ClHookEvent(const std::string& name, asIScriptFunction* fn) {
    if (!fn)
        return false;
    bool ok = false;
    if (auto* rt = ActiveClientRuntime())
        ok = rt->RegisterEventHook(name, fn);
    fn->Release();
    return ok;
}

int RegisterClientConstants(asIScriptEngine& engine, std::string& outError) {
    struct ConstEntry {
        const char* name;
        int value;
    };
    static constexpr ConstEntry kConsts[] = {
        {"DHN_DRAWZERO", 1},
        {"DHN_2DIGITS", 2},
        {"DHN_3DIGITS", 4},
        {"MIN_ALPHA", 100},
        {"HUD_ACTIVE", 1},
        {"HUD_INTERMISSION", 2},
        {"FEVENT_ORIGIN", 1 << 0},
        {"FEVENT_ANGLES", 1 << 1},
        {"TE_BOUNCE_NONE", 0},
        {"TE_BOUNCE_SHELL", 1},
        {"TE_BOUNCE_SHOTSHELL", 2},
        {"CHAN_AUTO", 0},
        {"CHAN_WEAPON", 1},
        {"CHAN_VOICE", 2},
        {"CHAN_ITEM", 3},
        {"CHAN_BODY", 4},
        {"PITCH", 0},
        {"YAW", 1},
        {"ROLL", 2},
        {"TRI_FRONT", 0},
        {"TRI_NONE", 1},
        {"TRI_TRIANGLES", 0},
        {"TRI_TRIANGLE_FAN", 1},
        {"TRI_QUADS", 2},
        {"TRI_POLYGON", 3},
        {"TRI_LINES", 4},
        {"TRI_TRIANGLE_STRIP", 5},
        {"TRI_QUAD_STRIP", 6},
        {"kRenderNormal", 0},
        {"kRenderTransColor", 1},
        {"kRenderTransTexture", 2},
        {"kRenderGlow", 3},
        {"kRenderTransAlpha", 4},
        {"kRenderTransAdd", 5},
        {"IN_ATTACK", 1 << 0},
        {"IN_JUMP", 1 << 1},
        {"IN_DUCK", 1 << 2},
        {"IN_FORWARD", 1 << 3},
        {"IN_BACK", 1 << 4},
        {"IN_USE", 1 << 5},
        {"IN_CANCEL", 1 << 6},
        {"IN_LEFT", 1 << 7},
        {"IN_RIGHT", 1 << 8},
        {"IN_MOVELEFT", 1 << 9},
        {"IN_MOVERIGHT", 1 << 10},
        {"IN_ATTACK2", 1 << 11},
        {"IN_RUN", 1 << 12},
        {"IN_RELOAD", 1 << 13},
        {"IN_ALT1", 1 << 14},
        {"IN_SCORE", 1 << 15},
        {"ET_NORMAL", 0},
        {"ET_PLAYER", 1},
        {"ET_TEMPENTITY", 2},
        {"ET_BEAM", 3},
        {"ET_FRAGMENTED", 4},
    };
    static int s_vals[sizeof(kConsts) / sizeof(kConsts[0])];
    for (std::size_t i = 0; i < sizeof(kConsts) / sizeof(kConsts[0]); ++i) {
        s_vals[i] = kConsts[i].value;
        const std::string decl = std::string("const int ") + kConsts[i].name;
        const int rc = RcCheck(engine.RegisterGlobalProperty(decl.c_str(), &s_vals[i]), decl.c_str(), outError);
        if (rc < 0)
            return rc;
    }
    static const float s_attnNorm = 0.8f;
    static const float s_attnNone = 0.0f;
    int rc = RcCheck(engine.RegisterGlobalProperty("const float ATTN_NORM", const_cast<float*>(&s_attnNorm)),
                     "ATTN_NORM", outError);
    if (rc < 0)
        return rc;
    return RcCheck(engine.RegisterGlobalProperty("const float ATTN_NONE", const_cast<float*>(&s_attnNone)), "ATTN_NONE",
                   outError);
}

int RegisterClientTypes(asIScriptEngine& engine, std::string& outError) {
    int rc = RegisterVectorAndMath(engine, outError);
    if (rc < 0)
        return rc;

    rc = RcCheck(engine.RegisterObjectType("wrect_t", sizeof(ClientRect),
                                           asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS | asOBJ_APP_CLASS_ALLINTS),
                 "type wrect_t", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterObjectBehaviour("wrect_t", asBEHAVE_CONSTRUCT, "void f()", asFUNCTION(ConstructRect),
                                                asCALL_CDECL_OBJLAST),
                 "wrect_t()", outError);
    if (rc < 0)
        return rc;
    if (RcCheck(engine.RegisterObjectProperty("wrect_t", "int left", asOFFSET(ClientRect, left)), "wrect_t::left",
                outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("wrect_t", "int right", asOFFSET(ClientRect, right)), "wrect_t::right",
                outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("wrect_t", "int top", asOFFSET(ClientRect, top)), "wrect_t::top",
                outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("wrect_t", "int bottom", asOFFSET(ClientRect, bottom)), "wrect_t::bottom",
                outError) < 0) {
        return asERROR;
    }

    rc = RcCheck(
        engine.RegisterObjectType("event_args_t", sizeof(ClientEventArgs), asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS),
        "type event_args_t", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterObjectBehaviour("event_args_t", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructEventArgs), asCALL_CDECL_OBJLAST),
                 "event_args_t()", outError);
    if (rc < 0)
        return rc;
    if (RcCheck(engine.RegisterObjectProperty("event_args_t", "int flags", asOFFSET(ClientEventArgs, flags)),
                "event_args_t::flags", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "int entindex", asOFFSET(ClientEventArgs, entindex)),
                "event_args_t::entindex", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "Vector origin", asOFFSET(ClientEventArgs, origin)),
                "event_args_t::origin", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "Vector angles", asOFFSET(ClientEventArgs, angles)),
                "event_args_t::angles", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "Vector velocity", asOFFSET(ClientEventArgs, velocity)),
                "event_args_t::velocity", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "int ducking", asOFFSET(ClientEventArgs, ducking)),
                "event_args_t::ducking", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "float fparam1", asOFFSET(ClientEventArgs, fparam1)),
                "event_args_t::fparam1", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "float fparam2", asOFFSET(ClientEventArgs, fparam2)),
                "event_args_t::fparam2", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "int iparam1", asOFFSET(ClientEventArgs, iparam1)),
                "event_args_t::iparam1", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "int iparam2", asOFFSET(ClientEventArgs, iparam2)),
                "event_args_t::iparam2", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "int bparam1", asOFFSET(ClientEventArgs, bparam1)),
                "event_args_t::bparam1", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("event_args_t", "int bparam2", asOFFSET(ClientEventArgs, bparam2)),
                "event_args_t::bparam2", outError) < 0) {
        return asERROR;
    }

    rc = RcCheck(
        engine.RegisterObjectType("pmtrace_t", sizeof(ClientPmTrace), asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS),
        "type pmtrace_t", outError);
    if (rc < 0)
        return rc;
    rc = RcCheck(engine.RegisterObjectBehaviour("pmtrace_t", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructPmTrace), asCALL_CDECL_OBJLAST),
                 "pmtrace_t()", outError);
    if (rc < 0)
        return rc;
    if (RcCheck(engine.RegisterObjectProperty("pmtrace_t", "int allsolid", asOFFSET(ClientPmTrace, allsolid)),
                "pmtrace_t::allsolid", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("pmtrace_t", "int startsolid", asOFFSET(ClientPmTrace, startsolid)),
                "pmtrace_t::startsolid", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("pmtrace_t", "int inopen", asOFFSET(ClientPmTrace, inopen)),
                "pmtrace_t::inopen", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("pmtrace_t", "int inwater", asOFFSET(ClientPmTrace, inwater)),
                "pmtrace_t::inwater", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("pmtrace_t", "float fraction", asOFFSET(ClientPmTrace, fraction)),
                "pmtrace_t::fraction", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("pmtrace_t", "Vector endpos", asOFFSET(ClientPmTrace, endpos)),
                "pmtrace_t::endpos", outError) < 0 ||
        RcCheck(
            engine.RegisterObjectProperty("pmtrace_t", "Vector plane_normal", asOFFSET(ClientPmTrace, plane_normal)),
            "pmtrace_t::plane_normal", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("pmtrace_t", "float plane_dist", asOFFSET(ClientPmTrace, plane_dist)),
                "pmtrace_t::plane_dist", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("pmtrace_t", "int ent", asOFFSET(ClientPmTrace, ent)), "pmtrace_t::ent",
                outError) < 0 ||
        RcCheck(
            engine.RegisterObjectProperty("pmtrace_t", "Vector deltavelocity", asOFFSET(ClientPmTrace, deltavelocity)),
            "pmtrace_t::deltavelocity", outError) < 0 ||
        RcCheck(engine.RegisterObjectProperty("pmtrace_t", "int hitgroup", asOFFSET(ClientPmTrace, hitgroup)),
                "pmtrace_t::hitgroup", outError) < 0) {
        return asERROR;
    }

    auto regPropVec = [&](const char* typeName, const char* propName, asSFuncPtr g, asSFuncPtr s) -> bool {
        const std::string gd = std::string("Vector get_") + propName + "() const property";
        const std::string sd = std::string("void set_") + propName + "(const Vector &in) property";
        return RcCheck(engine.RegisterObjectMethod(typeName, gd.c_str(), g, asCALL_CDECL_OBJFIRST), gd.c_str(),
                       outError) >= 0 &&
               RcCheck(engine.RegisterObjectMethod(typeName, sd.c_str(), s, asCALL_CDECL_OBJFIRST), sd.c_str(),
                       outError) >= 0;
    };
    auto regPropF = [&](const char* typeName, const char* propName, asSFuncPtr g, asSFuncPtr s) -> bool {
        const std::string gd = std::string("float get_") + propName + "() const property";
        const std::string sd = std::string("void set_") + propName + "(float) property";
        return RcCheck(engine.RegisterObjectMethod(typeName, gd.c_str(), g, asCALL_CDECL_OBJFIRST), gd.c_str(),
                       outError) >= 0 &&
               RcCheck(engine.RegisterObjectMethod(typeName, sd.c_str(), s, asCALL_CDECL_OBJFIRST), sd.c_str(),
                       outError) >= 0;
    };
    auto regPropI = [&](const char* typeName, const char* propName, asSFuncPtr g, asSFuncPtr s) -> bool {
        const std::string gd = std::string("int get_") + propName + "() const property";
        const std::string sd = std::string("void set_") + propName + "(int) property";
        return RcCheck(engine.RegisterObjectMethod(typeName, gd.c_str(), g, asCALL_CDECL_OBJFIRST), gd.c_str(),
                       outError) >= 0 &&
               RcCheck(engine.RegisterObjectMethod(typeName, sd.c_str(), s, asCALL_CDECL_OBJFIRST), sd.c_str(),
                       outError) >= 0;
    };

    auto regPropVecRo = [&](const char* typeName, const char* propName, asSFuncPtr g) -> bool {
        const std::string gd = std::string("Vector get_") + propName + "() const property";
        return RcCheck(engine.RegisterObjectMethod(typeName, gd.c_str(), g, asCALL_CDECL_OBJFIRST), gd.c_str(),
                       outError) >= 0;
    };
    auto regPropFRo = [&](const char* typeName, const char* propName, asSFuncPtr g) -> bool {
        const std::string gd = std::string("float get_") + propName + "() const property";
        return RcCheck(engine.RegisterObjectMethod(typeName, gd.c_str(), g, asCALL_CDECL_OBJFIRST), gd.c_str(),
                       outError) >= 0;
    };
    auto regPropIRo = [&](const char* typeName, const char* propName, asSFuncPtr g) -> bool {
        const std::string gd = std::string("int get_") + propName + "() const property";
        return RcCheck(engine.RegisterObjectMethod(typeName, gd.c_str(), g, asCALL_CDECL_OBJFIRST), gd.c_str(),
                       outError) >= 0;
    };

    rc = RcCheck(engine.RegisterObjectType("ref_params_t", 0, asOBJ_REF), "type ref_params_t", outError);
    if (rc < 0)
        return rc;
    if (RcCheck(engine.RegisterObjectBehaviour("ref_params_t", asBEHAVE_ADDREF, "void f()",
                                               asMETHOD(ClientRefParamsProxy, AddRef), asCALL_THISCALL),
                "ref_params_t::AddRef", outError) < 0 ||
        RcCheck(engine.RegisterObjectBehaviour("ref_params_t", asBEHAVE_RELEASE, "void f()",
                                               asMETHOD(ClientRefParamsProxy, Release), asCALL_THISCALL),
                "ref_params_t::Release", outError) < 0 ||
        RcCheck(engine.RegisterObjectMethod("ref_params_t", "bool IsValid() const", asFUNCTION(RpIsValid),
                                            asCALL_CDECL_OBJFIRST),
                "ref_params_t::IsValid", outError) < 0) {
        return asERROR;
    }
#define BIND_RP_VEC(n) regPropVec("ref_params_t", #n, asFUNCTION(RpGet_##n), asFUNCTION(RpSet_##n))
#define BIND_RP_VEC_RO(n) regPropVecRo("ref_params_t", #n, asFUNCTION(RpGet_##n))
#define BIND_RP_F(n) regPropF("ref_params_t", #n, asFUNCTION(RpGet_##n), asFUNCTION(RpSet_##n))
#define BIND_RP_F_RO(n) regPropFRo("ref_params_t", #n, asFUNCTION(RpGet_##n))
#define BIND_RP_I(n) regPropI("ref_params_t", #n, asFUNCTION(RpGet_##n), asFUNCTION(RpSet_##n))
#define BIND_RP_I_RO(n) regPropIRo("ref_params_t", #n, asFUNCTION(RpGet_##n))
    if (!BIND_RP_VEC(vieworg) || !BIND_RP_VEC(viewangles) || !BIND_RP_VEC(forward) || !BIND_RP_VEC(right) ||
        !BIND_RP_VEC(up) || !BIND_RP_F_RO(frametime) || !BIND_RP_F_RO(time) || !BIND_RP_I_RO(intermission) ||
        !BIND_RP_I_RO(paused) || !BIND_RP_I_RO(spectator) || !BIND_RP_I_RO(onground) || !BIND_RP_I_RO(waterlevel) ||
        !BIND_RP_VEC_RO(simvel) || !BIND_RP_VEC_RO(simorg) || !BIND_RP_VEC_RO(viewheight) ||
        !BIND_RP_F_RO(idealpitch) || !BIND_RP_VEC_RO(cl_viewangles) || !BIND_RP_I_RO(health) ||
        !BIND_RP_VEC(crosshairangle) || !BIND_RP_F(viewsize) || !BIND_RP_VEC(punchangle) || !BIND_RP_I_RO(maxclients) ||
        !BIND_RP_I_RO(viewentity) || !BIND_RP_I_RO(playernum) || !BIND_RP_I_RO(max_entities) ||
        !BIND_RP_I_RO(demoplayback) || !BIND_RP_I_RO(hardware) || !BIND_RP_I_RO(smoothing) || !BIND_RP_I(nextView) ||
        !BIND_RP_I(onlyClientDraw)) {
        return asERROR;
    }

    rc = RcCheck(engine.RegisterObjectType("usercmd_t", 0, asOBJ_REF), "type usercmd_t", outError);
    if (rc < 0)
        return rc;
    if (RcCheck(engine.RegisterObjectBehaviour("usercmd_t", asBEHAVE_ADDREF, "void f()",
                                               asMETHOD(ClientUserCmdProxy, AddRef), asCALL_THISCALL),
                "usercmd_t::AddRef", outError) < 0 ||
        RcCheck(engine.RegisterObjectBehaviour("usercmd_t", asBEHAVE_RELEASE, "void f()",
                                               asMETHOD(ClientUserCmdProxy, Release), asCALL_THISCALL),
                "usercmd_t::Release", outError) < 0 ||
        RcCheck(engine.RegisterObjectMethod("usercmd_t", "bool IsValid() const", asFUNCTION(UcIsValid),
                                            asCALL_CDECL_OBJFIRST),
                "usercmd_t::IsValid", outError) < 0) {
        return asERROR;
    }
#define BIND_UC_VEC(n) regPropVec("usercmd_t", #n, asFUNCTION(UcGet_##n), asFUNCTION(UcSet_##n))
#define BIND_UC_VEC_RO(n) regPropVecRo("usercmd_t", #n, asFUNCTION(UcGet_##n))
#define BIND_UC_F(n) regPropF("usercmd_t", #n, asFUNCTION(UcGet_##n), asFUNCTION(UcSet_##n))
#define BIND_UC_I(n) regPropI("usercmd_t", #n, asFUNCTION(UcGet_##n), asFUNCTION(UcSet_##n))
#define BIND_UC_I_RO(n) regPropIRo("usercmd_t", #n, asFUNCTION(UcGet_##n))
    if (!BIND_UC_I(lerp_msec) || !BIND_UC_I(msec) || !BIND_UC_VEC(viewangles) || !BIND_UC_F(forwardmove) ||
        !BIND_UC_F(sidemove) || !BIND_UC_F(upmove) || !BIND_UC_I_RO(lightlevel) || !BIND_UC_I(buttons) ||
        !BIND_UC_I(impulse) || !BIND_UC_I(weaponselect) || !BIND_UC_I_RO(impact_index) ||
        !BIND_UC_VEC_RO(impact_position)) {
        return asERROR;
    }

    rc = RcCheck(engine.RegisterObjectType("cl_entity_t", 0, asOBJ_REF), "type cl_entity_t", outError);
    if (rc < 0)
        return rc;
    if (RcCheck(engine.RegisterObjectBehaviour("cl_entity_t", asBEHAVE_ADDREF, "void f()",
                                               asMETHOD(ClientEntityProxy, AddRef), asCALL_THISCALL),
                "cl_entity_t::AddRef", outError) < 0 ||
        RcCheck(engine.RegisterObjectBehaviour("cl_entity_t", asBEHAVE_RELEASE, "void f()",
                                               asMETHOD(ClientEntityProxy, Release), asCALL_THISCALL),
                "cl_entity_t::Release", outError) < 0 ||
        RcCheck(engine.RegisterObjectMethod("cl_entity_t", "bool IsValid() const", asFUNCTION(CeIsValid),
                                            asCALL_CDECL_OBJFIRST),
                "cl_entity_t::IsValid", outError) < 0) {
        return asERROR;
    }
#define BIND_CE_VEC(n) regPropVec("cl_entity_t", #n, asFUNCTION(CeGet_##n), asFUNCTION(CeSet_##n))
#define BIND_CE_F_RO(n) regPropFRo("cl_entity_t", #n, asFUNCTION(CeGet_##n))
#define BIND_CE_I(n) regPropI("cl_entity_t", #n, asFUNCTION(CeGet_##n), asFUNCTION(CeSet_##n))
#define BIND_CE_I_RO(n) regPropIRo("cl_entity_t", #n, asFUNCTION(CeGet_##n))
    if (!BIND_CE_I_RO(index) || !BIND_CE_I_RO(player) || !BIND_CE_VEC(origin) || !BIND_CE_VEC(angles) ||
        !BIND_CE_I_RO(modelindex) || !BIND_CE_I_RO(sequence) || !BIND_CE_F_RO(frame) || !BIND_CE_I(rendermode) ||
        !BIND_CE_I(renderamt) || !BIND_CE_I(renderfx) || !BIND_CE_I(effects) || !BIND_CE_I_RO(solid) ||
        !BIND_CE_I_RO(movetype)) {
        return asERROR;
    }

    return RegisterClientConstants(engine, outError);
}

int RegisterClientBindings(asIScriptEngine& engine, ClientScriptRuntime& rt, std::string& outError) {
    engine.SetUserData(&rt, kClientRuntimeUserDataId);

    int rc = RegisterClientTypes(engine, outError);
    if (rc < 0)
        return rc;

    rc = RcCheck(engine.RegisterEnum("ClientHookType"), "enum ClientHookType", outError);
    if (rc < 0)
        return rc;
    auto regEv = [&](const char* name, ClientHookType val) {
        rc = RcCheck(engine.RegisterEnumValue("ClientHookType", name, static_cast<int>(val)), name, outError);
        return rc >= 0;
    };
    if (!regEv("VidInit", ClientHookType::VidInit) || !regEv("MapLoad", ClientHookType::MapLoad) ||
        !regEv("Redraw", ClientHookType::Redraw) || !regEv("Frame", ClientHookType::Frame) ||
        !regEv("Shutdown", ClientHookType::Shutdown) || !regEv("CalcRefdef", ClientHookType::CalcRefdef) ||
        !regEv("CreateMove", ClientHookType::CreateMove) || !regEv("AddEntity", ClientHookType::AddEntity) ||
        !regEv("KeyEvent", ClientHookType::KeyEvent)) {
        return rc;
    }

    auto regFd = [&](const char* decl) {
        rc = RcCheck(engine.RegisterFuncdef(decl), decl, outError);
        return rc >= 0;
    };
    if (!regFd("void ClientSimpleHook()") || !regFd("void ClientRedrawHook(float, int)") ||
        !regFd("void ClientFrameHook(double)") || !regFd("void ClientCmdHook()") ||
        !regFd("void ClientCalcRefdefHook(ref_params_t@)") ||
        !regFd("void ClientCreateMoveHook(float, usercmd_t@, int)") ||
        !regFd("int ClientAddEntityHook(int, cl_entity_t@, const string &in)") ||
        !regFd("int ClientKeyEventHook(int, int, const string &in)") ||
        !regFd("int ClientMsgHook(const string &in, int)") || !regFd("void ClientEventHook(const event_args_t &in)")) {
        return rc;
    }

    auto regFn = [&](const char* decl, asSFuncPtr fn, const char* label) {
        rc = RcCheck(engine.RegisterGlobalFunction(decl, fn, asCALL_CDECL), label, outError);
        return rc >= 0;
    };

    if (!regFn("bool HOOK_MESSAGE(const string &in, ClientMsgHook@)", asFUNCTION(ClHookMessage), "HOOK_MESSAGE") ||
        !regFn("bool HOOK_EVENT(const string &in, ClientEventHook@)", asFUNCTION(ClHookEvent), "HOOK_EVENT") ||
        !regFn("int READ_CHAR()", asFUNCTION(ClReadChar), "READ_CHAR") ||
        !regFn("int READ_BYTE()", asFUNCTION(ClReadByte), "READ_BYTE") ||
        !regFn("int READ_SHORT()", asFUNCTION(ClReadShort), "READ_SHORT") ||
        !regFn("int READ_WORD()", asFUNCTION(ClReadWord), "READ_WORD") ||
        !regFn("int READ_LONG()", asFUNCTION(ClReadLong), "READ_LONG") ||
        !regFn("float READ_FLOAT()", asFUNCTION(ClReadFloat), "READ_FLOAT") ||
        !regFn("float READ_COORD()", asFUNCTION(ClReadCoord), "READ_COORD") ||
        !regFn("float READ_ANGLE()", asFUNCTION(ClReadAngle), "READ_ANGLE") ||
        !regFn("float READ_HIRESANGLE()", asFUNCTION(ClReadHiResAngle), "READ_HIRESANGLE") ||
        !regFn("string READ_STRING()", asFUNCTION(ClReadString), "READ_STRING") ||
        !regFn("int READ_OK()", asFUNCTION(ClReadOk), "READ_OK") ||
        !regFn("int SPR_Load(const string &in)", asFUNCTION(ClSprLoad), "SPR_Load") ||
        !regFn("int SPR_Frames(int)", asFUNCTION(ClSprFrames), "SPR_Frames") ||
        !regFn("int SPR_Height(int, int)", asFUNCTION(ClSprHeight), "SPR_Height") ||
        !regFn("int SPR_Width(int, int)", asFUNCTION(ClSprWidth), "SPR_Width") ||
        !regFn("void SPR_Set(int, int, int, int)", asFUNCTION(ClSprSet), "SPR_Set") ||
        !regFn("void SPR_Draw(int, int, int)", asFUNCTION(ClSprDraw), "SPR_Draw") ||
        !regFn("void SPR_Draw(int, int, int, const wrect_t &in)", asFUNCTION(ClSprDrawRect), "SPR_Draw(rect)") ||
        !regFn("void SPR_DrawHoles(int, int, int)", asFUNCTION(ClSprDrawHoles), "SPR_DrawHoles") ||
        !regFn("void SPR_DrawHoles(int, int, int, const wrect_t &in)", asFUNCTION(ClSprDrawHolesRect),
               "SPR_DrawHoles(rect)") ||
        !regFn("void SPR_DrawAdditive(int, int, int)", asFUNCTION(ClSprDrawAdditive), "SPR_DrawAdditive") ||
        !regFn("void SPR_DrawAdditive(int, int, int, const wrect_t &in)", asFUNCTION(ClSprDrawAdditiveRect),
               "SPR_DrawAdditive(rect)") ||
        !regFn("void SPR_EnableScissor(int, int, int, int)", asFUNCTION(ClSprEnableScissor), "SPR_EnableScissor") ||
        !regFn("void SPR_DisableScissor()", asFUNCTION(ClSprDisableScissor), "SPR_DisableScissor") ||
        !regFn("int gHUD_GetSpriteIndex(const string &in)", asFUNCTION(ClHudGetSpriteIndex), "gHUD_GetSpriteIndex") ||
        !regFn("int gHUD_GetSprite(int)", asFUNCTION(ClHudGetSprite), "gHUD_GetSprite") ||
        !regFn("bool gHUD_GetSpriteRect(int, wrect_t &out)", asFUNCTION(ClHudGetSpriteRect), "gHUD_GetSpriteRect") ||
        !regFn("int gHUD_DrawHudNumber(int, int, int, int, int, int, int)", asFUNCTION(ClHudDrawHudNumber),
               "gHUD_DrawHudNumber") ||
        !regFn("void FillRGBA(int, int, int, int, int, int, int, int)", asFUNCTION(HudFillRGBA), "FillRGBA") ||
        !regFn("void DrawString(int, int, const string &in, int, int, int)", asFUNCTION(HudDrawString), "DrawString") ||
        !regFn("void CenterPrint(const string &in)", asFUNCTION(ClCenterPrint), "CenterPrint") ||
        !regFn("void ClientCmd(const string &in)", asFUNCTION(ClClientCmd), "ClientCmd") ||
        !regFn("void ServerCmd(const string &in)", asFUNCTION(ClServerCmd), "ServerCmd") ||
        !regFn("float RandomFloat(float, float)", asFUNCTION(ClRandomFloat), "RandomFloat") ||
        !regFn("int RandomLong(int, int)", asFUNCTION(ClRandomLong), "RandomLong") ||
        !regFn("int GetLocalPlayerIndex()", asFUNCTION(ClGetLocalPlayerIndex), "GetLocalPlayerIndex") ||
        !regFn("float CVAR_GET_FLOAT(const string &in)", asFUNCTION(ClGetCvarFloat), "CVAR_GET_FLOAT") ||
        !regFn("string CVAR_GET_STRING(const string &in)", asFUNCTION(ClGetCvarString), "CVAR_GET_STRING") ||
        !regFn("void EV_MuzzleFlash()", asFUNCTION(EvMuzzleFlash), "EV_MuzzleFlash") ||
        !regFn("void V_PunchAxis(int, float)", asFUNCTION(EvPunchAxis), "V_PunchAxis") ||
        !regFn("void EV_EjectBrass(const Vector &in, const Vector &in, float, int, int)", asFUNCTION(EvEjectBrass),
               "EV_EjectBrass")) {
        return rc;
    }

    {
        ScopedNs ns(engine, "pEfxAPI");
        if (!regFn("void R_MuzzleFlash(const Vector &in, int)", asFUNCTION(EfxMuzzleFlash), "R_MuzzleFlash") ||
            !regFn("void R_BulletImpactParticles(const Vector &in)", asFUNCTION(EfxBulletImpactParticles),
                   "R_BulletImpactParticles") ||
            !regFn("void R_SparkEffect(const Vector &in, int, int, int)", asFUNCTION(EfxSparkEffect),
                   "R_SparkEffect") ||
            !regFn("void R_SparkShower(const Vector &in)", asFUNCTION(EfxSparkShower), "R_SparkShower") ||
            !regFn("void R_BloodSprite(const Vector &in, int, int, int, float)", asFUNCTION(EfxBloodSprite),
                   "R_BloodSprite") ||
            !regFn("void R_Explosion(const Vector &in, int, float, float, int)", asFUNCTION(EfxExplosion),
                   "R_Explosion") ||
            !regFn("void R_ParticleBurst(const Vector &in, int, int, float)", asFUNCTION(EfxParticleBurst),
                   "R_ParticleBurst") ||
            !regFn("void R_ParticleLine(const Vector &in, const Vector &in, int, int, int, float)",
                   asFUNCTION(EfxParticleLine), "R_ParticleLine") ||
            !regFn("void R_RocketTrail(const Vector &in, const Vector &in, int)", asFUNCTION(EfxRocketTrail),
                   "R_RocketTrail") ||
            !regFn("void R_BlobExplosion(const Vector &in)", asFUNCTION(EfxBlobExplosion), "R_BlobExplosion") ||
            !regFn("void R_LavaSplash(const Vector &in)", asFUNCTION(EfxLavaSplash), "R_LavaSplash") ||
            !regFn("void R_RicochetSound(const Vector &in)", asFUNCTION(EfxRicochetSound), "R_RicochetSound") ||
            !regFn("void R_BeamPoints(const Vector &in, const Vector &in, int, float, float, float, float, float, int, "
                   "float, float, float, float)",
                   asFUNCTION(EfxBeamPoints), "R_BeamPoints") ||
            !regFn("void CL_Dlight(int, const Vector &in, float, int, int, int, float, float)",
                   asFUNCTION(EfxAllocDlight), "CL_Dlight")) {
            return rc;
        }
    }

    {
        ScopedNs ns(engine, "pEventAPI");
        if (!regFn("void EV_PlaySound(int, const Vector &in, int, const string &in, float, float, int, int)",
                   asFUNCTION(EvPlaySound), "EV_PlaySound") ||
            !regFn("void EV_StopSound(int, int, const string &in)", asFUNCTION(EvStopSound), "EV_StopSound") ||
            !regFn("int EV_FindModelIndex(const string &in)", asFUNCTION(EvFindModelIndex), "EV_FindModelIndex") ||
            !regFn("int EV_IsLocal(int)", asFUNCTION(EvIsLocal), "EV_IsLocal") ||
            !regFn("int EV_LocalPlayerDucking()", asFUNCTION(EvLocalPlayerDucking), "EV_LocalPlayerDucking") ||
            !regFn("Vector EV_LocalPlayerViewheight()", asFUNCTION(EvLocalPlayerViewheight),
                   "EV_LocalPlayerViewheight") ||
            !regFn("void EV_WeaponAnimation(int, int)", asFUNCTION(EvWeaponAnimation), "EV_WeaponAnimation") ||
            !regFn("void EV_SetUpPlayerPrediction(int, int)", asFUNCTION(EvSetUpPlayerPrediction),
                   "EV_SetUpPlayerPrediction") ||
            !regFn("void EV_PushPMStates()", asFUNCTION(EvPushPMStates), "EV_PushPMStates") ||
            !regFn("void EV_PopPMStates()", asFUNCTION(EvPopPMStates), "EV_PopPMStates") ||
            !regFn("void EV_SetSolidPlayers(int)", asFUNCTION(EvSetSolidPlayers), "EV_SetSolidPlayers") ||
            !regFn("void EV_SetTraceHull(int)", asFUNCTION(EvSetTraceHull), "EV_SetTraceHull") ||
            !regFn("void EV_PlayerTrace(const Vector &in, const Vector &in, int, int, pmtrace_t &out)",
                   asFUNCTION(EvPlayerTrace), "EV_PlayerTrace")) {
            return rc;
        }
    }

    {
        ScopedNs ns(engine, "pTriAPI");
        if (!regFn("void RenderMode(int)", asFUNCTION(TriRenderMode), "RenderMode") ||
            !regFn("void Begin(int)", asFUNCTION(TriBegin), "Begin") ||
            !regFn("void End()", asFUNCTION(TriEnd), "End") ||
            !regFn("void Color4f(float, float, float, float)", asFUNCTION(TriColor4f), "Color4f") ||
            !regFn("void Color4ub(int, int, int, int)", asFUNCTION(TriColor4ub), "Color4ub") ||
            !regFn("void TexCoord2f(float, float)", asFUNCTION(TriTexCoord2f), "TexCoord2f") ||
            !regFn("void Vertex3f(float, float, float)", asFUNCTION(TriVertex3f), "Vertex3f") ||
            !regFn("void Brightness(float)", asFUNCTION(TriBrightness), "Brightness") ||
            !regFn("void CullFace(int)", asFUNCTION(TriCullFace), "CullFace") ||
            !regFn("int WorldToScreen(const Vector &in, Vector &out)", asFUNCTION(TriWorldToScreen), "WorldToScreen") ||
            !regFn("void Fog(const Vector &in, float, float, int)", asFUNCTION(TriFog), "Fog")) {
            return rc;
        }
    }

    {
        ScopedNs ns(engine, "Log");
        if (!regFn("void Info(const string &in)", asFUNCTION(ClLogInfo), "Log::Info") ||
            !regFn("void Warning(const string &in)", asFUNCTION(ClLogWarn), "Log::Warning") ||
            !regFn("void Error(const string &in)", asFUNCTION(ClLogErr), "Log::Error")) {
            return rc;
        }
    }
    {
        ScopedNs ns(engine, "Client");
        if (!regFn("string GetMapName()", asFUNCTION(ClGetMapName), "Client::GetMapName") ||
            !regFn("float GetTime()", asFUNCTION(ClGetTime), "Client::GetTime") ||
            !regFn("int GetScreenWidth()", asFUNCTION(ClGetWidth), "Client::GetScreenWidth") ||
            !regFn("int GetScreenHeight()", asFUNCTION(ClGetHeight), "Client::GetScreenHeight") ||
            !regFn("float GetCvarFloat(const string &in)", asFUNCTION(ClGetCvarFloat), "Client::GetCvarFloat") ||
            !regFn("string GetCvarString(const string &in)", asFUNCTION(ClGetCvarString), "Client::GetCvarString") ||
            !regFn("void ConsolePrint(const string &in)", asFUNCTION(ClConsolePrint), "Client::ConsolePrint") ||
            !regFn("void PlaySound(const string &in, float vol = 1.0f)", asFUNCTION(ClPlaySound),
                   "Client::PlaySound")) {
            return rc;
        }
    }
    {
        ScopedNs ns(engine, "Hud");
        if (!regFn("void DrawString(int, int, const string &in, int, int, int)", asFUNCTION(HudDrawString),
                   "Hud::DrawString") ||
            !regFn("void FillRGBA(int, int, int, int, int, int, int, int)", asFUNCTION(HudFillRGBA), "Hud::FillRGBA")) {
            return rc;
        }
    }
    {
        ScopedNs ns(engine, "ClientDefs");
        if (!regFn("void SetString(const string &in, const string &in)", asFUNCTION(DefSetStr),
                   "ClientDefs::SetString") ||
            !regFn("void SetFloat(const string &in, float)", asFUNCTION(DefSetFloat), "ClientDefs::SetFloat") ||
            !regFn("void SetInt(const string &in, int)", asFUNCTION(DefSetInt), "ClientDefs::SetInt") ||
            !regFn("void SetGlobalString(const string &in, const string &in)", asFUNCTION(DefSetGlobalStr),
                   "ClientDefs::SetGlobalString") ||
            !regFn("string GetString(const string &in, const string &in = \"\")", asFUNCTION(DefGetStr),
                   "ClientDefs::GetString") ||
            !regFn("float GetFloat(const string &in, float = 0.0f)", asFUNCTION(DefGetFloat), "ClientDefs::GetFloat") ||
            !regFn("int GetInt(const string &in, int = 0)", asFUNCTION(DefGetInt), "ClientDefs::GetInt") ||
            !regFn("bool Has(const string &in)", asFUNCTION(DefHas), "ClientDefs::Has")) {
            return rc;
        }
    }
    {
        ScopedNs ns(engine, "ClientHooks");
        if (!regFn("bool Register(ClientHookType, ClientSimpleHook@)", asFUNCTION(ClRegHookSimple),
                   "ClientHooks::Register") ||
            !regFn("bool RegisterRedraw(ClientHookType, ClientRedrawHook@)", asFUNCTION(ClRegHookRedraw),
                   "ClientHooks::RegisterRedraw") ||
            !regFn("bool RegisterFrame(ClientHookType, ClientFrameHook@)", asFUNCTION(ClRegHookFrame),
                   "ClientHooks::RegisterFrame") ||
            !regFn("bool RegisterCalcRefdef(ClientHookType, ClientCalcRefdefHook@)", asFUNCTION(ClRegHookCalcRefdef),
                   "ClientHooks::RegisterCalcRefdef") ||
            !regFn("bool RegisterCreateMove(ClientHookType, ClientCreateMoveHook@)", asFUNCTION(ClRegHookCreateMove),
                   "ClientHooks::RegisterCreateMove") ||
            !regFn("bool RegisterAddEntity(ClientHookType, ClientAddEntityHook@)", asFUNCTION(ClRegHookAddEntity),
                   "ClientHooks::RegisterAddEntity") ||
            !regFn("bool RegisterKeyEvent(ClientHookType, ClientKeyEventHook@)", asFUNCTION(ClRegHookKeyEvent),
                   "ClientHooks::RegisterKeyEvent")) {
            return rc;
        }
    }
    {
        ScopedNs ns(engine, "ClientCommands");
        if (!regFn("bool Register(const string &in, ClientCmdHook@)", asFUNCTION(ClRegCmd),
                   "ClientCommands::Register")) {
            return rc;
        }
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

asIScriptFunction* FindZeroArgFactory(asITypeInfo* ti) noexcept {
    if (ti == nullptr)
        return nullptr;
    for (asUINT i = 0; i < ti->GetFactoryCount(); ++i) {
        asIScriptFunction* f = ti->GetFactoryByIndex(i);
        if (f != nullptr && f->GetParamCount() == 0)
            return f;
    }
    return nullptr;
}

void ReleaseHudEntry(ReplacedHudEntry& e) noexcept {
    if (e.fnInit) {
        e.fnInit->Release();
        e.fnInit = nullptr;
    }
    if (e.fnVidInit) {
        e.fnVidInit->Release();
        e.fnVidInit = nullptr;
    }
    if (e.fnDraw) {
        e.fnDraw->Release();
        e.fnDraw = nullptr;
    }
    if (e.fnThink) {
        e.fnThink->Release();
        e.fnThink = nullptr;
    }
    if (e.fnReset) {
        e.fnReset->Release();
        e.fnReset = nullptr;
    }
    if (e.instance) {
        e.instance->Release();
        e.instance = nullptr;
    }
}

} // namespace

bool ClientScriptRuntime::ParseHudElementId(const std::string& name, HudElementId& outId) noexcept {
#define HL_HUD_ELEM(enumName, memberName)                                                                              \
    if (name == #enumName) {                                                                                           \
        outId = HudElementId::enumName;                                                                                \
        return true;                                                                                                   \
    }
#include "scripting/client/hl1_hud_elements.def"
    return false;
}

ClientScriptRuntime::ClientScriptRuntime() = default;

ClientScriptRuntime::~ClientScriptRuntime() noexcept {
    Shutdown();
}

void ClientScriptRuntime::AttachHost(IClientHost& host) {
    m_host = &host;
    m_hostAdapter = std::make_unique<HostAdapter>(host);
    m_hooks.assign(static_cast<std::size_t>(ClientHookType::Count), {});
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
    if (m_autoLoadPlugins) {
        LoadPersistentPlugins();
    }
    return true;
}

void ClientScriptRuntime::CleanupOpenGuards() noexcept {
    while (m_triInBegin > 0) {
        --m_triInBegin;
        if (m_host != nullptr)
            m_host->TriEnd();
    }
    while (m_pmStatesDepth > 0) {
        --m_pmStatesDepth;
        if (m_host != nullptr)
            m_host->EvPopPMStates();
    }
}

int ClientScriptRuntime::Shutdown() noexcept {
    if (!m_initialized && !m_engine.IsValid()) {
        return m_lastRemainingRefs;
    }
    try {
        DispatchSimpleHook(ClientHookType::Shutdown);
        CleanupOpenGuards();
        for (auto& hud : m_replacedHud) {
            ReleaseHudEntry(hud);
        }
        m_replacedHud.clear();
        m_replacedHudMask.reset();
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
        for (auto& m : m_msgHooks) {
            if (m.func != nullptr)
                m.func->Release();
        }
        m_msgHooks.clear();
        for (auto& e : m_eventHooks) {
            if (e.func != nullptr)
                e.func->Release();
        }
        m_eventHooks.clear();
        if (m_refParamsProxy) {
            m_refParamsProxy->Bind(nullptr);
            m_refParamsProxy->Release();
            m_refParamsProxy = nullptr;
        }
        if (m_userCmdProxy) {
            m_userCmdProxy->Bind(nullptr);
            m_userCmdProxy->Release();
            m_userCmdProxy = nullptr;
        }
        if (m_entityProxy) {
            m_entityProxy->Bind(nullptr);
            m_entityProxy->Release();
            m_entityProxy = nullptr;
        }
        for (const auto& mod : m_modules) {
            m_pool.DiscardModuleBounded(mod.asModuleName);
        }
        m_modules.clear();
        m_defs.ClearAll();
        m_msgReader.Clear();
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
    DispatchHudElementsVidInit();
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

bool ClientScriptRuntime::NotifyTriBegin() noexcept {
    if (m_triInBegin > m_triFloor) {
        if (m_host != nullptr) {
            m_host->LogWarning("[cl_as] Ignored nested pTriAPI::Begin()");
        }
        return false;
    }
    ++m_triInBegin;
    return true;
}

bool ClientScriptRuntime::NotifyTriEnd() noexcept {
    if (m_triInBegin <= m_triFloor) {
        if (m_host != nullptr) {
            m_host->LogWarning("[cl_as] Ignored unbalanced pTriAPI::End()");
        }
        return false;
    }
    --m_triInBegin;
    return true;
}

bool ClientScriptRuntime::NotifyPopPmStates() noexcept {
    if (m_pmStatesDepth <= m_pmFloor) {
        if (m_host != nullptr) {
            m_host->LogWarning("[cl_as] Ignored unbalanced pEventAPI::EV_PopPMStates()");
        }
        return false;
    }
    --m_pmStatesDepth;
    return true;
}

void ClientScriptRuntime::OnHudThink() {
    if (!m_initialized)
        return;
    SyncBudgetFromHost();
    DispatchHudElementsThink();
}

void ClientScriptRuntime::OnHudReset() {
    if (!m_initialized)
        return;
    SyncBudgetFromHost();
    DispatchHudElementsReset();
}

void ClientScriptRuntime::OnRedraw(float time, int intermission) {
    if (!m_initialized) {
        return;
    }
    SyncBudgetFromHost();
    const auto t0 = std::chrono::steady_clock::now();
    if (intermission == 0) {
        DispatchHudElementsDraw(time);
    }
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

void ClientScriptRuntime::OnCalcRefdef(ClientRefParams& params) {
    if (!m_initialized)
        return;
    const auto idx = static_cast<std::size_t>(ClientHookType::CalcRefdef);
    if (idx >= m_hooks.size() || m_hooks[idx].empty())
        return;
    SyncBudgetFromHost();
    ClientRefParamsProxy* proxy = nullptr;
    if (m_refParamsProxy != nullptr && m_refParamsProxy->HasUniqueRef() && m_refParamsProxy->Ptr() == nullptr) {
        proxy = m_refParamsProxy;
        proxy->AddRef();
    } else {
        proxy = new ClientRefParamsProxy();
        if (m_refParamsProxy == nullptr) {
            m_refParamsProxy = proxy;
            proxy->AddRef();
        }
    }
    proxy->Bind(&params);
    struct UnbindGuard {
        ClientRefParamsProxy* p;
        ~UnbindGuard() noexcept {
            p->Bind(nullptr);
            p->Release();
        }
    } unbind{proxy};

    std::vector<ClientHookEntry> snapshot = m_hooks[idx];
    for (auto& e : snapshot)
        if (e.func)
            e.func->AddRef();
    struct ReleaseGuard {
        std::vector<ClientHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items)
                if (e.func)
                    e.func->Release();
        }
    } rel{snapshot};

    for (const auto& entry : snapshot) {
        if (!entry.func)
            continue;
        GuardScope gs(*this);
        ExecutionResult res = m_pool.ExecuteFunction(*entry.func, entry.moduleId, false,
                                                     [proxy](asIScriptContext& ctx) { ctx.SetArgObject(0, proxy); });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][calcrefdef] " + res.diagnostic);
        }
    }
}

void ClientScriptRuntime::OnCreateMove(float frametime, ClientUserCmd& cmd, int active) {
    if (!m_initialized)
        return;
    const auto idx = static_cast<std::size_t>(ClientHookType::CreateMove);
    if (idx >= m_hooks.size() || m_hooks[idx].empty())
        return;
    SyncBudgetFromHost();
    ClientUserCmdProxy* proxy = nullptr;
    if (m_userCmdProxy != nullptr && m_userCmdProxy->HasUniqueRef() && m_userCmdProxy->Ptr() == nullptr) {
        proxy = m_userCmdProxy;
        proxy->AddRef();
    } else {
        proxy = new ClientUserCmdProxy();
        if (m_userCmdProxy == nullptr) {
            m_userCmdProxy = proxy;
            proxy->AddRef();
        }
    }
    proxy->Bind(&cmd);
    struct UnbindGuard {
        ClientUserCmdProxy* p;
        ~UnbindGuard() noexcept {
            p->Bind(nullptr);
            p->Release();
        }
    } unbind{proxy};

    std::vector<ClientHookEntry> snapshot = m_hooks[idx];
    for (auto& e : snapshot)
        if (e.func)
            e.func->AddRef();
    struct ReleaseGuard {
        std::vector<ClientHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items)
                if (e.func)
                    e.func->Release();
        }
    } rel{snapshot};

    for (const auto& entry : snapshot) {
        if (!entry.func)
            continue;
        GuardScope gs(*this);
        ExecutionResult res = m_pool.ExecuteFunction(*entry.func, entry.moduleId, false,
                                                     [frametime, proxy, active](asIScriptContext& ctx) {
                                                         ctx.SetArgFloat(0, frametime);
                                                         ctx.SetArgObject(1, proxy);
                                                         ctx.SetArgDWord(2, static_cast<asDWORD>(active));
                                                     });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][createmove] " + res.diagnostic);
        }
    }
}

int ClientScriptRuntime::OnAddEntity(int type, ClientEntityView& ent, const std::string& modelName) {
    if (!m_initialized)
        return 1;
    const auto idx = static_cast<std::size_t>(ClientHookType::AddEntity);
    if (idx >= m_hooks.size() || m_hooks[idx].empty())
        return 1;
    SyncBudgetFromHost();
    ClientEntityProxy* proxy = nullptr;
    if (m_entityProxy != nullptr && m_entityProxy->HasUniqueRef() && m_entityProxy->Ptr() == nullptr) {
        proxy = m_entityProxy;
        proxy->AddRef();
    } else {
        proxy = new ClientEntityProxy();
        if (m_entityProxy == nullptr) {
            m_entityProxy = proxy;
            proxy->AddRef();
        }
    }
    proxy->Bind(&ent);
    struct UnbindGuard {
        ClientEntityProxy* p;
        ~UnbindGuard() noexcept {
            p->Bind(nullptr);
            p->Release();
        }
    } unbind{proxy};

    std::vector<ClientHookEntry> snapshot = m_hooks[idx];
    for (auto& e : snapshot)
        if (e.func)
            e.func->AddRef();
    struct ReleaseGuard {
        std::vector<ClientHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items)
                if (e.func)
                    e.func->Release();
        }
    } rel{snapshot};

    int result = 1;
    for (const auto& entry : snapshot) {
        if (!entry.func)
            continue;
        GuardScope gs(*this);
        int ret = 1;
        ExecutionResult res = m_pool.ExecuteFunction(
            *entry.func, entry.moduleId, false,
            [type, proxy, &modelName](asIScriptContext& ctx) {
                ctx.SetArgDWord(0, static_cast<asDWORD>(type));
                ctx.SetArgObject(1, proxy);
                ctx.SetArgObject(2, const_cast<std::string*>(&modelName));
            },
            [&ret](asIScriptContext& ctx) { ret = static_cast<int>(ctx.GetReturnDWord()); });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][addentity] " + res.diagnostic);
        } else if (ret == 0) {
            result = 0;
        }
    }
    return result;
}

int ClientScriptRuntime::OnKeyEvent(int down, int keynum, const std::string& binding) {
    if (!m_initialized)
        return 1;
    const auto idx = static_cast<std::size_t>(ClientHookType::KeyEvent);
    if (idx >= m_hooks.size() || m_hooks[idx].empty())
        return 1;
    SyncBudgetFromHost();

    std::vector<ClientHookEntry> snapshot = m_hooks[idx];
    for (auto& e : snapshot)
        if (e.func)
            e.func->AddRef();
    struct ReleaseGuard {
        std::vector<ClientHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items)
                if (e.func)
                    e.func->Release();
        }
    } rel{snapshot};

    int result = 1;
    for (const auto& entry : snapshot) {
        if (!entry.func)
            continue;
        GuardScope gs(*this);
        int ret = 1;
        ExecutionResult res = m_pool.ExecuteFunction(
            *entry.func, entry.moduleId, false,
            [down, keynum, &binding](asIScriptContext& ctx) {
                ctx.SetArgDWord(0, static_cast<asDWORD>(down));
                ctx.SetArgDWord(1, static_cast<asDWORD>(keynum));
                ctx.SetArgObject(2, const_cast<std::string*>(&binding));
            },
            [&ret](asIScriptContext& ctx) { ret = static_cast<int>(ctx.GetReturnDWord()); });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][keyevent] " + res.diagnostic);
        } else if (ret == 0) {
            result = 0;
        }
    }
    return result;
}

int ClientScriptRuntime::DispatchUserMessage(const std::string& name, const void* buf, int size) {
    if (!m_initialized || m_msgHooks.empty())
        return 0;
    std::vector<ClientNamedHookEntry> matches;
    for (const auto& e : m_msgHooks) {
        if (e.name == name && e.func != nullptr) {
            e.func->AddRef();
            matches.push_back(e);
        }
    }
    if (matches.empty())
        return 0;
    struct ReleaseGuard {
        std::vector<ClientNamedHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items)
                if (e.func)
                    e.func->Release();
        }
    } rel{matches};

    SyncBudgetFromHost();
    int consumed = 0;
    for (const auto& entry : matches) {
        const ClientMsgReader prevReader = m_msgReader;
        struct ReaderRestore {
            ClientMsgReader& dst;
            ClientMsgReader saved;
            ~ReaderRestore() noexcept {
                dst = saved;
            }
        } restore{m_msgReader, prevReader};
        m_msgReader.BeginRead(buf, size);
        GuardScope gs(*this);
        int ret = 0;
        ExecutionResult res = m_pool.ExecuteFunction(
            *entry.func, entry.moduleId, false,
            [&name, size](asIScriptContext& ctx) {
                ctx.SetArgObject(0, const_cast<std::string*>(&name));
                ctx.SetArgDWord(1, static_cast<asDWORD>(size));
            },
            [&ret](asIScriptContext& ctx) { ret = static_cast<int>(ctx.GetReturnDWord()); });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][msg:" + name + "] " + res.diagnostic);
        } else if (ret != 0) {
            consumed = ret;
        }
    }
    return consumed;
}

bool ClientScriptRuntime::DispatchEvent(const std::string& name, const ClientEventArgs& args) {
    if (!m_initialized || m_eventHooks.empty())
        return false;
    std::vector<ClientNamedHookEntry> matches;
    for (const auto& e : m_eventHooks) {
        if (e.name == name && e.func != nullptr) {
            e.func->AddRef();
            matches.push_back(e);
        }
    }
    if (matches.empty())
        return false;
    struct ReleaseGuard {
        std::vector<ClientNamedHookEntry>& items;
        ~ReleaseGuard() noexcept {
            for (auto& e : items)
                if (e.func)
                    e.func->Release();
        }
    } rel{matches};

    SyncBudgetFromHost();
    bool handled = false;
    for (const auto& entry : matches) {
        GuardScope gs(*this);
        ExecutionResult res =
            m_pool.ExecuteFunction(*entry.func, entry.moduleId, false, [&args](asIScriptContext& ctx) {
                ctx.SetArgObject(0, const_cast<ClientEventArgs*>(&args));
            });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][event:" + name + "] " + res.diagnostic);
        } else {
            handled = true;
        }
    }
    return handled;
}

bool ClientScriptRuntime::HasEventHandler(const std::string& name) const noexcept {
    for (const auto& e : m_eventHooks) {
        if (e.name == name && e.func != nullptr)
            return true;
    }
    return false;
}

bool ClientScriptRuntime::IsHudElementReplaced(HudElementId id) const noexcept {
    const int idx = static_cast<int>(id);
    if (idx < 0 || idx >= static_cast<int>(HudElementId::Count))
        return false;
    return m_replacedHudMask.test(static_cast<std::size_t>(idx));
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
            GuardScope gs(*this);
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

bool ClientScriptRuntime::RegisterMessageHook(const std::string& name, asIScriptFunction* func) {
    if (name.empty() || func == nullptr || !m_pool.IsCurrentModuleLoading()) {
        return false;
    }
    if (m_host != nullptr && !m_host->RegisterNativeUserMsgHook(name)) {
        return false;
    }
    func->AddRef();
    m_msgHooks.push_back({m_pool.GetCurrentModuleId(), name, func});
    return true;
}

bool ClientScriptRuntime::RegisterEventHook(const std::string& name, asIScriptFunction* func) {
    if (name.empty() || func == nullptr || !m_pool.IsCurrentModuleLoading()) {
        return false;
    }
    if (m_host != nullptr && !m_host->RegisterNativeEventHook(name)) {
        return false;
    }
    func->AddRef();
    m_eventHooks.push_back({m_pool.GetCurrentModuleId(), name, func});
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
        << " msg_hooks=" << m_msgHooks.size() << " event_hooks=" << m_eventHooks.size()
        << " replaced_hud=" << m_replacedHud.size() << " map_defs=" << m_defs.CountMapScoped()
        << " global_defs=" << m_defs.CountGlobal() << " jit_backend=" << ScriptJitManager::BackendName()
        << " jit_mode=" << static_cast<int>(m_jit.GetMode()) << " remaining_refs=" << m_lastRemainingRefs;
    return oss.str();
}

std::string ClientScriptRuntime::FormatJitStatus() const {
    const auto& s = m_jit.GetStats();
    std::ostringstream oss;
    oss << "[cl_as] jit backend=" << ScriptJitManager::BackendName() << " attached=" << (m_jit.IsAttached() ? 1 : 0)
        << " mode=" << static_cast<int>(m_jit.GetMode()) << " aot_mods=" << s.aotModulesLoaded
        << " aot_funcs=" << s.aotFunctionsLoaded << " aot_fallbacks=" << s.aotFallbacks;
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

    const int strTypeId = m_engine.Ref().GetTypeIdByDecl("string");
    const int rpHandleId = m_engine.Ref().GetTypeIdByDecl("ref_params_t@");
    const int ucHandleId = m_engine.Ref().GetTypeIdByDecl("usercmd_t@");
    const int ceHandleId = m_engine.Ref().GetTypeIdByDecl("cl_entity_t@");
    const int eaTypeId = m_engine.Ref().GetTypeIdByDecl("event_args_t");

    auto abortLoad = [&](const std::string& msg) {
        RemoveHooksAndCommandsForModule(modId);
        m_pool.DiscardModuleBounded(asName);
        outError = msg;
        return false;
    };

    std::vector<std::string> deferredMsgHooks;
    std::vector<std::string> deferredEventHooks;

    const asUINT funcCount = mod->GetFunctionCount();
    for (asUINT i = 0; i < funcCount; ++i) {
        asIScriptFunction* fn = mod->GetFunctionByIndex(i);
        if (fn == nullptr)
            continue;
        const auto rawMeta = builder.GetMetadataForFunc(fn);
        if (rawMeta.empty())
            continue;
        ParsedMetadata pm;
        if (!ScriptMetadataParser::ParseList(rawMeta, pm, outError)) {
            return abortLoad(std::string("Client metadata error on '") + fn->GetName() + "': " + outError);
        }
        if (pm.overrideTarget.has_value() || pm.entityClassname.has_value() || !pm.replaceEntityClassnames.empty() ||
            pm.factoryFunc.has_value() || pm.keyValue.has_value() || pm.range.has_value() || pm.save || pm.saveField ||
            pm.gameRules || pm.priority.has_value() || pm.serverOnly || pm.clientAllowed ||
            pm.replaceHudElement.has_value()) {
            return abortLoad(std::string("Unsupported client function metadata on '") + fn->GetName() + "'");
        }
        if (pm.hookName.has_value()) {
            ClientHookType ht = ClientHookType::VidInit;
            const std::string& hn = *pm.hookName;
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
            else if (hn == "CalcRefdef")
                ht = ClientHookType::CalcRefdef;
            else if (hn == "CreateMove")
                ht = ClientHookType::CreateMove;
            else if (hn == "AddEntity")
                ht = ClientHookType::AddEntity;
            else if (hn == "KeyEvent")
                ht = ClientHookType::KeyEvent;
            else
                return abortLoad("Unknown client hook: " + hn);

            bool sigOk = false;
            int t0 = 0, t1 = 0, t2 = 0;
            asDWORD f0 = 0, f1 = 0, f2 = 0;
            if (ht == ClientHookType::Redraw) {
                sigOk = fn->GetReturnTypeId() == asTYPEID_VOID && fn->GetParamCount() == 2 &&
                        fn->GetParam(0, &t0) >= 0 && t0 == asTYPEID_FLOAT && fn->GetParam(1, &t1) >= 0 &&
                        t1 == asTYPEID_INT32;
            } else if (ht == ClientHookType::Frame) {
                sigOk = fn->GetReturnTypeId() == asTYPEID_VOID && fn->GetParamCount() == 1 &&
                        fn->GetParam(0, &t0) >= 0 && t0 == asTYPEID_DOUBLE;
            } else if (ht == ClientHookType::CalcRefdef) {
                sigOk = fn->GetReturnTypeId() == asTYPEID_VOID && fn->GetParamCount() == 1 &&
                        fn->GetParam(0, &t0, &f0) >= 0 && t0 == rpHandleId && f0 == asTM_NONE;
            } else if (ht == ClientHookType::CreateMove) {
                sigOk = fn->GetReturnTypeId() == asTYPEID_VOID && fn->GetParamCount() == 3 &&
                        fn->GetParam(0, &t0) >= 0 && t0 == asTYPEID_FLOAT && fn->GetParam(1, &t1, &f1) >= 0 &&
                        t1 == ucHandleId && f1 == asTM_NONE && fn->GetParam(2, &t2) >= 0 && t2 == asTYPEID_INT32;
            } else if (ht == ClientHookType::AddEntity) {
                sigOk = fn->GetReturnTypeId() == asTYPEID_INT32 && fn->GetParamCount() == 3 &&
                        fn->GetParam(0, &t0) >= 0 && t0 == asTYPEID_INT32 && fn->GetParam(1, &t1, &f1) >= 0 &&
                        t1 == ceHandleId && f1 == asTM_NONE && fn->GetParam(2, &t2, &f2) >= 0 && t2 == strTypeId &&
                        (f2 & asTM_INOUTREF) == asTM_INREF;
            } else if (ht == ClientHookType::KeyEvent) {
                sigOk = fn->GetReturnTypeId() == asTYPEID_INT32 && fn->GetParamCount() == 3 &&
                        fn->GetParam(0, &t0) >= 0 && t0 == asTYPEID_INT32 && fn->GetParam(1, &t1) >= 0 &&
                        t1 == asTYPEID_INT32 && fn->GetParam(2, &t2, &f2) >= 0 && t2 == strTypeId &&
                        (f2 & asTM_INOUTREF) == asTM_INREF;
            } else {
                sigOk = fn->GetReturnTypeId() == asTYPEID_VOID && fn->GetParamCount() == 0;
            }
            if (!sigOk) {
                return abortLoad(std::string("Invalid signature for client hook '") + hn + "' on '" + fn->GetName() +
                                 "'");
            }
            fn->AddRef();
            m_hooks[static_cast<std::size_t>(ht)].push_back({modId, fn});
        }
        if (pm.commandName.has_value()) {
            if (fn->GetReturnTypeId() != asTYPEID_VOID || fn->GetParamCount() != 0) {
                return abortLoad(std::string("Client command '") + *pm.commandName + "' must have signature void f()");
            }
            for (const auto& existing : m_commands) {
                if (existing.name == *pm.commandName) {
                    return abortLoad("Duplicate client command: " + *pm.commandName);
                }
            }
            fn->AddRef();
            m_commands.push_back({modId, *pm.commandName, fn});
        }
        if (pm.hookMessage.has_value()) {
            int t0 = 0, t1 = 0;
            asDWORD f0 = 0;
            const bool sigOk = fn->GetReturnTypeId() == asTYPEID_INT32 && fn->GetParamCount() == 2 &&
                               fn->GetParam(0, &t0, &f0) >= 0 && t0 == strTypeId &&
                               (f0 & asTM_INOUTREF) == asTM_INREF && fn->GetParam(1, &t1) >= 0 && t1 == asTYPEID_INT32;
            if (!sigOk) {
                return abortLoad(std::string("[HookMessage(\"") + *pm.hookMessage +
                                 "\")] requires signature int f(const string &in, int)");
            }
            deferredMsgHooks.push_back(*pm.hookMessage);
            fn->AddRef();
            m_msgHooks.push_back({modId, *pm.hookMessage, fn});
        }
        if (pm.hookEvent.has_value()) {
            int t0 = 0;
            asDWORD f0 = 0;
            const bool sigOk = fn->GetReturnTypeId() == asTYPEID_VOID && fn->GetParamCount() == 1 &&
                               fn->GetParam(0, &t0, &f0) >= 0 && t0 == eaTypeId && (f0 & asTM_INOUTREF) == asTM_INREF;
            if (!sigOk) {
                return abortLoad(std::string("[HookEvent(\"") + *pm.hookEvent +
                                 "\")] requires signature void f(const event_args_t &in)");
            }
            deferredEventHooks.push_back(*pm.hookEvent);
            fn->AddRef();
            m_eventHooks.push_back({modId, *pm.hookEvent, fn});
        }
    }

    struct PendingHud {
        HudElementId id;
        std::string name;
        asITypeInfo* ti;
        asIScriptFunction* factory;
    };
    std::vector<PendingHud> pendingHud;
    const asUINT typeCount = mod->GetObjectTypeCount();
    for (asUINT i = 0; i < typeCount; ++i) {
        asITypeInfo* ti = mod->GetObjectTypeByIndex(i);
        if (ti == nullptr)
            continue;
        const auto rawType = builder.GetMetadataForType(ti->GetTypeId());
        if (!rawType.empty()) {
            ParsedMetadata tm;
            if (!ScriptMetadataParser::ParseList(rawType, tm, outError)) {
                return abortLoad(std::string("Client type metadata error on '") + ti->GetName() + "': " + outError);
            }
            if (tm.hookMessage.has_value() || tm.hookEvent.has_value() || tm.overrideTarget.has_value() ||
                tm.entityClassname.has_value() || !tm.replaceEntityClassnames.empty() || tm.gameRules) {
                return abortLoad(std::string("Unsupported client class metadata on '") + ti->GetName() + "'");
            }
            if (tm.replaceHudElement.has_value()) {
                HudElementId hid = HudElementId::Health;
                if (!ParseHudElementId(*tm.replaceHudElement, hid)) {
                    return abortLoad("Unknown HUD element in [ReplaceHud]: " + *tm.replaceHudElement);
                }
                if (IsHudElementReplaced(hid)) {
                    return abortLoad("Duplicate [ReplaceHud(\"" + *tm.replaceHudElement + "\")]");
                }
                for (const auto& ph : pendingHud) {
                    if (ph.id == hid) {
                        return abortLoad("Duplicate [ReplaceHud(\"" + *tm.replaceHudElement + "\")] in module");
                    }
                }
                asIScriptFunction* factory = FindZeroArgFactory(ti);
                if (factory == nullptr) {
                    return abortLoad(std::string("[ReplaceHud] class '") + ti->GetName() +
                                     "' requires a zero-argument constructor");
                }
                pendingHud.push_back({hid, *tm.replaceHudElement, ti, factory});
            }
        }
        const asUINT pCount = ti->GetPropertyCount();
        for (asUINT p = 0; p < pCount; ++p) {
            const auto rawProp = builder.GetMetadataForTypeProperty(ti->GetTypeId(), static_cast<int>(p));
            if (rawProp.empty())
                continue;
            ParsedMetadata pm;
            if (!ScriptMetadataParser::ParseList(rawProp, pm, outError)) {
                return abortLoad(std::string("Client property metadata error on '") + ti->GetName() + "': " + outError);
            }
            if (pm.gameRules) {
                return abortLoad(std::string("Unsupported client property metadata on '") + ti->GetName() + "'");
            }
        }
        const asUINT mCount = ti->GetMethodCount();
        for (asUINT m = 0; m < mCount; ++m) {
            asIScriptFunction* meth = ti->GetMethodByIndex(m, false);
            if (meth == nullptr)
                continue;
            const auto rawMeth = builder.GetMetadataForTypeMethod(ti->GetTypeId(), meth);
            if (rawMeth.empty())
                continue;
            ParsedMetadata mm;
            if (!ScriptMetadataParser::ParseList(rawMeth, mm, outError)) {
                return abortLoad(std::string("Client method metadata error on '") + ti->GetName() +
                                 "::" + meth->GetName() + "': " + outError);
            }
            if (mm.gameRules) {
                return abortLoad(std::string("Unsupported client method metadata on '") + ti->GetName() +
                                 "::" + meth->GetName() + "'");
            }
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
        return abortLoad("Global init failed: " + gr.diagnostic);
    }

    for (const auto& ph : pendingHud) {
        auto checkOpt = [&](const char* methodName, const char* declA, const char* declB,
                            asIScriptFunction*& outFn) -> bool {
            asIScriptFunction* byName = ph.ti->GetMethodByName(methodName);
            asIScriptFunction* matched = ph.ti->GetMethodByDecl(declA);
            if (matched == nullptr && declB != nullptr) {
                matched = ph.ti->GetMethodByDecl(declB);
            }
            if (byName != nullptr && matched == nullptr) {
                outError = std::string("[ReplaceHud(\"") + ph.name + "\")] invalid signature for method '" +
                           methodName + "' (expected " + declA + ")";
                return false;
            }
            if (matched != nullptr) {
                matched->AddRef();
                outFn = matched;
            }
            return true;
        };
        asIScriptFunction* fInit = nullptr;
        asIScriptFunction* fVidInit = nullptr;
        asIScriptFunction* fDraw = nullptr;
        asIScriptFunction* fThink = nullptr;
        asIScriptFunction* fReset = nullptr;
        const bool okSig = checkOpt("Init", "void Init()", nullptr, fInit) &&
                           checkOpt("VidInit", "void VidInit()", nullptr, fVidInit) &&
                           checkOpt("Draw", "void Draw(float)", "int Draw(float)", fDraw) &&
                           checkOpt("Think", "void Think()", nullptr, fThink) &&
                           checkOpt("Reset", "void Reset()", nullptr, fReset);
        if (!okSig) {
            if (fInit)
                fInit->Release();
            if (fVidInit)
                fVidInit->Release();
            if (fDraw)
                fDraw->Release();
            if (fThink)
                fThink->Release();
            if (fReset)
                fReset->Release();
            return abortLoad(outError);
        }

        asIScriptObject* inst = nullptr;
        ExecutionResult cr = m_pool.ExecuteFunction(*ph.factory, modId, true, {}, [&inst](asIScriptContext& ctx) {
            if (auto* p = *static_cast<asIScriptObject**>(ctx.GetAddressOfReturnValue())) {
                p->AddRef();
                inst = p;
            }
        });
        if (cr.status != ExecutionStatus::Ok || inst == nullptr) {
            if (fInit)
                fInit->Release();
            if (fVidInit)
                fVidInit->Release();
            if (fDraw)
                fDraw->Release();
            if (fThink)
                fThink->Release();
            if (fReset)
                fReset->Release();
            return abortLoad(std::string("Failed constructing [ReplaceHud(\"") + ph.name + "\")]: " + cr.diagnostic);
        }
        ReplacedHudEntry entry;
        entry.moduleId = modId;
        entry.id = ph.id;
        entry.name = ph.name;
        entry.instance = inst;
        entry.fnInit = fInit;
        entry.fnVidInit = fVidInit;
        entry.fnDraw = fDraw;
        entry.fnThink = fThink;
        entry.fnReset = fReset;
        m_replacedHud.push_back(entry);
        m_replacedHudMask.set(static_cast<std::size_t>(ph.id));

        if (entry.fnInit != nullptr) {
            GuardScope gs(*this);
            asIScriptObject* objPtr = entry.instance;
            ExecutionResult ir = m_pool.ExecuteFunction(*entry.fnInit, modId, true,
                                                        [objPtr](asIScriptContext& ctx) { ctx.SetObject(objPtr); });
            if (ir.status != ExecutionStatus::Ok) {
                return abortLoad(std::string("[ReplaceHud(\"") + ph.name + "\")] Init() failed: " + ir.diagnostic);
            }
        }
    }

    const char* initName = isMapModule ? "MapInit" : "PluginInit";
    if (asIScriptFunction* initFn = mod->GetFunctionByName(initName)) {
        if (initFn->GetParamCount() != 0) {
            return abortLoad(std::string(initName) + " must take 0 parameters");
        }
        GuardScope gs(*this);
        ExecutionResult ir = m_pool.ExecuteFunction(*initFn, modId, true);
        if (ir.status != ExecutionStatus::Ok) {
            return abortLoad(std::string(initName) + " failed: " + ir.diagnostic);
        }
    }

    if (m_host != nullptr) {
        for (const std::string& msgName : deferredMsgHooks) {
            if (!m_host->RegisterNativeUserMsgHook(msgName)) {
                return abortLoad("Failed to register native user message hook: " + msgName);
            }
        }
        for (const std::string& evName : deferredEventHooks) {
            if (!m_host->RegisterNativeEventHook(evName)) {
                return abortLoad("Failed to register native event hook: " + evName);
            }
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
    m_msgHooks.erase(std::remove_if(m_msgHooks.begin(), m_msgHooks.end(),
                                    [&](const ClientNamedHookEntry& e) {
                                        if (e.moduleId == moduleId) {
                                            if (e.func != nullptr)
                                                e.func->Release();
                                            return true;
                                        }
                                        return false;
                                    }),
                     m_msgHooks.end());
    m_eventHooks.erase(std::remove_if(m_eventHooks.begin(), m_eventHooks.end(),
                                      [&](const ClientNamedHookEntry& e) {
                                          if (e.moduleId == moduleId) {
                                              if (e.func != nullptr)
                                                  e.func->Release();
                                              return true;
                                          }
                                          return false;
                                      }),
                       m_eventHooks.end());
    m_replacedHud.erase(std::remove_if(m_replacedHud.begin(), m_replacedHud.end(),
                                       [&](ReplacedHudEntry& e) {
                                           if (e.moduleId == moduleId) {
                                               m_replacedHudMask.reset(static_cast<std::size_t>(e.id));
                                               ReleaseHudEntry(e);
                                               return true;
                                           }
                                           return false;
                                       }),
                        m_replacedHud.end());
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
            GuardScope gs(*this);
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
            GuardScope gs(*this);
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
            GuardScope gs(*this);
            ExecutionResult res = m_pool.ExecuteFunction(*entry.func, entry.moduleId, false,
                                                         [time](asIScriptContext& ctx) { ctx.SetArgDouble(0, time); });
            if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
                m_host->LogError("[cl_as][frame] " + res.diagnostic);
            }
        }
    }
}

void ClientScriptRuntime::DispatchHudElementsVidInit() {
    std::vector<ReplacedHudEntry> snap = m_replacedHud;
    for (auto& e : snap) {
        if (e.instance)
            e.instance->AddRef();
        if (e.fnVidInit)
            e.fnVidInit->AddRef();
    }
    struct Guard {
        std::vector<ReplacedHudEntry>& items;
        ~Guard() noexcept {
            for (auto& e : items) {
                if (e.fnVidInit)
                    e.fnVidInit->Release();
                if (e.instance)
                    e.instance->Release();
            }
        }
    } g{snap};
    for (const auto& e : snap) {
        if (!e.instance || !e.fnVidInit)
            continue;
        GuardScope gs(*this);
        asIScriptObject* objPtr = e.instance;
        ExecutionResult res = m_pool.ExecuteFunction(*e.fnVidInit, e.moduleId, false,
                                                     [objPtr](asIScriptContext& ctx) { ctx.SetObject(objPtr); });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][hud:" + e.name + ":VidInit] " + res.diagnostic);
        }
    }
}

void ClientScriptRuntime::DispatchHudElementsThink() {
    std::vector<ReplacedHudEntry> snap = m_replacedHud;
    for (auto& e : snap) {
        if (e.instance)
            e.instance->AddRef();
        if (e.fnThink)
            e.fnThink->AddRef();
    }
    struct Guard {
        std::vector<ReplacedHudEntry>& items;
        ~Guard() noexcept {
            for (auto& e : items) {
                if (e.fnThink)
                    e.fnThink->Release();
                if (e.instance)
                    e.instance->Release();
            }
        }
    } g{snap};
    for (const auto& e : snap) {
        if (!e.instance || !e.fnThink)
            continue;
        GuardScope gs(*this);
        asIScriptObject* objPtr = e.instance;
        ExecutionResult res = m_pool.ExecuteFunction(*e.fnThink, e.moduleId, false,
                                                     [objPtr](asIScriptContext& ctx) { ctx.SetObject(objPtr); });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][hud:" + e.name + ":Think] " + res.diagnostic);
        }
    }
}

void ClientScriptRuntime::DispatchHudElementsReset() {
    std::vector<ReplacedHudEntry> snap = m_replacedHud;
    for (auto& e : snap) {
        if (e.instance)
            e.instance->AddRef();
        if (e.fnReset)
            e.fnReset->AddRef();
    }
    struct Guard {
        std::vector<ReplacedHudEntry>& items;
        ~Guard() noexcept {
            for (auto& e : items) {
                if (e.fnReset)
                    e.fnReset->Release();
                if (e.instance)
                    e.instance->Release();
            }
        }
    } g{snap};
    for (const auto& e : snap) {
        if (!e.instance || !e.fnReset)
            continue;
        GuardScope gs(*this);
        asIScriptObject* objPtr = e.instance;
        ExecutionResult res = m_pool.ExecuteFunction(*e.fnReset, e.moduleId, false,
                                                     [objPtr](asIScriptContext& ctx) { ctx.SetObject(objPtr); });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][hud:" + e.name + ":Reset] " + res.diagnostic);
        }
    }
}

void ClientScriptRuntime::DispatchHudElementsDraw(float time) {
    std::vector<ReplacedHudEntry> snap = m_replacedHud;
    for (auto& e : snap) {
        if (e.instance)
            e.instance->AddRef();
        if (e.fnDraw)
            e.fnDraw->AddRef();
    }
    struct Guard {
        std::vector<ReplacedHudEntry>& items;
        ~Guard() noexcept {
            for (auto& e : items) {
                if (e.fnDraw)
                    e.fnDraw->Release();
                if (e.instance)
                    e.instance->Release();
            }
        }
    } g{snap};
    for (const auto& e : snap) {
        if (!e.instance || !e.fnDraw)
            continue;
        GuardScope gs(*this);
        asIScriptObject* objPtr = e.instance;
        ExecutionResult res =
            m_pool.ExecuteFunction(*e.fnDraw, e.moduleId, false, [objPtr, time](asIScriptContext& ctx) {
                ctx.SetObject(objPtr);
                ctx.SetArgFloat(0, time);
            });
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[cl_as][hud:" + e.name + ":Draw] " + res.diagnostic);
        }
    }
}

void ClientScriptRuntime::SyncBudgetFromHost() noexcept {
    if (m_host != nullptr) {
        m_pool.UpdateBudget(m_host->GetBudgetMs(), m_host->GetBudgetSteps());
    }
}

} // namespace hl::scripting::client
