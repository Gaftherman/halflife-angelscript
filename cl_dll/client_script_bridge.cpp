#ifdef HL_ENABLE_CLIENT_SCRIPTING

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

#include "scripting/client/ClientScriptRuntime.h"
#include "scripting/client/IClientHost.h"

#include "hud.h"
#include "cl_util.h"
#include "cvardef.h"
#include "const.h"
#include "cl_entity.h"
#include "ref_params.h"
#include "usercmd.h"
#include "event_args.h"
#include "event_api.h"
#include "r_efx.h"
#include "dlight.h"
#include "triangleapi.h"
#include "pmtrace.h"
#include "client_script_bridge.h"

#ifdef FillRGBA
#undef FillRGBA
#endif
#ifdef PlaySound
#undef PlaySound
#endif
#ifdef CenterPrint
#undef CenterPrint
#endif
#ifdef ServerCmd
#undef ServerCmd
#endif
#ifdef AngleVectors
#undef AngleVectors
#endif
#ifdef DotProduct
#undef DotProduct
#endif
#ifdef fabs
#undef fabs
#endif
#ifdef SPR_Load
#undef SPR_Load
#endif
#ifdef SPR_Set
#undef SPR_Set
#endif
#ifdef SPR_Frames
#undef SPR_Frames
#endif
#ifdef SPR_GetList
#undef SPR_GetList
#endif
#ifdef SPR_Draw
#undef SPR_Draw
#endif
#ifdef SPR_DrawHoles
#undef SPR_DrawHoles
#endif
#ifdef SPR_DrawAdditive
#undef SPR_DrawAdditive
#endif
#ifdef SPR_EnableScissor
#undef SPR_EnableScissor
#endif
#ifdef SPR_DisableScissor
#undef SPR_DisableScissor
#endif

extern void EV_MuzzleFlash(void);
extern void V_PunchAxis(int axis, float punch);
extern void EV_EjectBrass(float* origin, float* velocity, float rotation, int model, int soundtype);

namespace hl::scripting::client_bridge_detail {

cvar_t* g_clAsEnable = nullptr;
cvar_t* g_clAsJitMode = nullptr;
cvar_t* g_clAsBudgetMs = nullptr;
cvar_t* g_clAsBudgetSteps = nullptr;

using hl::scripting::Vec3Value;
using hl::scripting::client::ClientEntityView;
using hl::scripting::client::ClientEventArgs;
using hl::scripting::client::ClientPmTrace;
using hl::scripting::client::ClientRect;
using hl::scripting::client::ClientRefParams;
using hl::scripting::client::ClientScreenInfo;
using hl::scripting::client::ClientScriptRuntime;
using hl::scripting::client::ClientUserCmd;
using hl::scripting::client::HudElementId;

constexpr std::size_t kMaxDynamicUserMsgs = 128;
constexpr std::size_t kMaxEventSlots = 64;

using MsgFn = int (*)(const char*, int, void*);
using EventFn = void (*)(struct event_args_s*);

struct UserMsgSlot {
    bool used = false;
    std::string name;
    MsgFn stockFn = nullptr;
};

struct EventSlot {
    bool used = false;
    bool registeredWithEngine = false;
    std::string name;
    void (*stockFn)(struct event_args_s*) = nullptr;
};

std::array<UserMsgSlot, kMaxDynamicUserMsgs> g_userMsgSlots{};
std::array<EventSlot, kMaxEventSlots> g_eventSlots{};

int DispatchMsgSlot(std::size_t idx, const char* pszName, int iSize, void* pbuf);
void DispatchEventSlot(std::size_t idx, struct event_args_s* args);

template <std::size_t N> int MsgTrampFn(const char* n, int s, void* b) {
    return DispatchMsgSlot(N, n, s, b);
}

template <std::size_t N> void EventTrampFn(struct event_args_s* a) {
    DispatchEventSlot(N, a);
}

template <std::size_t... Is> constexpr std::array<MsgFn, sizeof...(Is)> MakeMsgTramps(std::index_sequence<Is...>) {
    return {&MsgTrampFn<Is>...};
}

template <std::size_t... Is> constexpr std::array<EventFn, sizeof...(Is)> MakeEventTramps(std::index_sequence<Is...>) {
    return {&EventTrampFn<Is>...};
}

constexpr auto kMsgTramps = MakeMsgTramps(std::make_index_sequence<kMaxDynamicUserMsgs>{});
constexpr auto kEventTramps = MakeEventTramps(std::make_index_sequence<kMaxEventSlots>{});

std::string NormalizeMapName(const char* rawLevel) {
    if (rawLevel == nullptr || rawLevel[0] == '\0') {
        return "";
    }
    std::string s(rawLevel);
    if (s.rfind("maps/", 0) == 0 || s.rfind("maps\\", 0) == 0) {
        s.erase(0, 5);
    }
    const std::size_t dot = s.rfind(".bsp");
    if (dot != std::string::npos && dot + 4 == s.size()) {
        s.erase(dot);
    }
    return s;
}

void CopyToArr(const Vec3Value& v, float out[3]) noexcept {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}

Vec3Value FromArr(const float in[3]) noexcept {
    return {in[0], in[1], in[2]};
}

class GoldSrcClientHost final : public hl::scripting::client::IClientHost {
public:
    void LogInfo(const std::string& message) noexcept override {
        ConsolePrint(message + "\n");
    }

    void LogWarning(const std::string& message) noexcept override {
        ConsolePrint("[WARN] " + message + "\n");
    }

    void LogError(const std::string& message) noexcept override {
        ConsolePrint("[ERR] " + message + "\n");
    }

