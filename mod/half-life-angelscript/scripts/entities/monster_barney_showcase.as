#include "hl_generated_extern.as"

[ReplaceEntity("monster_barney")]
class CBarneyShowcase : CTalkMonster {
    [SaveField]
    bool m_bFollowing = false;
    [SaveField]
    int m_iAlertCount = 0;
    [SaveField]
    int m_iReloadCount = 0;

    void Precache() {
        PRECACHE_MODEL("models/barney.mdl");
        PRECACHE_SOUND("barney/ba_bring.wav");
    }

    void Spawn() {
        Precache();
        SET_MODEL(this, "models/barney.mdl");
        if (pev !is null) {
            pev.solid = SOLID_SLIDEBOX;
            pev.movetype = MOVETYPE_STEP;
            pev.health = gSkillData.barneyHealth;
            pev.max_health = pev.health;
            pev.takedamage = DAMAGE_AIM;
        }
    }

    int Classify() {
        return CLASS_PLAYER_ALLY;
    }

    int ISoundMask() {
        return bits_SOUND_PLAYER | bits_SOUND_DANGER | bits_SOUND_COMBAT;
    }

    int IRelationship(const EHANDLE &in target) {
        return R_NO;
    }

    void AlertSound() {
        ++m_iAlertCount;
        EMIT_SOUND(this, CHAN_VOICE, "barney/ba_bring.wav", 1.0f, ATTN_NORM);
    }

    void Use(CBaseEntity@ pActivator, CBaseEntity@ pCaller, int useType, float value) {
        if (pActivator !is null && pActivator.IsPlayer()) {
            m_bFollowing = !m_bFollowing;
        }
    }

    int TakeDamage(entvars_t@ pevInflictor, entvars_t@ pevAttacker, float flDamage, int bitsDamageType) {
        if (pev is null || flDamage <= 0.0f) {
            return 0;
        }
        pev.health -= flDamage;
        return 1;
    }

    void OnHotReload() {
        ++m_iReloadCount;
    }
}

[ReplaceEntity("monster_scientist")]
class CScientistShowcase : CTalkMonster {
    [SaveField]
    int m_iHealCount = 0;
    [SaveField]
    float m_flNextHealTime = 0.0f;

    void Precache() {
        PRECACHE_MODEL("models/scientist.mdl");
        PRECACHE_SOUND("scientist/sci_fear1.wav");
    }

    void Spawn() {
        Precache();
        SET_MODEL(this, "models/scientist.mdl");
        if (pev !is null) {
            pev.solid = SOLID_SLIDEBOX;
            pev.movetype = MOVETYPE_STEP;
            pev.health = gSkillData.scientistHealth;
            pev.max_health = pev.health;
            pev.takedamage = DAMAGE_AIM;
        }
    }

    int Classify() {
        return CLASS_PLAYER_ALLY;
    }

    int ISoundMask() {
        return bits_SOUND_PLAYER | bits_SOUND_DANGER;
    }

    void AlertSound() {
        EMIT_SOUND(this, CHAN_VOICE, "scientist/sci_fear1.wav", 1.0f, ATTN_NORM);
    }

    void Use(CBaseEntity@ pActivator, CBaseEntity@ pCaller, int useType, float value) {
        if (pActivator !is null && pActivator.IsPlayer() && gpGlobals.time >= m_flNextHealTime) {
            pActivator.TakeHealth(gSkillData.scientistHeal, DMG_GENERIC);
            ++m_iHealCount;
            m_flNextHealTime = gpGlobals.time + 30.0f;
        }
    }

    int TakeDamage(entvars_t@ pevInflictor, entvars_t@ pevAttacker, float flDamage, int bitsDamageType) {
        if (pev is null || flDamage <= 0.0f) {
            return 0;
        }
        pev.health -= flDamage;
        return 1;
    }
}
