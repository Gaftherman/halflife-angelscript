#include "hl_generated_extern.as"

const int SHOWCASE_GR_WEAPON_RESPAWN_YES = 1;
const int SHOWCASE_GR_WEAPON_RESPAWN_NO = 2;
const int SHOWCASE_GR_ITEM_RESPAWN_YES = 5;
const int SHOWCASE_GR_ITEM_RESPAWN_NO = 6;

[GameRules]
class CHalfLifeShowcaseRules {
    [SaveField]
    int m_iCustomScoreBonus = 2;
    [SaveField]
    int m_iReloadCount = 0;

    string GetGameDescription() {
        return "Half-Life AngelScript Showcase";
    }

    bool IsAllowedToSpawn(CBaseEntity@ pEntity) {
        return pEntity !is null;
    }

    bool FAllowFlashlight() {
        return true;
    }

    float FlPlayerFallDamage(CBasePlayer@ pPlayer) {
        if (pPlayer is null || pPlayer.pev is null) {
            return 0.0f;
        }
        return 10.0f;
    }

    int IPointsForKill(CBasePlayer@ pAttacker, CBasePlayer@ pKilled) {
        return 1 + m_iCustomScoreBonus;
    }

    int WeaponShouldRespawn(CBaseEntity@ pWeapon) {
        return SHOWCASE_GR_WEAPON_RESPAWN_YES;
    }

    int ItemShouldRespawn(CBaseEntity@ pItem) {
        return SHOWCASE_GR_ITEM_RESPAWN_YES;
    }

    bool FAllowMonsters() {
        return true;
    }

    void OnHotReload() {
        ++m_iReloadCount;
    }
}