    std::string GetGameDir() const override {
        const char* dir = gEngfuncs.pfnGetGameDirectory ? gEngfuncs.pfnGetGameDirectory() : nullptr;
        return dir != nullptr ? std::string(dir) : std::string("valve");
    }

    std::string GetMapName() const override {
        const char* lvl = gEngfuncs.pfnGetLevelName ? gEngfuncs.pfnGetLevelName() : nullptr;
        return NormalizeMapName(lvl);
    }

    float GetTime() const noexcept override {
        return gEngfuncs.GetClientTime ? gEngfuncs.GetClientTime() : 0.0f;
    }

    int GetScreenWidth() const noexcept override {
        SCREENINFO scr{};
        scr.iSize = sizeof(SCREENINFO);
        if (gEngfuncs.pfnGetScreenInfo && gEngfuncs.pfnGetScreenInfo(&scr)) {
            return scr.iWidth;
        }
        return 0;
    }

    int GetScreenHeight() const noexcept override {
        SCREENINFO scr{};
        scr.iSize = sizeof(SCREENINFO);
        if (gEngfuncs.pfnGetScreenInfo && gEngfuncs.pfnGetScreenInfo(&scr)) {
            return scr.iHeight;
        }
        return 0;
    }

    bool IsRuntimeEnabled() const noexcept override {
        return g_clAsEnable != nullptr && g_clAsEnable->value >= 0.5f;
    }

    int GetJitMode() const noexcept override {
#ifdef HL_ENABLE_JIT
        if (g_clAsJitMode == nullptr) {
            return 1;
        }
        const int mode = static_cast<int>(g_clAsJitMode->value);
        return mode < 0 ? 0 : (mode > 3 ? 3 : mode);
#else
        return 0;
#endif
    }

    int GetBudgetMs() const noexcept override {
        return g_clAsBudgetMs != nullptr ? static_cast<int>(g_clAsBudgetMs->value) : 5;
    }

    std::uint64_t GetBudgetSteps() const noexcept override {
        if (g_clAsBudgetSteps == nullptr || g_clAsBudgetSteps->value < 1.0f) {
            return 100000;
        }
        return static_cast<std::uint64_t>(g_clAsBudgetSteps->value);
    }

    float GetCvarFloat(const std::string& name) const noexcept override {
        if (gEngfuncs.pfnGetCvarFloat == nullptr || name.empty()) {
            return 0.0f;
        }
        return gEngfuncs.pfnGetCvarFloat(const_cast<char*>(name.c_str()));
    }

    std::string GetCvarString(const std::string& name) const override {
        if (gEngfuncs.pfnGetCvarString == nullptr || name.empty()) {
            return "";
        }
        const char* val = gEngfuncs.pfnGetCvarString(const_cast<char*>(name.c_str()));
        return val != nullptr ? std::string(val) : std::string();
    }

    void ConsolePrint(const std::string& text) noexcept override {
        if (gEngfuncs.pfnConsolePrint != nullptr) {
            gEngfuncs.pfnConsolePrint(text.c_str());
        }
    }

    void PlaySound(const std::string& soundPath, float volume) noexcept override {
        if (gEngfuncs.pfnPlaySoundByName != nullptr && !soundPath.empty()) {
            gEngfuncs.pfnPlaySoundByName(const_cast<char*>(soundPath.c_str()), volume);
        }
    }

    void DrawString(int x, int y, const std::string& text, int r, int g, int b) noexcept override {
        if (gEngfuncs.pfnDrawString != nullptr && !text.empty()) {
            gEngfuncs.pfnDrawString(x, y, text.c_str(), r, g, b);
        }
    }

    void FillRGBA(int x, int y, int w, int h, int r, int g, int b, int a) noexcept override {
        if (gEngfuncs.pfnFillRGBA != nullptr) {
            gEngfuncs.pfnFillRGBA(x, y, w, h, r, g, b, a);
        }
    }

    void ClientCmd(const std::string& cmd) noexcept override {
        if (gEngfuncs.pfnClientCmd != nullptr && !cmd.empty()) {
            gEngfuncs.pfnClientCmd(const_cast<char*>(cmd.c_str()));
        }
    }

    void ServerCmd(const std::string& cmd) noexcept override {
        if (gEngfuncs.pfnServerCmd != nullptr && !cmd.empty()) {
            gEngfuncs.pfnServerCmd(const_cast<char*>(cmd.c_str()));
        }
    }

    void CenterPrint(const std::string& text) noexcept override {
        if (gEngfuncs.pfnCenterPrint != nullptr && !text.empty()) {
            gEngfuncs.pfnCenterPrint(text.c_str());
        }
    }

    float RandomFloat(float low, float high) noexcept override {
        return gEngfuncs.pfnRandomFloat ? gEngfuncs.pfnRandomFloat(low, high) : low;
    }

    int RandomLong(int low, int high) noexcept override {
        return gEngfuncs.pfnRandomLong ? gEngfuncs.pfnRandomLong(low, high) : low;
    }

    int GetLocalPlayerIndex() const noexcept override {
        cl_entity_t* local = gEngfuncs.GetLocalPlayer ? gEngfuncs.GetLocalPlayer() : nullptr;
        return local != nullptr ? local->index : 0;
    }

