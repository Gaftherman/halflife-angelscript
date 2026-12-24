int g_mode = 0;
int g_overrideCount = 0;
int g_lastOriginalRc = -1;
int g_dupResult = -999;

[Entity("pilot_zombie")]
class PilotZombieEntity : CBaseMonster {
    [KeyValue("damage_scale")]
    [range [0, 500]]
    int m_damageScalePct = 50;
}

[Entity("pilot_weapon")]
class PilotWeaponEntity : CBasePlayerWeapon {
}

[Override("CZombie")]
class PilotZombieOverride : CZombie {
    [Name("stage3_zombie_pilot::TakeDamage")]
    [Override("CZombie::TakeDamage")]
    int TakeDamage(entvars_t@ pevInflictor, entvars_t@ pevAttacker, float flDamage, int bitsDamageType) override {
        ++g_overrideCount;
        if (g_mode == 0) {
            return 0;
        }
        if (g_mode == 1) {
            g_lastOriginalRc = CZombie::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            return g_lastOriginalRc;
        }
        if (g_mode == 2) {
            int first = CZombie::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            g_dupResult = CZombie::TakeDamage(pevInflictor, pevAttacker, flDamage * 2.0f, bitsDamageType);
            g_lastOriginalRc = first;
            return first;
        }
        if (g_mode == 3) {
            g_lastOriginalRc = CZombie::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            return g_lastOriginalRc;
        }
        if (g_mode == 4) {
            array<int> arr;
            return arr[99];
        }
        if (g_mode == 5) {
            g_lastOriginalRc = CZombie::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            array<int> arr;
            return arr[99];
        }
        if (g_mode == 6) {
            while (true) {}
        }
        if (g_mode == 7) {
            g_lastOriginalRc = CZombie::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            while (true) {}
        }
        if (g_mode == 8) {
            g_lastOriginalRc = CZombie::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            Modules::RequestSelfUnload();
            return g_lastOriginalRc;
        }
        if (g_mode == 9) {
            g_lastOriginalRc = CBaseMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            return g_lastOriginalRc;
        }
        if (g_mode == 10) {
            g_lastOriginalRc = CBaseMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
            array<int> arr;
            return arr[99];
        }
        return 0;
    }
}

[Command("s3_mode_omit")]
[ServerOnly]
void CmdModeOmit(const string &in cmd, int clientIdx) { g_mode = 0; }

[Command("s3_mode_normal")]
[ServerOnly]
void CmdModeNormal(const string &in cmd, int clientIdx) { g_mode = 1; }

[Command("s3_mode_dup")]
[ServerOnly]
void CmdModeDup(const string &in cmd, int clientIdx) { g_mode = 2; }

[Command("s3_mode_reentry")]
[ServerOnly]
void CmdModeReentry(const string &in cmd, int clientIdx) { g_mode = 3; }

[Command("s3_mode_exc_before")]
[ServerOnly]
void CmdModeExcBefore(const string &in cmd, int clientIdx) { g_mode = 4; }

[Command("s3_mode_exc_after")]
[ServerOnly]
void CmdModeExcAfter(const string &in cmd, int clientIdx) { g_mode = 5; }

[Command("s3_mode_timeout_before")]
[ServerOnly]
void CmdModeTimeoutBefore(const string &in cmd, int clientIdx) { g_mode = 6; }

[Command("s3_mode_timeout_after")]
[ServerOnly]
void CmdModeTimeoutAfter(const string &in cmd, int clientIdx) { g_mode = 7; }

[Command("s3_mode_self_unload")]
[ServerOnly]
void CmdModeSelfUnload(const string &in cmd, int clientIdx) { g_mode = 8; }

[Command("s3_mode_base_monster")]
[ServerOnly]
void CmdModeBaseMonster(const string &in cmd, int clientIdx) { g_mode = 9; }

[Command("s3_mode_base_exc_after")]
[ServerOnly]
void CmdModeBaseExcAfter(const string &in cmd, int clientIdx) { g_mode = 10; }
