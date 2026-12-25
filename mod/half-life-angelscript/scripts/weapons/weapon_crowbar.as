#include "hl_generated_extern.as"

const int CROWBAR_BODYHIT_VOLUME = 128;
const int CROWBAR_WALLHIT_VOLUME = 512;

const int CROWBAR_IDLE = 0;
const int CROWBAR_DRAW = 1;
const int CROWBAR_HOLSTER = 2;
const int CROWBAR_ATTACK1HIT = 3;
const int CROWBAR_ATTACK1MISS = 4;
const int CROWBAR_ATTACK2MISS = 5;
const int CROWBAR_ATTACK2HIT = 6;
const int CROWBAR_ATTACK3MISS = 7;
const int CROWBAR_ATTACK3HIT = 8;

const int CROWBAR_THINK_NONE = 0;
const int CROWBAR_THINK_SWING_AGAIN = 1;
const int CROWBAR_THINK_SMACK = 2;

void FindHullIntersection(const Vector &in vecSrc, const TraceResult &in inTr, const Vector &in mins, const Vector &in maxs, const EHANDLE &in pEntity, TraceResult &out outTr) {
    outTr = inTr;
    TraceResult tmpTrace;
    Vector vecHullEnd = vecSrc + ((inTr.vecEndPos - vecSrc) * 2.0f);
    UTIL_TraceLine(vecSrc, vecHullEnd, DONT_IGNORE_MONSTERS, pEntity, tmpTrace);
    if (tmpTrace.flFraction < 1.0f) {
        outTr = tmpTrace;
        return;
    }

    float distance = 1000000.0f;
    array<Vector> bounds = {mins, maxs};
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            for (int k = 0; k < 2; ++k) {
                Vector vecEnd(vecHullEnd.x + bounds[i].x, vecHullEnd.y + bounds[j].y, vecHullEnd.z + bounds[k].z);
                UTIL_TraceLine(vecSrc, vecEnd, DONT_IGNORE_MONSTERS, pEntity, tmpTrace);
                if (tmpTrace.flFraction < 1.0f) {
                    float thisDistance = (tmpTrace.vecEndPos - vecSrc).Length();
                    if (thisDistance < distance) {
                        outTr = tmpTrace;
                        distance = thisDistance;
                    }
                }
            }
        }
    }
}

[ReplaceEntity("weapon_crowbar")]
class ScriptedCrowbar : CBasePlayerWeapon {
    int m_iSwing = 0;
    uint m_usCrowbar = 0;
    TraceResult m_trHit;
    int m_thinkMode = CROWBAR_THINK_NONE;

    void Spawn() {
        Precache();
        m_iId = WEAPON_CROWBAR;
        SET_MODEL(this, "models/w_crowbar.mdl");
        m_iClip = -1;
        FallInit();
    }

    void Precache() {
        PRECACHE_MODEL("models/v_crowbar.mdl");
        PRECACHE_MODEL("models/w_crowbar.mdl");
        PRECACHE_MODEL("models/p_crowbar.mdl");
        PRECACHE_SOUND("weapons/cbar_hit1.wav");
        PRECACHE_SOUND("weapons/cbar_hit2.wav");
        PRECACHE_SOUND("weapons/cbar_hitbod1.wav");
        PRECACHE_SOUND("weapons/cbar_hitbod2.wav");
        PRECACHE_SOUND("weapons/cbar_hitbod3.wav");
        PRECACHE_SOUND("weapons/cbar_miss1.wav");
        m_usCrowbar = PRECACHE_EVENT(1, "events/crowbar.sc");
    }

    bool GetItemInfo(ItemInfo &out p) {
        p.pszName = pev.classname;
        p.pszAmmo1 = "";
        p.iMaxAmmo1 = -1;
        p.pszAmmo2 = "";
        p.iMaxAmmo2 = -1;
        p.iMaxClip = WEAPON_NOCLIP;
        p.iSlot = 0;
        p.iPosition = 0;
        p.iId = WEAPON_CROWBAR;
        p.iWeight = CROWBAR_WEIGHT;
        p.iFlags = 0;
        return true;
    }

    bool Deploy() {
        return DefaultDeploy("models/v_crowbar.mdl", "models/p_crowbar.mdl", CROWBAR_DRAW, "crowbar");
    }

    void Holster(int skiplocal = 0) {
        CBasePlayer@ player = m_pPlayer;
        if (player !is null) {
            player.m_flNextAttack = UTIL_WeaponTimeBase() + 0.5f;
        }
        SendWeaponAnim(CROWBAR_HOLSTER);
    }

    void PrimaryAttack() {
        if (Swing(1) == 0) {
            m_thinkMode = CROWBAR_THINK_SWING_AGAIN;
            pev.nextthink = gpGlobals.time + 0.1f;
        }
    }

    void Think() {
        int mode = m_thinkMode;
        m_thinkMode = CROWBAR_THINK_NONE;
        if (mode == CROWBAR_THINK_SWING_AGAIN) {
            SwingAgain();
        } else if (mode == CROWBAR_THINK_SMACK) {
            Smack();
        }
    }

