#include "hl_generated_extern.as"

[ReplaceEntity("func_door")]
class CFuncDoorShowcase : CBaseToggle {
    [SaveField]
    bool m_bOpen = false;
    [SaveField]
    int m_iActivationCount = 0;
    [SaveField]
    float m_flSpeed = 100.0f;
    [SaveField]
    int m_iReloadCount = 0;

    void Precache() {
        PRECACHE_SOUND("doors/doormove1.wav");
    }

    void Spawn() {
        Precache();
        if (pev !is null) {
            pev.solid = SOLID_BSP;
            pev.movetype = MOVETYPE_PUSH;
            if (m_flSpeed <= 0.0f) {
                m_flSpeed = 100.0f;
            }
            pev.speed = m_flSpeed;
        }
    }

    bool KeyValue(const string &in szKeyName, const string &in szValue) {
        if (szKeyName == "speed") {
            m_flSpeed = parseFloat(szValue);
            return true;
        }
        return false;
    }

    void Use(CBaseEntity@ pActivator, CBaseEntity@ pCaller, int useType, float value) {
        m_bOpen = !m_bOpen;
        ++m_iActivationCount;
        EMIT_SOUND(this, CHAN_STATIC, "doors/doormove1.wav", 1.0f, ATTN_NORM);
        SubUseTargets(pActivator, useType, value);
        if (pev !is null) {
            pev.nextthink = gpGlobals.time + 1.0f;
        }
    }

    void Blocked(CBaseEntity@ pOther) {
        if (pOther !is null && pOther.pev !is null && pev !is null && pev.dmg > 0.0f) {
            pOther.TakeDamage(pev, pev, pev.dmg, DMG_GENERIC);
        }
    }

    void Think() {
        if (m_bOpen && pev !is null) {
            pev.nextthink = 0.0f;
        }
    }

    void OnHotReload() {
        ++m_iReloadCount;
    }
}

[ReplaceEntity("trigger_multiple")]
class CTriggerMultipleShowcase : CBaseToggle {
    [SaveField]
    float m_flWait = 0.2f;
    [SaveField]
    int m_iTriggerCount = 0;

    void Spawn() {
        if (pev !is null) {
            pev.solid = SOLID_TRIGGER;
            pev.movetype = MOVETYPE_NONE;
            pev.effects |= EF_NODRAW;
        }
    }

    bool KeyValue(const string &in szKeyName, const string &in szValue) {
        if (szKeyName == "wait") {
            m_flWait = parseFloat(szValue);
            return true;
        }
        return false;
    }

    void Touch(CBaseEntity@ pOther) {
        if (pOther is null || pOther.pev is null || pev is null) {
            return;
        }
        if (pev.nextthink > gpGlobals.time) {
            return;
        }
        ++m_iTriggerCount;
        SubUseTargets(pOther, 2, 0.0f);
        if (m_flWait >= 0.0f) {
            pev.nextthink = gpGlobals.time + m_flWait;
        }
    }
}
