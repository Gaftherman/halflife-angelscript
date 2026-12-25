#pragma once

#include <string>

#include <angelscript.h>

#include "scripting/hl1/EntityHandle.h"
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting {

struct ScriptTraceResult {
    bool fAllSolid = false;
    bool fStartSolid = false;
    bool fInOpen = false;
    bool fInWater = false;
    float flFraction = 1.0f;
    Vec3Value vecEndPos;
    Vec3Value vecPlaneNormal;
    EntityHandle pHit;
    int iHitgroup = 0;
};

struct ScriptMonsterEvent {
    int eventId = 0;
    std::string options;
};

struct ScriptSoundInfo {
    bool valid = false;
    Vec3Value origin;
    int type = 0;
    int volume = 0;
};

struct ScriptItemInfo {
    std::string pszName;
    std::string pszAmmo1;
    int iMaxAmmo1 = -1;
    std::string pszAmmo2;
    int iMaxAmmo2 = -1;
    int iMaxClip = -1;
    int iSlot = 0;
    int iPosition = 0;
    int iId = 0;
    int iWeight = 0;
    int iFlags = 0;
};

class ScriptRuntime;

int RegisterAiBindings(asIScriptEngine& engine, std::string& outError);
void SyncUserMsgIds(ScriptRuntime& runtime) noexcept;

} // namespace hl::scripting
