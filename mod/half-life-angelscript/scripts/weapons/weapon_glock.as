#include "hl_generated_extern.as"

const int GLOCK_IDLE1 = 0;
const int GLOCK_IDLE2 = 1;
const int GLOCK_IDLE3 = 2;
const int GLOCK_SHOOT = 3;
const int GLOCK_SHOOT_EMPTY = 4;
const int GLOCK_RELOAD = 5;
const int GLOCK_RELOAD_NOT_EMPTY = 6;
const int GLOCK_DRAW = 7;
const int GLOCK_HOLSTER = 8;
const int GLOCK_ADD_SILENCER = 9;

[ReplaceEntity("weapon_glock")]
[ReplaceEntity("weapon_9mmhandgun")]
class CGlock : CBasePlayerWeapon {
    int m_iShell = 0;
    uint m_usFireGlock1 = 0;
    uint m_usFireGlock2 = 0;

    void Spawn() {
        pev.classname = "weapon_9mmhandgun";
        Precache();
        m_iId = WEAPON_GLOCK;
        SET_MODEL(this, "models/w_9mmhandgun.mdl");
        m_iDefaultAmmo = GLOCK_DEFAULT_GIVE;
        FallInit();
    }

    void Precache() {
        PRECACHE_MODEL("models/v_9mmhandgun.mdl");
        PRECACHE_MODEL("models/w_9mmhandgun.mdl");
        PRECACHE_MODEL("models/p_9mmhandgun.mdl");

        m_iShell = PRECACHE_MODEL("models/shell.mdl");

        PRECACHE_SOUND("items/9mmclip1.wav");
        PRECACHE_SOUND("items/9mmclip2.wav");

        PRECACHE_SOUND("weapons/pl_gun1.wav");
        PRECACHE_SOUND("weapons/pl_gun2.wav");
        PRECACHE_SOUND("weapons/pl_gun3.wav");

        m_usFireGlock1 = PRECACHE_EVENT(1, "events/glock1.sc");
        m_usFireGlock2 = PRECACHE_EVENT(1, "events/glock2.sc");
    }

    bool GetItemInfo(ItemInfo &out p) {
        p.pszName = pev.classname;
        p.pszAmmo1 = "9mm";
        p.iMaxAmmo1 = _9MM_MAX_CARRY;
        p.pszAmmo2 = "";
        p.iMaxAmmo2 = -1;
        p.iMaxClip = GLOCK_MAX_CLIP;
        p.iSlot = 1;
        p.iPosition = 0;
        p.iFlags = 0;
        m_iId = WEAPON_GLOCK;
        p.iId = WEAPON_GLOCK;
        p.iWeight = GLOCK_WEIGHT;
        return true;
    }

    bool Deploy() {
        return DefaultDeploy("models/v_9mmhandgun.mdl", "models/p_9mmhandgun.mdl", GLOCK_DRAW, "onehanded", 0);
    }

    void SecondaryAttack() {
        GlockFire(0.1f, 0.2f, false);
    }

    void PrimaryAttack() {
        GlockFire(0.01f, 0.3f, true);
    }

    void GlockFire(float flSpread, float flCycleTime, bool fUseAutoAim) {
        if (m_iClip <= 0) {
            if (m_fFireOnEmpty) {
                PlayEmptySound();
                m_flNextPrimaryAttack = GetNextAttackDelay(0.2f);
            }
            return;
        }

        m_iClip = m_iClip - 1;

        CBasePlayer@ player = m_pPlayer;
        if (player is null) {
            return;
        }

        player.pev.effects = player.pev.effects | EF_MUZZLEFLASH;

        int flags = FEV_NOTHOST;
        player.SetAnimation(PLAYER_ATTACK1);

        if (pev.body == 1) {
            player.m_iWeaponVolume = QUIET_GUN_VOLUME;
            player.m_iWeaponFlash = DIM_GUN_FLASH;
        } else {
            player.m_iWeaponVolume = NORMAL_GUN_VOLUME;
            player.m_iWeaponFlash = NORMAL_GUN_FLASH;
        }

        Vector vecSrc = player.GetGunPosition();
        Vector vecAiming;
        if (fUseAutoAim) {
            vecAiming = player.GetAutoaimVector(AUTOAIM_10DEGREES);
        } else {
            vecAiming = gpGlobals.v_forward;
        }

        Vector vecDir = player.FireBulletsPlayer(
            1, vecSrc, vecAiming, Vector(flSpread, flSpread, flSpread), 8192.0f, BULLET_PLAYER_9MM, 0, 0, player.pev,
            int(player.random_seed));

        PLAYBACK_EVENT_FULL(flags, player, fUseAutoAim ? m_usFireGlock1 : m_usFireGlock2, 0.0f, g_vecZero, g_vecZero,
                            vecDir.x, vecDir.y, 0, 0, (m_iClip == 0) ? 1 : 0, 0);

        float nextDelay = GetNextAttackDelay(flCycleTime);
        m_flNextPrimaryAttack = nextDelay;
        m_flNextSecondaryAttack = nextDelay;

        if (m_iClip == 0 && player.m_rgAmmo[m_iPrimaryAmmoType] <= 0) {
            player.SetSuitUpdate("!HEV_AMO0", false, 0);
        }

        m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + UTIL_SharedRandomFloat(player.random_seed, 10.0f, 15.0f);
    }

    void Reload() {
        CBasePlayer@ player = m_pPlayer;
        if (player is null || player.m_rgAmmo[m_iPrimaryAmmoType] <= 0) {
            return;
        }

        bool iResult = DefaultReload(GLOCK_MAX_CLIP, m_iClip > 0 ? GLOCK_RELOAD_NOT_EMPTY : GLOCK_RELOAD, 1.5f);
        if (iResult) {
            m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + UTIL_SharedRandomFloat(player.random_seed, 10.0f, 15.0f);
        }
    }

    void WeaponIdle() {
        ResetEmptySound();

        CBasePlayer@ player = m_pPlayer;
        if (player is null) {
            return;
        }
        player.GetAutoaimVector(AUTOAIM_10DEGREES);

        if (m_flTimeWeaponIdle > UTIL_WeaponTimeBase()) {
            return;
        }

        if (m_iClip != 0) {
            int iAnim;
            float flRand = UTIL_SharedRandomFloat(player.random_seed, 0.0f, 1.0f);
            if (flRand <= 0.3f) {
                iAnim = GLOCK_IDLE3;
                m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 49.0f / 16.0f;
            } else if (flRand <= 0.6f) {
                iAnim = GLOCK_IDLE1;
                m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 60.0f / 16.0f;
            } else {
                iAnim = GLOCK_IDLE2;
                m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 40.0f / 16.0f;
            }
            SendWeaponAnim(iAnim, 1);
        }
    }
}

[ReplaceEntity("ammo_9mmclip")]
class CGlockAmmo : CBasePlayerAmmo {
    void Spawn() {
        Precache();
        SET_MODEL(this, "models/w_9mmclip.mdl");
        CBasePlayerAmmo::Spawn();
    }

    void Precache() {
        PRECACHE_MODEL("models/w_9mmclip.mdl");
        PRECACHE_SOUND("items/9mmclip1.wav");
    }

    bool AddAmmo(CBaseEntity@ pOther) {
        if (pOther is null) {
            return false;
        }
        if (pOther.GiveAmmo(AMMO_GLOCKCLIP_GIVE, "9mm", _9MM_MAX_CARRY) != -1) {
            EMIT_SOUND(this, CHAN_ITEM, "items/9mmclip1.wav", 1.0f, ATTN_NORM);
            return true;
        }
        return false;
    }
}
