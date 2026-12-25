#include "hl_generated_extern.as"

[ReplaceEntity("monster_ichthyosaur")]
class CIchthyosaurShowcase : CFlyingMonster {
    [SaveField]
    float m_flSwimSpeed = 120.0f;
    [SaveField]
    float m_flLastMoveInterval = 0.0f;
    [SaveField]
    int m_iStopCount = 0;

    void Precache() {
        PRECACHE_MODEL("models/icky.mdl");
        PRECACHE_SOUND("ichy/ichy_bite1.wav");
    }

    void Spawn() {
        Precache();
        SET_MODEL(this, "models/icky.mdl");
        if (pev !is null) {
            pev.solid = SOLID_BBOX;
            pev.movetype = MOVETYPE_FLY;
            pev.flags |= FL_SWIM;
            pev.health = gSkillData.ichthyosaurHealth;
            pev.max_health = pev.health;
            pev.takedamage = DAMAGE_AIM;
        }
    }

    int Classify() {
        return CLASS_ALIEN_MONSTER;
    }

    void Move(float flInterval) {
        m_flLastMoveInterval = flInterval;
        if (pev !is null && flInterval > 0.0f) {
            Vector orig = pev.origin;
            orig.x += m_flSwimSpeed * flInterval;
            pev.origin = orig;
        }
    }

    void Stop() {
        ++m_iStopCount;
        if (pev !is null) {
            pev.velocity = Vector(0.0f, 0.0f, 0.0f);
        }
    }

    bool CheckMeleeAttack1(float flDot, float flDist) {
        return flDist <= 80.0f && flDot >= 0.7f;
    }

    int TakeDamage(entvars_t@ pevInflictor, entvars_t@ pevAttacker, float flDamage, int bitsDamageType) {
        if (pev is null || flDamage <= 0.0f) {
            return 0;
        }
        pev.health -= flDamage;
        return 1;
    }
}
