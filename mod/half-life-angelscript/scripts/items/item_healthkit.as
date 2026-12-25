#include "hl_generated_extern.as"

[ReplaceEntity("item_healthkit")]
class CHealthKit : CItem {
    void Spawn() {
        Precache();
        SET_MODEL(this, "models/w_medkit.mdl");
        CItem::Spawn();
    }

    void Precache() {
        PRECACHE_MODEL("models/w_medkit.mdl");
        PRECACHE_SOUND("items/smallmedkit1.wav");
    }

    bool MyTouch(CBasePlayer@ pPlayer) {
        if (pPlayer is null || pPlayer.pev is null || pPlayer.pev.deadflag != DEAD_NO) {
            return false;
        }

        if (pPlayer.TakeHealth(gSkillData.healthkitCapacity, DMG_GENERIC) != 0) {
            MESSAGE_BEGIN(MSG_ONE, gmsgItemPickup, g_vecZero, pPlayer);
            WRITE_STRING(pev.classname);
            MESSAGE_END();

            EMIT_SOUND(pPlayer, CHAN_ITEM, "items/smallmedkit1.wav", 1.0f, ATTN_NORM);

            if (g_pGameRules.ItemShouldRespawn(this) != 0) {
                Respawn();
            } else {
                UTIL_Remove(this);
            }

            return true;
        }

        return false;
    }
}
