#pragma once

#include <cstdint>
#include <string>

#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting::client {

struct ClientRect {
    int left = 0;
    int right = 0;
    int top = 0;
    int bottom = 0;
};

struct ClientScreenInfo {
    int iSize = static_cast<int>(sizeof(ClientScreenInfo));
    int iWidth = 0;
    int iHeight = 0;
    int iFlags = 0;
    int iCharHeight = 0;
};

struct ClientRefParams {
    Vec3Value vieworg{};
    Vec3Value viewangles{};
    Vec3Value forward{};
    Vec3Value right{};
    Vec3Value up{};
    float frametime = 0.0f;
    float time = 0.0f;
    int intermission = 0;
    int paused = 0;
    int spectator = 0;
    int onground = 0;
    int waterlevel = 0;
    Vec3Value simvel{};
    Vec3Value simorg{};
    Vec3Value viewheight{};
    float idealpitch = 0.0f;
    Vec3Value cl_viewangles{};
    int health = 0;
    Vec3Value crosshairangle{};
    float viewsize = 0.0f;
    Vec3Value punchangle{};
    int maxclients = 0;
    int viewentity = 0;
    int playernum = 0;
    int max_entities = 0;
    int demoplayback = 0;
    int hardware = 0;
    int smoothing = 0;
    int nextView = 0;
    int onlyClientDraw = 0;
};

struct ClientUserCmd {
    int lerp_msec = 0;
    int msec = 0;
    Vec3Value viewangles{};
    float forwardmove = 0.0f;
    float sidemove = 0.0f;
    float upmove = 0.0f;
    int lightlevel = 0;
    int buttons = 0;
    int impulse = 0;
    int weaponselect = 0;
    int impact_index = 0;
    Vec3Value impact_position{};
};

struct ClientEntityView {
    int index = 0;
    int player = 0;
    Vec3Value origin{};
    Vec3Value angles{};
    int modelindex = 0;
    int sequence = 0;
    float frame = 0.0f;
    int rendermode = 0;
    int renderamt = 0;
    int renderfx = 0;
    int effects = 0;
    int solid = 0;
    int movetype = 0;
};

struct ClientEventArgs {
    int flags = 0;
    int entindex = 0;
    Vec3Value origin{};
    Vec3Value angles{};
    Vec3Value velocity{};
    int ducking = 0;
    float fparam1 = 0.0f;
    float fparam2 = 0.0f;
    int iparam1 = 0;
    int iparam2 = 0;
    int bparam1 = 0;
    int bparam2 = 0;
};

struct ClientPmTrace {
    int allsolid = 0;
    int startsolid = 0;
    int inopen = 0;
    int inwater = 0;
    float fraction = 1.0f;
    Vec3Value endpos{};
    Vec3Value plane_normal{};
    float plane_dist = 0.0f;
    int ent = -1;
    Vec3Value deltavelocity{};
    int hitgroup = 0;
};

class IClientHost {
public:
    virtual ~IClientHost() = default;

    virtual void LogInfo(const std::string& message) noexcept = 0;
    virtual void LogWarning(const std::string& message) noexcept = 0;
    virtual void LogError(const std::string& message) noexcept = 0;

    virtual std::string GetGameDir() const = 0;
    virtual std::string GetMapName() const = 0;
    virtual float GetTime() const noexcept = 0;
    virtual int GetScreenWidth() const noexcept = 0;
    virtual int GetScreenHeight() const noexcept = 0;

    virtual bool IsRuntimeEnabled() const noexcept = 0;
    virtual int GetJitMode() const noexcept {
        return 1;
    }
    virtual int GetBudgetMs() const noexcept = 0;
    virtual std::uint64_t GetBudgetSteps() const noexcept = 0;

