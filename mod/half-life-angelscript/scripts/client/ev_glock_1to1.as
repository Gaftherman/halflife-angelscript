const int GLOCK_SHOOT = 5;
const int GLOCK_SHOOT_EMPTY = 6;

[HookEvent("events/glock1.sc")]
void EV_FireGlock1_Script(const event_args_t &in args) {
    int idx = args.entindex;
    Vector origin = args.origin;
    Vector angles = args.angles;
    Vector velocity = args.velocity;
    int empty = args.bparam1;

    Vector forward;
    Vector right;
    Vector up;
    AngleVectors(angles, forward, right, up);

    int shell = gEngfuncs.pEventAPI.EV_FindModelIndex("models/shell.mdl");

    if (gEngfuncs.pEventAPI.EV_IsLocal(idx) != 0) {
        EV_MuzzleFlash();
        gEngfuncs.pEventAPI.EV_WeaponAnimation(empty != 0 ? GLOCK_SHOOT_EMPTY : GLOCK_SHOOT, 2);
        V_PunchAxis(0, -2.0f);
        gEngfuncs.pEfxAPI.CL_Dlight(idx, origin + forward * 16.0f, 128.0f, 255, 200, 120,
                                    gEngfuncs.GetClientTime() + 0.08f, 400.0f);
    }

    Vector shellVel = velocity + right * RandomFloat(50.0f, 70.0f) + up * RandomFloat(100.0f, 150.0f) +
                      forward * 25.0f;
    Vector shellOrg = origin + forward * 20.0f + right * -12.0f + up * 4.0f;
    EV_EjectBrass(shellOrg, shellVel, angles.y, shell, TE_BOUNCE_SHELL);

    gEngfuncs.pEventAPI.EV_PlaySound(idx, origin, CHAN_WEAPON, "weapons/pl_gun3.wav", RandomFloat(0.92f, 1.0f),
                                     ATTN_NORM, 0, 98 + RandomLong(0, 3));

    Vector src = origin;
    if (gEngfuncs.pEventAPI.EV_IsLocal(idx) != 0) {
        src = src + gEngfuncs.pEventAPI.EV_LocalPlayerViewheight();
    }
    Vector endPos = src + forward * 8192.0f;

    gEngfuncs.pEventAPI.EV_SetUpPlayerPrediction(0, 1);
    gEngfuncs.pEventAPI.EV_PushPMStates();
    gEngfuncs.pEventAPI.EV_SetSolidPlayers(idx - 1);
    gEngfuncs.pEventAPI.EV_SetTraceHull(2);
    pmtrace_t tr;
    gEngfuncs.pEventAPI.EV_PlayerTrace(src, endPos, 0, -1, tr);
    gEngfuncs.pEventAPI.EV_PopPMStates();

    if (tr.fraction < 1.0f) {
        gEngfuncs.pEfxAPI.R_BulletImpactParticles(tr.endpos);
    }
}
