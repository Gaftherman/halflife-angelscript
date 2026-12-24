int g_zombieHits = 0;

[Hook("ServerActivate")]
void OnServerReady() {
    Log::Info("example_zombie_pilot active (hits=" + g_zombieHits + ")");
}

[Override("CZombie")]
class ExampleZombiePilot : CZombie {
    [Override("CZombie::TakeDamage")]
    int TakeDamage(entvars_t@ pevInflictor, entvars_t@ pevAttacker, float flDamage, int bitsDamageType) override {
        g_zombieHits++;
        return CZombie::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
    }
}