    int SprLoad(const std::string& name) noexcept override {
        return (gEngfuncs.pfnSPR_Load && !name.empty()) ? gEngfuncs.pfnSPR_Load(name.c_str()) : 0;
    }
    int SprFrames(int h) noexcept override {
        return gEngfuncs.pfnSPR_Frames ? gEngfuncs.pfnSPR_Frames(h) : 0;
    }
    int SprHeight(int h, int f) noexcept override {
        return gEngfuncs.pfnSPR_Height ? gEngfuncs.pfnSPR_Height(h, f) : 0;
    }
    int SprWidth(int h, int f) noexcept override {
        return gEngfuncs.pfnSPR_Width ? gEngfuncs.pfnSPR_Width(h, f) : 0;
    }
    void SprSet(int h, int r, int g, int b) noexcept override {
        if (gEngfuncs.pfnSPR_Set)
            gEngfuncs.pfnSPR_Set(h, r, g, b);
    }
    void SprDraw(int f, int x, int y, const ClientRect* rc) noexcept override {
        if (!gEngfuncs.pfnSPR_Draw)
            return;
        if (rc != nullptr) {
            wrect_t w{rc->left, rc->right, rc->top, rc->bottom};
            gEngfuncs.pfnSPR_Draw(f, x, y, &w);
        } else {
            gEngfuncs.pfnSPR_Draw(f, x, y, nullptr);
        }
    }
    void SprDrawHoles(int f, int x, int y, const ClientRect* rc) noexcept override {
        if (!gEngfuncs.pfnSPR_DrawHoles)
            return;
        if (rc != nullptr) {
            wrect_t w{rc->left, rc->right, rc->top, rc->bottom};
            gEngfuncs.pfnSPR_DrawHoles(f, x, y, &w);
        } else {
            gEngfuncs.pfnSPR_DrawHoles(f, x, y, nullptr);
        }
    }
    void SprDrawAdditive(int f, int x, int y, const ClientRect* rc) noexcept override {
        if (!gEngfuncs.pfnSPR_DrawAdditive)
            return;
        if (rc != nullptr) {
            wrect_t w{rc->left, rc->right, rc->top, rc->bottom};
            gEngfuncs.pfnSPR_DrawAdditive(f, x, y, &w);
        } else {
            gEngfuncs.pfnSPR_DrawAdditive(f, x, y, nullptr);
        }
    }
    void SprEnableScissor(int x, int y, int w, int h) noexcept override {
        if (gEngfuncs.pfnSPR_EnableScissor)
            gEngfuncs.pfnSPR_EnableScissor(x, y, w, h);
    }
    void SprDisableScissor() noexcept override {
        if (gEngfuncs.pfnSPR_DisableScissor)
            gEngfuncs.pfnSPR_DisableScissor();
    }

    int HudGetSpriteIndex(const std::string& name) const noexcept override {
        return name.empty() ? -1 : gHUD.GetSpriteIndex(name.c_str());
    }
    int HudGetSprite(int idx) const noexcept override {
        return gHUD.GetSprite(idx);
    }
    bool HudGetSpriteRect(int idx, ClientRect& outRc) const noexcept override {
        if (idx < 0)
            return false;
        const wrect_t& w = gHUD.GetSpriteRect(idx);
        outRc = {w.left, w.right, w.top, w.bottom};
        return true;
    }
    int HudDrawNumber(int x, int y, int flags, int num, int r, int g, int b) noexcept override {
        return gHUD.DrawHudNumber(x, y, flags, num, r, g, b);
    }
    ClientScreenInfo HudGetScreenInfo() const noexcept override {
        ClientScreenInfo info;
        info.iSize = static_cast<int>(sizeof(ClientScreenInfo));
        info.iWidth = gHUD.m_scrinfo.iWidth;
        info.iHeight = gHUD.m_scrinfo.iHeight;
        info.iFlags = gHUD.m_scrinfo.iFlags;
        info.iCharHeight = gHUD.m_scrinfo.iCharHeight;
        return info;
    }
    float HudGetTime() const noexcept override {
        return gHUD.m_flTime;
    }
    float HudGetOldTime() const noexcept override {
        return gHUD.m_fOldTime;
    }
    double HudGetTimeDelta() const noexcept override {
        return gHUD.m_flTimeDelta;
    }
    Vec3Value HudGetOrigin() const noexcept override {
        return {gHUD.m_vecOrigin.x, gHUD.m_vecOrigin.y, gHUD.m_vecOrigin.z};
    }
    Vec3Value HudGetAngles() const noexcept override {
        return {gHUD.m_vecAngles.x, gHUD.m_vecAngles.y, gHUD.m_vecAngles.z};
    }
    int HudGetKeyBits() const noexcept override {
        return gHUD.m_iKeyBits;
    }
    int HudGetHideHudDisplay() const noexcept override {
        return gHUD.m_iHideHUDDisplay;
    }
    int HudGetFov() const noexcept override {
        return gHUD.m_iFOV;
    }
    int HudGetTeamplay() const noexcept override {
        return gHUD.m_Teamplay;
    }
    int HudGetRes() const noexcept override {
        return gHUD.m_iRes;
    }
    int HudGetFontHeight() const noexcept override {
        return gHUD.m_iFontHeight;
    }
    int HudGetWeaponBits() const noexcept override {
        return gHUD.m_iWeaponBits;
    }
    int HudGetPlayerDead() const noexcept override {
        return gHUD.m_fPlayerDead;
    }
    int HudGetIntermission() const noexcept override {
        return gHUD.m_iIntermission;
    }
    int HudGetNumber0Sprite() const noexcept override {
        return gHUD.m_HUD_number_0;
    }
    int HudDrawString(int x, int y, int maxX, const std::string& str, int r, int g, int b) noexcept override {
        return gHUD.DrawHudString(x, y, maxX, const_cast<char*>(str.c_str()), r, g, b);
    }
    int HudDrawStringReverse(int xpos, int ypos, int minX, const std::string& str, int r, int g,
                             int b) noexcept override {
        return gHUD.DrawHudStringReverse(xpos, ypos, minX, const_cast<char*>(str.c_str()), r, g, b);
    }
    int HudDrawNumberString(int xpos, int ypos, int minX, int number, int r, int g, int b) noexcept override {
        return gHUD.DrawHudNumberString(xpos, ypos, minX, number, r, g, b);
    }
    int HudGetNumWidth(int number, int flags) const noexcept override {
        return gHUD.GetNumWidth(number, flags);
    }
    float HudGetSensitivity() const noexcept override {
        return gHUD.GetSensitivity();
    }