    void Smack() {
        DecalGunshot(m_trHit, BULLET_PLAYER_CROWBAR);
    }

    void SwingAgain() {
        Swing(0);
    }

    int Swing(int fFirst) {
        int fDidHit = 0;
        CBasePlayer@ player = m_pPlayer;
        if (player is null || !player.IsValid()) {
            return 0;
        }
        entvars_t@ playerPev = player.pev;
        if (playerPev is null) {
            return 0;
        }

        TraceResult tr;
        UTIL_MakeVectors(playerPev.v_angle);
        Vector vecSrc = player.GetGunPosition();
        Vector vecEnd = vecSrc + gpGlobals.v_forward * 32.0f;

        UTIL_TraceLine(vecSrc, vecEnd, DONT_IGNORE_MONSTERS, player, tr);
        if (tr.flFraction >= 1.0f) {
            UTIL_TraceHull(vecSrc, vecEnd, DONT_IGNORE_MONSTERS, HULL_HEAD, player, tr);
            if (tr.flFraction < 1.0f) {
                CBaseEntity hitEnt;
                hitEnt.__SetEdict(tr.pHit);
                if (!Server::IsHandleValid(tr.pHit) || hitEnt.IsBSPModel()) {
                    TraceResult adjustedTr;
                    FindHullIntersection(vecSrc, tr, Vector(-16.0f, -16.0f, -18.0f), Vector(16.0f, 16.0f, 18.0f), player.edict, adjustedTr);
                    tr = adjustedTr;
                }
                vecEnd = tr.vecEndPos;
            }
        }

        if (fFirst != 0) {
            PLAYBACK_EVENT_FULL(FEV_NOTHOST, player, m_usCrowbar, 0.0f, g_vecZero, g_vecZero, 0.0f, 0.0f, 0, 0, 0, 0);
        }

        if (tr.flFraction >= 1.0f) {
            if (fFirst != 0) {
                m_flNextPrimaryAttack = GetNextAttackDelay(0.5f);
                player.SetAnimation(PLAYER_ATTACK1);
            }
            return 0;
        }

        switch (((m_iSwing++) % 2) + 1) {
        case 0:
            SendWeaponAnim(CROWBAR_ATTACK1HIT);
            break;
        case 1:
            SendWeaponAnim(CROWBAR_ATTACK2HIT);
            break;
        case 2:
            SendWeaponAnim(CROWBAR_ATTACK3HIT);
            break;
        }

        player.SetAnimation(PLAYER_ATTACK1);

        fDidHit = 1;
        ClearMultiDamage();
        float dmg = gSkillData.plrDmgCrowbar;
        if (dmg <= 0.0f) {
            dmg = 10.0f;
        }
        bool fullSwing = (m_flNextPrimaryAttack + 1.0f <= UTIL_WeaponTimeBase()) || g_pGameRules.IsMultiplayer();
        CBaseEntity hitTarget;
        hitTarget.__SetEdict(tr.pHit);
        if (Server::IsHandleValid(tr.pHit)) {
            hitTarget.TraceAttack(playerPev, fullSwing ? dmg : (dmg * 0.5f), gpGlobals.v_forward, tr, DMG_CLUB);
        }
        ApplyMultiDamage(playerPev, playerPev);

        float flVol = 1.0f;
        bool fHitWorld = true;
        if (Server::IsHandleValid(tr.pHit)) {
            int cls = hitTarget.Classify();
            if (cls != CLASS_NONE && cls != CLASS_MACHINE) {
                int r = RANDOM_LONG(0, 2);
                string hitSnd = "weapons/cbar_hitbod1.wav";
                if (r == 1) hitSnd = "weapons/cbar_hitbod2.wav";
                else if (r == 2) hitSnd = "weapons/cbar_hitbod3.wav";
                EMIT_SOUND(player, CHAN_ITEM, hitSnd, 1.0f, ATTN_NORM, 0, 100);
                player.m_iWeaponVolume = CROWBAR_BODYHIT_VOLUME;
                if (!hitTarget.IsAlive()) {
                    return 1;
                }
                flVol = 0.1f;
                fHitWorld = false;
            }
        }

        if (fHitWorld) {
            float fvolbar = TEXTURETYPE_PlaySound(tr, vecSrc, vecSrc + (vecEnd - vecSrc) * 2.0f, BULLET_PLAYER_CROWBAR);
            if (g_pGameRules.IsMultiplayer()) {
                fvolbar = 1.0f;
            }
            string wallSnd = RANDOM_LONG(0, 1) == 0 ? "weapons/cbar_hit1.wav" : "weapons/cbar_hit2.wav";
            EMIT_SOUND(player, CHAN_ITEM, wallSnd, fvolbar, ATTN_NORM, 0, 98 + RANDOM_LONG(0, 3));
            m_trHit = tr;
        }

        player.m_iWeaponVolume = int(flVol * CROWBAR_WALLHIT_VOLUME);
        m_flNextPrimaryAttack = GetNextAttackDelay(0.25f);
        m_thinkMode = CROWBAR_THINK_SMACK;
        pev.nextthink = gpGlobals.time + 0.2f;
        return fDidHit;
    }
}