    virtual float GetCvarFloat(const std::string& name) const noexcept = 0;
    virtual std::string GetCvarString(const std::string& name) const = 0;
    virtual void ConsolePrint(const std::string& text) noexcept = 0;
    virtual void PlaySound(const std::string& soundPath, float volume) noexcept = 0;
    virtual void DrawString(int x, int y, const std::string& text, int r, int g, int b) noexcept = 0;
    virtual void FillRGBA(int x, int y, int w, int h, int r, int g, int b, int a) noexcept = 0;

    virtual void ClientCmd(const std::string&) noexcept {}
    virtual void ServerCmd(const std::string&) noexcept {}
    virtual void CenterPrint(const std::string&) noexcept {}
    virtual float RandomFloat(float low, float high) noexcept {
        return low;
    }
    virtual int RandomLong(int low, int high) noexcept {
        return low;
    }
    virtual int GetLocalPlayerIndex() const noexcept {
        return 0;
    }

    virtual int SprLoad(const std::string&) noexcept {
        return 0;
    }
    virtual int SprFrames(int) noexcept {
        return 0;
    }
    virtual int SprHeight(int, int) noexcept {
        return 0;
    }
    virtual int SprWidth(int, int) noexcept {
        return 0;
    }
    virtual void SprSet(int, int, int, int) noexcept {}
    virtual void SprDraw(int, int, int, const ClientRect*) noexcept {}
    virtual void SprDrawHoles(int, int, int, const ClientRect*) noexcept {}
    virtual void SprDrawAdditive(int, int, int, const ClientRect*) noexcept {}
    virtual void SprEnableScissor(int, int, int, int) noexcept {}
    virtual void SprDisableScissor() noexcept {}

    virtual int HudGetSpriteIndex(const std::string&) const noexcept {
        return -1;
    }
    virtual int HudGetSprite(int) const noexcept {
        return 0;
    }
    virtual bool HudGetSpriteRect(int, ClientRect&) const noexcept {
        return false;
    }
    virtual int HudDrawNumber(int, int, int, int, int, int, int) noexcept {
        return 0;
    }
    virtual ClientScreenInfo HudGetScreenInfo() const noexcept {
        ClientScreenInfo info;
        info.iWidth = GetScreenWidth();
        info.iHeight = GetScreenHeight();
        info.iCharHeight = 16;
        return info;
    }
    virtual float HudGetTime() const noexcept {
        return GetTime();
    }
    virtual float HudGetOldTime() const noexcept {
        return 0.0f;
    }
    virtual double HudGetTimeDelta() const noexcept {
        return 0.0;
    }
    virtual Vec3Value HudGetOrigin() const noexcept {
        return {};
    }
    virtual Vec3Value HudGetAngles() const noexcept {
        return {};
    }
    virtual int HudGetKeyBits() const noexcept {
        return 0;
    }
    virtual int HudGetHideHudDisplay() const noexcept {
        return 0;
    }
    virtual int HudGetFov() const noexcept {
        return 90;
    }
    virtual int HudGetTeamplay() const noexcept {
        return 0;
    }
    virtual int HudGetRes() const noexcept {
        return 640;
    }
    virtual int HudGetFontHeight() const noexcept {
        return 16;
    }
    virtual int HudGetWeaponBits() const noexcept {
        return 0;
    }
    virtual int HudGetPlayerDead() const noexcept {
        return 0;
    }
    virtual int HudGetIntermission() const noexcept {
        return 0;
    }
    virtual int HudGetNumber0Sprite() const noexcept {
        return 0;
    }
    virtual int HudDrawString(int x, int y, int, const std::string& str, int r, int g, int b) noexcept {
        DrawString(x, y, str, r, g, b);
        return x;
    }
    virtual int HudDrawStringReverse(int xpos, int ypos, int, const std::string& str, int r, int g, int b) noexcept {
        DrawString(xpos, ypos, str, r, g, b);
        return xpos;
    }
    virtual int HudDrawNumberString(int xpos, int ypos, int, int number, int r, int g, int b) noexcept {
        DrawString(xpos, ypos, std::to_string(number), r, g, b);
        return xpos;
    }
    virtual int HudGetNumWidth(int number, int) const noexcept {
        return static_cast<int>(std::to_string(number).size());
    }
    virtual float HudGetSensitivity() const noexcept {
        return 0.0f;
    }