    void EfxMuzzleFlash(const Vec3Value& pos, int type) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_MuzzleFlash) {
            float p[3];
            CopyToArr(pos, p);
            gEngfuncs.pEfxAPI->R_MuzzleFlash(p, type);
        }
    }
    void EfxBulletImpactParticles(const Vec3Value& pos) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_BulletImpactParticles) {
            float p[3];
            CopyToArr(pos, p);
            gEngfuncs.pEfxAPI->R_BulletImpactParticles(p);
        }
    }
    void EfxSparkEffect(const Vec3Value& pos, int count, int vmin, int vmax) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_SparkEffect) {
            float p[3];
            CopyToArr(pos, p);
            gEngfuncs.pEfxAPI->R_SparkEffect(p, count, vmin, vmax);
        }
    }
    void EfxSparkShower(const Vec3Value& pos) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_SparkShower) {
            float p[3];
            CopyToArr(pos, p);
            gEngfuncs.pEfxAPI->R_SparkShower(p);
        }
    }
    void EfxBloodSprite(const Vec3Value& org, int colorIdx, int m1, int m2, float size) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_BloodSprite) {
            float p[3];
            CopyToArr(org, p);
            gEngfuncs.pEfxAPI->R_BloodSprite(p, colorIdx, m1, m2, size);
        }
    }
    void EfxExplosion(const Vec3Value& pos, int model, float scale, float fps, int flags) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_Explosion) {
            float p[3];
            CopyToArr(pos, p);
            gEngfuncs.pEfxAPI->R_Explosion(p, model, scale, fps, flags);
        }
    }
    void EfxParticleBurst(const Vec3Value& pos, int size, int color, float life) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_ParticleBurst) {
            float p[3];
            CopyToArr(pos, p);
            gEngfuncs.pEfxAPI->R_ParticleBurst(p, size, color, life);
        }
    }
    void EfxParticleLine(const Vec3Value& s, const Vec3Value& e, int r, int g, int b, float life) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_ParticleLine) {
            float ps[3], pe[3];
            CopyToArr(s, ps);
            CopyToArr(e, pe);
            gEngfuncs.pEfxAPI->R_ParticleLine(ps, pe, static_cast<unsigned char>(r), static_cast<unsigned char>(g),
                                              static_cast<unsigned char>(b), life);
        }
    }
    void EfxRocketTrail(const Vec3Value& s, const Vec3Value& e, int type) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_RocketTrail) {
            float ps[3], pe[3];
            CopyToArr(s, ps);
            CopyToArr(e, pe);
            gEngfuncs.pEfxAPI->R_RocketTrail(ps, pe, type);
        }
    }
    void EfxBlobExplosion(const Vec3Value& org) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_BlobExplosion) {
            float p[3];
            CopyToArr(org, p);
            gEngfuncs.pEfxAPI->R_BlobExplosion(p);
        }
    }
    void EfxLavaSplash(const Vec3Value& org) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_LavaSplash) {
            float p[3];
            CopyToArr(org, p);
            gEngfuncs.pEfxAPI->R_LavaSplash(p);
        }
    }
    void EfxRicochetSound(const Vec3Value& pos) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_RicochetSound) {
            float p[3];
            CopyToArr(pos, p);
            gEngfuncs.pEfxAPI->R_RicochetSound(p);
        }
    }
    void EfxBeamPoints(const Vec3Value& start, const Vec3Value& end, int modelIdx, float life, float width, float amp,
                       float brightness, float speed, int startFrame, float fps, float r, float g,
                       float b) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->R_BeamPoints) {
            float ps[3], pe[3];
            CopyToArr(start, ps);
            CopyToArr(end, pe);
            gEngfuncs.pEfxAPI->R_BeamPoints(ps, pe, modelIdx, life, width, amp, brightness, speed, startFrame, fps, r,
                                            g, b);
        }
    }
    void EfxAllocDlight(int key, const Vec3Value& org, float radius, int r, int g, int b, float die,
                        float decay) noexcept override {
        if (gEngfuncs.pEfxAPI && gEngfuncs.pEfxAPI->CL_AllocDlight) {
            dlight_t* dl = gEngfuncs.pEfxAPI->CL_AllocDlight(key);
            if (dl != nullptr) {
                CopyToArr(org, dl->origin);
                dl->radius = radius;
                dl->color.r = static_cast<byte>(r);
                dl->color.g = static_cast<byte>(g);
                dl->color.b = static_cast<byte>(b);
                dl->die = die;
                dl->decay = decay;
            }
        }
    }

    void EvPlaySound(int ent, const Vec3Value& origin, int channel, const std::string& sample, float volume, float attn,
                     int flags, int pitch) noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_PlaySound && !sample.empty()) {
            float o[3];
            CopyToArr(origin, o);
            gEngfuncs.pEventAPI->EV_PlaySound(ent, o, channel, sample.c_str(), volume, attn, flags, pitch);
        }
    }
    void EvStopSound(int ent, int channel, const std::string& sample) noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_StopSound && !sample.empty()) {
            gEngfuncs.pEventAPI->EV_StopSound(ent, channel, sample.c_str());
        }
    }
    int EvFindModelIndex(const std::string& model) const noexcept override {
        return (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_FindModelIndex && !model.empty())
                   ? gEngfuncs.pEventAPI->EV_FindModelIndex(model.c_str())
                   : 0;
    }
    int EvIsLocal(int playernum) const noexcept override {
        return (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_IsLocal) ? gEngfuncs.pEventAPI->EV_IsLocal(playernum)
                                                                        : 0;
    }
    int EvLocalPlayerDucking() const noexcept override {
        return (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_LocalPlayerDucking)
                   ? gEngfuncs.pEventAPI->EV_LocalPlayerDucking()
                   : 0;
    }
    Vec3Value EvLocalPlayerViewheight() const noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_LocalPlayerViewheight) {
            float vh[3] = {0.0f, 0.0f, 0.0f};
            gEngfuncs.pEventAPI->EV_LocalPlayerViewheight(vh);
            return FromArr(vh);
        }
        return {};
    }
    void EvWeaponAnimation(int seq, int body) noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_WeaponAnimation) {
            gEngfuncs.pEventAPI->EV_WeaponAnimation(seq, body);
        }
    }
    void EvSetUpPlayerPrediction(int dopred, int bIncludeLocal) noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_SetUpPlayerPrediction) {
            gEngfuncs.pEventAPI->EV_SetUpPlayerPrediction(dopred, bIncludeLocal);
        }
    }
    void EvPushPMStates() noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_PushPMStates) {
            gEngfuncs.pEventAPI->EV_PushPMStates();
        }
    }
    void EvPopPMStates() noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_PopPMStates) {
            gEngfuncs.pEventAPI->EV_PopPMStates();
        }
    }
    void EvSetSolidPlayers(int playernum) noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_SetSolidPlayers) {
            gEngfuncs.pEventAPI->EV_SetSolidPlayers(playernum);
        }
    }
    void EvSetTraceHull(int hull) noexcept override {
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_SetTraceHull) {
            gEngfuncs.pEventAPI->EV_SetTraceHull(hull);
        }
    }
    void EvPlayerTrace(const Vec3Value& start, const Vec3Value& end, int traceFlags, int ignorePe,
                       ClientPmTrace& outTrace) noexcept override {
        outTrace = ClientPmTrace{};
        if (gEngfuncs.pEventAPI && gEngfuncs.pEventAPI->EV_PlayerTrace) {
            float ps[3], pe[3];
            CopyToArr(start, ps);
            CopyToArr(end, pe);
            pmtrace_t tr{};
            gEngfuncs.pEventAPI->EV_PlayerTrace(ps, pe, traceFlags, ignorePe, &tr);
            outTrace.allsolid = tr.allsolid;
            outTrace.startsolid = tr.startsolid;
            outTrace.inopen = tr.inopen;
            outTrace.inwater = tr.inwater;
            outTrace.fraction = tr.fraction;
            outTrace.endpos = FromArr(tr.endpos);
            outTrace.plane_normal = FromArr(tr.plane.normal);
            outTrace.plane_dist = tr.plane.dist;
            outTrace.ent = tr.ent;
            outTrace.deltavelocity = FromArr(tr.deltavelocity);
            outTrace.hitgroup = tr.hitgroup;
        }
    }
    void EvMuzzleFlash() noexcept override {
        EV_MuzzleFlash();
    }
    void EvPunchAxis(int axis, float punch) noexcept override {
        V_PunchAxis(axis, punch);
    }
    void EvEjectBrass(const Vec3Value& origin, const Vec3Value& velocity, float rotation, int model,
                      int soundType) noexcept override {
        float o[3], v[3];
        CopyToArr(origin, o);
        CopyToArr(velocity, v);
        EV_EjectBrass(o, v, rotation, model, soundType);
    }

    bool RegisterNativeUserMsgHook(const std::string& msgName) override {
        for (const auto& s : g_userMsgSlots) {
            if (s.used && s.name == msgName)
                return true;
        }
        if (gEngfuncs.pfnHookUserMsg == nullptr)
            return false;
        for (std::size_t i = 0; i < kMaxDynamicUserMsgs; ++i) {
            if (!g_userMsgSlots[i].used) {
                g_userMsgSlots[i].used = true;
                g_userMsgSlots[i].name = msgName;
                g_userMsgSlots[i].stockFn = nullptr;
                gEngfuncs.pfnHookUserMsg(const_cast<char*>(g_userMsgSlots[i].name.c_str()), kMsgTramps[i]);
                return true;
            }
        }
        return false;
    }

    bool RegisterNativeEventHook(const std::string& eventName) override {
        for (std::size_t i = 0; i < kMaxEventSlots; ++i) {
            if (g_eventSlots[i].used && g_eventSlots[i].name == eventName)
                return true;
        }
        if (gEngfuncs.pfnHookEvent == nullptr)
            return false;
        for (std::size_t i = 0; i < kMaxEventSlots; ++i) {
            if (!g_eventSlots[i].used) {
                g_eventSlots[i].used = true;
                g_eventSlots[i].name = eventName;
                g_eventSlots[i].registeredWithEngine = true;
                gEngfuncs.pfnHookEvent(const_cast<char*>(g_eventSlots[i].name.c_str()), kEventTramps[i]);
                return true;
            }
        }
        return false;
    }

    void TriRenderMode(int mode) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->RenderMode)
            gEngfuncs.pTriAPI->RenderMode(mode);
    }
    void TriBegin(int prim) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->Begin)
            gEngfuncs.pTriAPI->Begin(prim);
    }
    void TriEnd() noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->End)
            gEngfuncs.pTriAPI->End();
    }
    void TriColor4f(float r, float g, float b, float a) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->Color4f)
            gEngfuncs.pTriAPI->Color4f(r, g, b, a);
    }
    void TriColor4ub(int r, int g, int b, int a) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->Color4ub)
            gEngfuncs.pTriAPI->Color4ub(static_cast<unsigned char>(r), static_cast<unsigned char>(g),
                                        static_cast<unsigned char>(b), static_cast<unsigned char>(a));
    }
    void TriTexCoord2f(float u, float v) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->TexCoord2f)
            gEngfuncs.pTriAPI->TexCoord2f(u, v);
    }
    void TriVertex3f(float x, float y, float z) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->Vertex3f)
            gEngfuncs.pTriAPI->Vertex3f(x, y, z);
    }
    void TriBrightness(float b) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->Brightness)
            gEngfuncs.pTriAPI->Brightness(b);
    }
    void TriCullFace(int style) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->CullFace)
            gEngfuncs.pTriAPI->CullFace(static_cast<TRICULLSTYLE>(style));
    }
    int TriWorldToScreen(const Vec3Value& world, Vec3Value& outScreen) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->WorldToScreen) {
            float pw[3], ps[3] = {0.0f, 0.0f, 0.0f};
            CopyToArr(world, pw);
            const int clipped = gEngfuncs.pTriAPI->WorldToScreen(pw, ps);
            outScreen = FromArr(ps);
            return clipped;
        }
        outScreen = {};
        return 1;
    }
    void TriFog(const Vec3Value& color, float start, float end, int on) noexcept override {
        if (gEngfuncs.pTriAPI && gEngfuncs.pTriAPI->Fog) {
            float c[3];
            CopyToArr(color, c);
            gEngfuncs.pTriAPI->Fog(c, start, end, on);
        }
    }
};

