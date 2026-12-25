#include "hl_generated_extern.as"

[ReplaceEntity("rpg_rocket")]
class CRpgRocketShowcase : CGrenade {
    [SaveField]
    float m_flThrustSpeed = 2000.0f;
    [SaveField]
    float m_flDamage = 100.0f;
    [SaveField]
    int m_iThinkTicks = 0;

    void Precache() {
        PRECACHE_MODEL("models/rpgrocket.mdl");
        PRECACHE_SOUND("weapons/rocket1.wav");
    }

    void Spawn() {
        Precache();
        SET_MODEL(this, "models/rpgrocket.mdl");
        if (pev !is null) {
            pev.movetype = MOVETYPE_FLY;
            pev.solid = SOLID_BBOX;
            pev.dmg = gSkillData.plrDmgRPG > 0.0f ? gSkillData.plrDmgRPG : m_flDamage;
            pev.nextthink = gpGlobals.time + 0.1f;
        }
    }

    void Think() {
        ++m_iThinkTicks;
        if (pev !is null) {
            Vector vel = pev.velocity;
            float speed = vel.Length();
            if (speed < m_flThrustSpeed) {
                float nextSpeed = speed + 400.0f;
                if (nextSpeed > m_flThrustSpeed) {
                    nextSpeed = m_flThrustSpeed;
                }
                if (speed > 0.001f) {
                    pev.velocity = vel * (nextSpeed / speed);
                } else {
                    pev.velocity = Vector(nextSpeed, 0.0f, 0.0f);
                }
            }
            pev.nextthink = gpGlobals.time + 0.1f;
        }
    }

    void Touch(CBaseEntity@ pOther) {
        if (pev !is null) {
            RadiusDamage(pev.origin, pev, pev, pev.dmg, pev.dmg * 2.5f, CLASS_NONE, DMG_BLAST);
        }
        UTIL_Remove(this);
    }
}
