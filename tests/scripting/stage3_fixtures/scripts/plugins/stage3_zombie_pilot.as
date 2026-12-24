#include "hl_generated_base.as"

int g_mode = 0;
int g_overrideCount = 0;
int g_lastOriginalRc = -1;
int g_reentryResult = -999;
int g_dupResult = -999;
bool g_reentryDone = false;
TakeDamageContext@ g_cachedCtx = null;
CBaseMonster@ g_cachedMonster = null;

CBaseMonster@ CreatePilotZombie(CBaseMonsterAdapter@ adapter) {
    CZombiePilotVariant@ inst = CZombiePilotVariant();
    inst.AttachAdapter(adapter);
    inst.m_variantDamageScalePct = 50;
    @g_cachedMonster = @inst;
    return @inst;
}

CBasePlayerWeapon@ CreatePilotWeapon(CBasePlayerWeaponAdapter@ adapter) {
    CBasePlayerWeapon@ wep = CBasePlayerWeapon();
    wep.AttachAdapter(adapter);
    return @wep;
}

void CmdSetMode(const string &in cmd, int clientIdx) {
    if (cmd == "s3_mode_omit") g_mode = 0;
    else if (cmd == "s3_mode_normal") g_mode = 1;
    else if (cmd == "s3_mode_dup") g_mode = 2;
    else if (cmd == "s3_mode_reentry") g_mode = 3;
    else if (cmd == "s3_mode_exc_before") g_mode = 4;
    else if (cmd == "s3_mode_exc_after") g_mode = 5;
    else if (cmd == "s3_mode_timeout_before") g_mode = 6;
    else if (cmd == "s3_mode_timeout_after") g_mode = 7;
    else if (cmd == "s3_mode_self_unload") g_mode = 8;
    else if (cmd == "s3_mode_cache_ctx") g_mode = 9;
    else if (cmd == "s3_call_cached_ctx") {
        if (@g_cachedCtx !is null) {
            bool expired = g_cachedCtx.IsExpired();
            int rc = g_cachedCtx.CallOriginal(5.0f, 0);
            Log::Info("cached_ctx expired=" + (expired ? "1" : "0") + " rc=" + rc);
        }
    } else if (cmd == "s3_check_cached_monster") {
        if (@g_cachedMonster !is null) {
            bool valid = g_cachedMonster.IsValid();
            int cls = g_cachedMonster.Classify();
            Log::Info("cached_monster valid=" + (valid ? "1" : "0") + " classify=" + cls);
        }
    }
    if (clientIdx < -9999) {
        Log::Info("" + clientIdx);
    }
}

int OnZombieTakeDamage(TakeDamageContext@ ctx) {
    ++g_overrideCount;
    if (g_mode == 0) {
        return 0;
    }
    if (g_mode == 1) {
        g_lastOriginalRc = ctx.CallOriginal(ctx.GetDamage(), ctx.GetBitsDamageType());
        return g_lastOriginalRc;
    }
    if (g_mode == 2) {
        int first = ctx.CallOriginal(ctx.GetDamage(), ctx.GetBitsDamageType());
        g_dupResult = ctx.CallOriginal(ctx.GetDamage() * 2.0f, ctx.GetBitsDamageType());
        g_lastOriginalRc = first;
        return first;
    }
    if (g_mode == 3) {
        g_reentryDone = false;
        g_lastOriginalRc = ctx.CallOriginal(ctx.GetDamage(), ctx.GetBitsDamageType());
        return g_lastOriginalRc;
    }
    if (g_mode == 4) {
        array<int> arr;
        return arr[99];
    }
    if (g_mode == 5) {
        g_lastOriginalRc = ctx.CallOriginal(ctx.GetDamage(), ctx.GetBitsDamageType());
        array<int> arr;
        return arr[99];
    }
    if (g_mode == 6) {
        while (true) {}
    }
    if (g_mode == 7) {
        g_lastOriginalRc = ctx.CallOriginal(ctx.GetDamage(), ctx.GetBitsDamageType());
        while (true) {}
    }
    if (g_mode == 8) {
        g_lastOriginalRc = ctx.CallOriginal(ctx.GetDamage(), ctx.GetBitsDamageType());
        Modules::RequestSelfUnload();
        return g_lastOriginalRc;
    }
    if (g_mode == 9) {
        @g_cachedCtx = @ctx;
        g_lastOriginalRc = ctx.CallOriginal(ctx.GetDamage(), ctx.GetBitsDamageType());
        return g_lastOriginalRc;
    }
    return 0;
}

void PluginInit() {
    Dispatch::RegisterZombieTakeDamage(@OnZombieTakeDamage);
    EntityFactory::RegisterMonster("pilot_zombie", "CreatePilotZombie");
    EntityFactory::RegisterWeapon("pilot_weapon", "CreatePilotWeapon");
    Commands::Register("s3_mode_omit", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_normal", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_dup", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_reentry", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_exc_before", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_exc_after", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_timeout_before", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_timeout_after", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_self_unload", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_mode_cache_ctx", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_call_cached_ctx", CommandScope::ServerOnly, @CmdSetMode);
    Commands::Register("s3_check_cached_monster", CommandScope::ServerOnly, @CmdSetMode);
}