GoldSrcClientHost g_clientHost;
ClientScriptRuntime g_clientRuntime;
bool g_cvarsRegistered = false;

int DispatchMsgSlot(std::size_t idx, const char* pszName, int iSize, void* pbuf) {
    if (idx >= kMaxDynamicUserMsgs || !g_userMsgSlots[idx].used)
        return 0;
    const char* n = (pszName != nullptr && pszName[0] != '\0') ? pszName : g_userMsgSlots[idx].name.c_str();
    if (g_clientRuntime.IsInitialized() && g_clientRuntime.DispatchUserMessage(n, pbuf, iSize) != 0) {
        return 1;
    }
    if (g_userMsgSlots[idx].stockFn != nullptr) {
        return g_userMsgSlots[idx].stockFn(pszName, iSize, pbuf);
    }
    return 0;
}

void DispatchEventSlot(std::size_t idx, struct event_args_s* args) {
    if (idx >= kMaxEventSlots || !g_eventSlots[idx].used)
        return;
    bool handled = false;
    if (g_clientRuntime.IsInitialized() && args != nullptr) {
        ClientEventArgs ea{};
        ea.flags = args->flags;
        ea.entindex = args->entindex;
        ea.origin = FromArr(args->origin);
        ea.angles = FromArr(args->angles);
        ea.velocity = FromArr(args->velocity);
        ea.ducking = args->ducking;
        ea.fparam1 = args->fparam1;
        ea.fparam2 = args->fparam2;
        ea.iparam1 = args->iparam1;
        ea.iparam2 = args->iparam2;
        ea.bparam1 = args->bparam1;
        ea.bparam2 = args->bparam2;
        handled = g_clientRuntime.DispatchEvent(g_eventSlots[idx].name, ea);
    }
    if (!handled && g_eventSlots[idx].stockFn != nullptr) {
        g_eventSlots[idx].stockFn(args);
    }
}