    virtual void EfxMuzzleFlash(const Vec3Value&, int) noexcept {}
    virtual void EfxBulletImpactParticles(const Vec3Value&) noexcept {}
    virtual void EfxSparkEffect(const Vec3Value&, int, int, int) noexcept {}
    virtual void EfxSparkShower(const Vec3Value&) noexcept {}
    virtual void EfxBloodSprite(const Vec3Value&, int, int, int, float) noexcept {}
    virtual void EfxExplosion(const Vec3Value&, int, float, float, int) noexcept {}
    virtual void EfxParticleBurst(const Vec3Value&, int, int, float) noexcept {}
    virtual void EfxParticleLine(const Vec3Value&, const Vec3Value&, int, int, int, float) noexcept {}
    virtual void EfxRocketTrail(const Vec3Value&, const Vec3Value&, int) noexcept {}
    virtual void EfxBlobExplosion(const Vec3Value&) noexcept {}
    virtual void EfxLavaSplash(const Vec3Value&) noexcept {}
    virtual void EfxRicochetSound(const Vec3Value&) noexcept {}
    virtual void EfxBeamPoints(const Vec3Value&, const Vec3Value&, int, float, float, float, float, float, int, float,
                               float, float, float) noexcept {}
    virtual void EfxAllocDlight(int, const Vec3Value&, float, int, int, int, float, float) noexcept {}

    virtual void EvPlaySound(int, const Vec3Value&, int, const std::string&, float, float, int, int) noexcept {}
    virtual void EvStopSound(int, int, const std::string&) noexcept {}
    virtual int EvFindModelIndex(const std::string&) const noexcept {
        return 0;
    }
    virtual int EvIsLocal(int) const noexcept {
        return 0;
    }
    virtual int EvLocalPlayerDucking() const noexcept {
        return 0;
    }
    virtual Vec3Value EvLocalPlayerViewheight() const noexcept {
        return {};
    }
    virtual void EvWeaponAnimation(int, int) noexcept {}
    virtual void EvSetUpPlayerPrediction(int, int) noexcept {}
    virtual void EvPushPMStates() noexcept {}
    virtual void EvPopPMStates() noexcept {}
    virtual void EvSetSolidPlayers(int) noexcept {}
    virtual void EvSetTraceHull(int) noexcept {}
    virtual void EvPlayerTrace(const Vec3Value&, const Vec3Value&, int, int, ClientPmTrace& outTrace) noexcept {
        outTrace = ClientPmTrace{};
    }
    virtual void EvMuzzleFlash() noexcept {}
    virtual void EvPunchAxis(int, float) noexcept {}
    virtual void EvEjectBrass(const Vec3Value&, const Vec3Value&, float, int, int) noexcept {}

    virtual bool RegisterNativeUserMsgHook(const std::string&) {
        return true;
    }
    virtual bool RegisterNativeEventHook(const std::string&) {
        return true;
    }

    virtual void TriRenderMode(int) noexcept {}
    virtual void TriBegin(int) noexcept {}
    virtual void TriEnd() noexcept {}
    virtual void TriColor4f(float, float, float, float) noexcept {}
    virtual void TriColor4ub(int, int, int, int) noexcept {}
    virtual void TriTexCoord2f(float, float) noexcept {}
    virtual void TriVertex3f(float, float, float) noexcept {}
    virtual void TriBrightness(float) noexcept {}
    virtual void TriCullFace(int) noexcept {}
    virtual int TriWorldToScreen(const Vec3Value&, Vec3Value& outScreen) noexcept {
        outScreen = {};
        return 1;
    }
    virtual void TriFog(const Vec3Value&, float, float, int) noexcept {}
};

} // namespace hl::scripting::client
