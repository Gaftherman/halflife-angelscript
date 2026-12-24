int g_zombieHits = 0;

void PluginInit() {
    Log::Info("example_zombie_pilot loaded (calls=" + g_zombieHits + ")");
}

void OnZombieHit(float damage) {
    g_zombieHits++;
    Log::Info("zombie hit #" + g_zombieHits + " dmg=" + damage);
}