void CmdClAsStatus() {
    g_clientHost.ConsolePrint(g_clientRuntime.FormatStatus() + "\n");
}

void CmdClAsJitStatus() {
    g_clientHost.ConsolePrint(g_clientRuntime.FormatJitStatus() + "\n");
}

void CmdClAsReload() {
    std::string err;
    if (!g_clientRuntime.ReloadAll(err)) {
        g_clientHost.LogError("[cl_as] reload failed: " + err);
    } else {
        g_clientHost.LogInfo("[cl_as] reload completed");
    }
}

void CmdClAsProfile() {
    if (gEngfuncs.Cmd_Argc && gEngfuncs.Cmd_Argc() >= 2 && gEngfuncs.Cmd_Argv) {
        const char* arg = gEngfuncs.Cmd_Argv(1);
        if (arg != nullptr && std::strcmp(arg, "reset") == 0) {
            g_clientRuntime.ResetProfileSamples();
            g_clientHost.ConsolePrint("[cl_as] profile samples reset\n");
            return;
        }
        if (arg != nullptr && std::strcmp(arg, "ns") == 0) {
            g_clientHost.ConsolePrint(g_clientRuntime.GetContextPool().FormatProfileReportNs("[cl_as]") + "\n");
            return;
        }
    }
    g_clientHost.ConsolePrint(g_clientRuntime.FormatProfileReport() + "\n");
}

void CmdClAsDefs() {
    g_clientHost.ConsolePrint(g_clientRuntime.GetDefs().FormatSummary() + "\n");
}

void CmdClAsCmd() {
    if (gEngfuncs.Cmd_Argc == nullptr || gEngfuncs.Cmd_Argv == nullptr || gEngfuncs.Cmd_Argc() < 2) {
        g_clientHost.ConsolePrint("[cl_as] usage: cl_as_cmd <command>\n");
        return;
    }
    const char* name = gEngfuncs.Cmd_Argv(1);
    if (name == nullptr || name[0] == '\0') {
        g_clientHost.ConsolePrint("[cl_as] usage: cl_as_cmd <command>\n");
        return;
    }
    std::string err;
    if (!g_clientRuntime.ExecuteCommand(name, err)) {
        g_clientHost.LogError("[cl_as] cmd failed: " + err);
    }
}

} // namespace hl::scripting::client_bridge_detail
using namespace hl::scripting::client_bridge_detail;

void HL_ClientScript_Initialize() {
    g_clientRuntime.AttachHost(g_clientHost);
    if (!g_cvarsRegistered && gEngfuncs.pfnRegisterVariable != nullptr) {
        g_cvarsRegistered = true;
        g_clAsEnable = gEngfuncs.pfnRegisterVariable(const_cast<char*>("cl_as_enable"), const_cast<char*>("0"), 0);
        g_clAsJitMode = gEngfuncs.pfnRegisterVariable(const_cast<char*>("cl_as_jit_mode"), const_cast<char*>("1"), 0);
        g_clAsBudgetMs = gEngfuncs.pfnRegisterVariable(const_cast<char*>("cl_as_budget_ms"), const_cast<char*>("5"), 0);
        g_clAsBudgetSteps =
            gEngfuncs.pfnRegisterVariable(const_cast<char*>("cl_as_budget_steps"), const_cast<char*>("100000"), 0);
        if (gEngfuncs.pfnAddCommand != nullptr) {
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_status"), CmdClAsStatus);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_jit_status"), CmdClAsJitStatus);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_reload"), CmdClAsReload);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_profile"), CmdClAsProfile);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_defs"), CmdClAsDefs);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_cmd"), CmdClAsCmd);
        }
    }
}

void HL_ClientScript_HudInit() {
    std::string err;
    if (!g_clientRuntime.EnsureInitialized(err) && !err.empty()) {
        g_clientHost.LogError("[cl_as] HudInit failed: " + err);
    }
}

void HL_ClientScript_VidInit() {
    g_clientRuntime.OnVidInit();
    g_clientRuntime.OnMapChanged(g_clientHost.GetMapName(), true);
}

void HL_ClientScript_HudThink() {
    g_clientRuntime.OnHudThink();
}

void HL_ClientScript_Reset() {
    g_clientRuntime.OnHudReset();
}

void HL_ClientScript_Redraw(float time, int intermission) {
    if (gHUD.m_pCvarDraw != nullptr && gHUD.m_pCvarDraw->value == 0.0f) {
        return;
    }
    if ((gHUD.m_iHideHUDDisplay & HIDEHUD_ALL) != 0) {
        return;
    }
    g_clientRuntime.OnRedraw(time, intermission);
}

void HL_ClientScript_Frame(double time) {
    const std::string map = g_clientHost.GetMapName();
    if (g_clientHost.IsRuntimeEnabled() && !g_clientRuntime.IsInitialized()) {
        std::string err;
        if (!g_clientRuntime.EnsureInitialized(err) && !err.empty()) {
            g_clientHost.LogError("[cl_as] Frame init failed: " + err);
        }
    }
    if (g_clientRuntime.IsInitialized() && map != g_clientRuntime.GetCurrentMap()) {
        g_clientRuntime.OnMapChanged(map);
    }
    g_clientRuntime.OnFrame(time);
}

void HL_ClientScript_Shutdown() {
    g_clientRuntime.Shutdown();
}

void HL_ClientScript_CalcRefdef(struct ref_params_s* pparams) {
    if (pparams == nullptr || !g_clientRuntime.IsInitialized())
        return;
    ClientRefParams rp{};
    rp.vieworg = FromArr(pparams->vieworg);
    rp.viewangles = FromArr(pparams->viewangles);
    rp.forward = FromArr(pparams->forward);
    rp.right = FromArr(pparams->right);
    rp.up = FromArr(pparams->up);
    rp.frametime = pparams->frametime;
    rp.time = pparams->time;
    rp.intermission = pparams->intermission;
    rp.paused = pparams->paused;
    rp.spectator = pparams->spectator;
    rp.onground = pparams->onground;
    rp.waterlevel = pparams->waterlevel;
    rp.simvel = FromArr(pparams->simvel);
    rp.simorg = FromArr(pparams->simorg);
    rp.viewheight = FromArr(pparams->viewheight);
    rp.idealpitch = pparams->idealpitch;
    rp.cl_viewangles = FromArr(pparams->cl_viewangles);
    rp.health = pparams->health;
    rp.crosshairangle = FromArr(pparams->crosshairangle);
    rp.viewsize = pparams->viewsize;
    rp.punchangle = FromArr(pparams->punchangle);
    rp.maxclients = pparams->maxclients;
    rp.viewentity = pparams->viewentity;
    rp.playernum = pparams->playernum;
    rp.max_entities = pparams->max_entities;
    rp.demoplayback = pparams->demoplayback;
    rp.hardware = pparams->hardware;
    rp.smoothing = pparams->smoothing;
    rp.nextView = pparams->nextView;
    rp.onlyClientDraw = pparams->onlyClientDraw;

    g_clientRuntime.OnCalcRefdef(rp);

    CopyToArr(rp.vieworg, pparams->vieworg);
    CopyToArr(rp.viewangles, pparams->viewangles);
    CopyToArr(rp.forward, pparams->forward);
    CopyToArr(rp.right, pparams->right);
    CopyToArr(rp.up, pparams->up);
    CopyToArr(rp.punchangle, pparams->punchangle);
    CopyToArr(rp.crosshairangle, pparams->crosshairangle);
    pparams->viewsize = rp.viewsize;
    pparams->nextView = rp.nextView;
    pparams->onlyClientDraw = rp.onlyClientDraw;
}

void HL_ClientScript_CreateMove(float frametime, struct usercmd_s* cmd, int active) {
    if (cmd == nullptr || !g_clientRuntime.IsInitialized())
        return;
    ClientUserCmd uc{};
    uc.lerp_msec = cmd->lerp_msec;
    uc.msec = cmd->msec;
    uc.viewangles = FromArr(cmd->viewangles);
    uc.forwardmove = cmd->forwardmove;
    uc.sidemove = cmd->sidemove;
    uc.upmove = cmd->upmove;
    uc.lightlevel = cmd->lightlevel;
    uc.buttons = cmd->buttons;
    uc.impulse = cmd->impulse;
    uc.weaponselect = cmd->weaponselect;
    uc.impact_index = cmd->impact_index;
    uc.impact_position = FromArr(cmd->impact_position);

    g_clientRuntime.OnCreateMove(frametime, uc, active);

    cmd->lerp_msec = static_cast<short>(uc.lerp_msec);
    cmd->msec = static_cast<byte>(uc.msec);
    CopyToArr(uc.viewangles, cmd->viewangles);
    cmd->forwardmove = uc.forwardmove;
    cmd->sidemove = uc.sidemove;
    cmd->upmove = uc.upmove;
    cmd->buttons = static_cast<unsigned short>(uc.buttons);
    cmd->impulse = static_cast<byte>(uc.impulse);
    cmd->weaponselect = static_cast<byte>(uc.weaponselect);
}

int HL_ClientScript_AddEntity(int type, struct cl_entity_s* ent, const char* modelname) {
    if (ent == nullptr || !g_clientRuntime.IsInitialized())
        return 1;
    ClientEntityView ev{};
    ev.index = ent->index;
    ev.player = ent->player;
    ev.origin = FromArr(ent->origin);
    ev.angles = FromArr(ent->angles);
    ev.modelindex = ent->curstate.modelindex;
    ev.sequence = ent->curstate.sequence;
    ev.frame = ent->curstate.frame;
    ev.rendermode = ent->curstate.rendermode;
    ev.renderamt = ent->curstate.renderamt;
    ev.renderfx = ent->curstate.renderfx;
    ev.effects = ent->curstate.effects;
    ev.solid = ent->curstate.solid;
    ev.movetype = ent->curstate.movetype;

    const int keep = g_clientRuntime.OnAddEntity(type, ev, modelname != nullptr ? std::string(modelname) : "");

    CopyToArr(ev.origin, ent->origin);
    CopyToArr(ev.angles, ent->angles);
    ent->curstate.rendermode = ev.rendermode;
    ent->curstate.renderamt = ev.renderamt;
    ent->curstate.renderfx = ev.renderfx;
    ent->curstate.effects = ev.effects;
    return keep;
}

int HL_ClientScript_KeyEvent(int down, int keynum, const char* pszCurrentBinding) {
    if (!g_clientRuntime.IsInitialized())
        return 1;
    return g_clientRuntime.OnKeyEvent(down, keynum, pszCurrentBinding != nullptr ? std::string(pszCurrentBinding) : "");
}

void HL_ClientScript_RegisterStockUserMsg(const char* name, int (*stockFn)(const char*, int, void*)) {
    if (name == nullptr || name[0] == '\0' || gEngfuncs.pfnHookUserMsg == nullptr)
        return;
    for (std::size_t i = 0; i < kMaxDynamicUserMsgs; ++i) {
        if (g_userMsgSlots[i].used && g_userMsgSlots[i].name == name) {
            g_userMsgSlots[i].stockFn = stockFn;
            return;
        }
    }
    for (std::size_t i = 0; i < kMaxDynamicUserMsgs; ++i) {
        if (!g_userMsgSlots[i].used) {
            g_userMsgSlots[i].used = true;
            g_userMsgSlots[i].name = name;
            g_userMsgSlots[i].stockFn = stockFn;
            gEngfuncs.pfnHookUserMsg(const_cast<char*>(g_userMsgSlots[i].name.c_str()), kMsgTramps[i]);
            return;
        }
    }
    gEngfuncs.pfnHookUserMsg(const_cast<char*>(name), stockFn);
}

void HL_ClientScript_RegisterStockEvent(const char* name, void (*stockFn)(struct event_args_s*)) {
    if (name == nullptr || name[0] == '\0' || gEngfuncs.pfnHookEvent == nullptr)
        return;
    for (std::size_t i = 0; i < kMaxEventSlots; ++i) {
        if (g_eventSlots[i].used && g_eventSlots[i].name == name) {
            g_eventSlots[i].stockFn = stockFn;
            return;
        }
    }
    for (std::size_t i = 0; i < kMaxEventSlots; ++i) {
        if (!g_eventSlots[i].used) {
            g_eventSlots[i].used = true;
            g_eventSlots[i].name = name;
            g_eventSlots[i].stockFn = stockFn;
            g_eventSlots[i].registeredWithEngine = true;
            gEngfuncs.pfnHookEvent(const_cast<char*>(g_eventSlots[i].name.c_str()), kEventTramps[i]);
            return;
        }
    }
    gEngfuncs.pfnHookEvent(const_cast<char*>(name), stockFn);
}

int HL_ClientScript_IsHudElementReplaced(const void* hudElemPtr) {
    if (hudElemPtr == nullptr || !g_clientRuntime.IsInitialized())
        return 0;
#define HL_HUD_ELEM(enumName, memberName)                                                                              \
    if (hudElemPtr == static_cast<const void*>(&gHUD.memberName)) {                                                    \
        return g_clientRuntime.IsHudElementReplaced(HudElementId::enumName) ? 1 : 0;                                   \
    }
#include "scripting/client/hl1_hud_elements.def"
    return 0;
}

#endif
