#include "hl_generated_extern.as"

const int GRUNT_CLIP_SIZE = 36;
const float GRUNT_VOL = 0.35f;
const float GRUNT_ATTN = 0.8f;
const int HGRUNT_LIMP_HEALTH = 20;
const int HGRUNT_DMG_HEADSHOT = (DMG_BULLET | DMG_CLUB);
const int HGRUNT_MINIMUM_HEADSHOT_DAMAGE = 15;
const float HGRUNT_SENTENCE_VOLUME = 0.35f;

const int HGRUNT_9MMAR = (1 << 0);
const int HGRUNT_HANDGRENADE = (1 << 1);
const int HGRUNT_GRENADELAUNCHER = (1 << 2);
const int HGRUNT_SHOTGUN = (1 << 3);

const int HEAD_GROUP = 1;
const int HEAD_GRUNT = 0;
const int HEAD_COMMANDER = 1;
const int HEAD_SHOTGUN = 2;
const int HEAD_M203 = 3;

const int GUN_GROUP = 2;
const int GUN_MP5 = 0;
const int GUN_SHOTGUN = 1;
const int GUN_NONE = 2;

const int HGRUNT_AE_RELOAD = 2;
const int HGRUNT_AE_KICK = 3;
const int HGRUNT_AE_BURST1 = 4;
const int HGRUNT_AE_BURST2 = 5;
const int HGRUNT_AE_BURST3 = 6;
const int HGRUNT_AE_GREN_TOSS = 7;
const int HGRUNT_AE_GREN_LAUNCH = 8;
const int HGRUNT_AE_GREN_DROP = 9;
const int HGRUNT_AE_CAUGHT_ENEMY = 10;
const int HGRUNT_AE_DROP_GUN = 11;

const int bits_COND_GRUNT_NOFIRE = bits_COND_SPECIAL1;

const int SCHED_GRUNT_SUPPRESS = LAST_COMMON_SCHEDULE + 1;
const int SCHED_GRUNT_ESTABLISH_LINE_OF_FIRE = LAST_COMMON_SCHEDULE + 2;
const int SCHED_GRUNT_COVER_AND_RELOAD = LAST_COMMON_SCHEDULE + 3;
const int SCHED_GRUNT_SWEEP = LAST_COMMON_SCHEDULE + 4;
const int SCHED_GRUNT_FOUND_ENEMY = LAST_COMMON_SCHEDULE + 5;
const int SCHED_GRUNT_REPEL = LAST_COMMON_SCHEDULE + 6;
const int SCHED_GRUNT_REPEL_ATTACK = LAST_COMMON_SCHEDULE + 7;
const int SCHED_GRUNT_REPEL_LAND = LAST_COMMON_SCHEDULE + 8;
const int SCHED_GRUNT_WAIT_FACE_ENEMY = LAST_COMMON_SCHEDULE + 9;
const int SCHED_GRUNT_TAKECOVER_FAILED = LAST_COMMON_SCHEDULE + 10;
const int SCHED_GRUNT_ELOF_FAIL = LAST_COMMON_SCHEDULE + 11;

const int TASK_GRUNT_FACE_TOSS_DIR = LAST_COMMON_TASK + 1;
const int TASK_GRUNT_SPEAK_SENTENCE = LAST_COMMON_TASK + 2;
const int TASK_GRUNT_CHECK_FIRE = LAST_COMMON_TASK + 3;

const int HGRUNT_SENT_NONE = -1;
const int HGRUNT_SENT_GREN = 0;
const int HGRUNT_SENT_ALERT = 1;
const int HGRUNT_SENT_MONSTER = 2;
const int HGRUNT_SENT_COVER = 3;
const int HGRUNT_SENT_THROW = 4;
const int HGRUNT_SENT_CHARGE = 5;
const int HGRUNT_SENT_TAUNT = 6;

const array<string> g_gruntSentences = {
    "HG_GREN",
    "HG_ALERT",
    "HG_MONSTER",
    "HG_COVER",
    "HG_THROW",
    "HG_CHARGE",
    "HG_TAUNT"
};

float g_flNextGruntSpeakTime = 0.0f;
int g_schedFail = -1;
int g_schedCombatFail = -1;
int g_schedVictoryDance = -1;
int g_schedEstablishLineOfFire = -1;
int g_schedFoundEnemy = -1;
int g_schedCombatFace = -1;
int g_schedSignalSuppress = -1;
int g_schedSuppress = -1;
int g_schedWaitInCover = -1;
int g_schedTakeCover = -1;
int g_schedGrenadeCover = -1;
int g_schedTossGrenadeCover = -1;
int g_schedTakeCoverFromBestSound = -1;
int g_schedHideReload = -1;
int g_schedSweep = -1;
int g_schedRangeAttack1A = -1;
int g_schedRangeAttack1B = -1;
int g_schedRangeAttack2 = -1;
int g_schedRepel = -1;
int g_schedRepelAttack = -1;
int g_schedRepelLand = -1;
bool g_gruntSchedulesReady = false;

int RegGruntSched(const string &in name, array<Task>@ tasks, int interruptMask, int soundMask) {
    return AI::RegisterSchedule(name, tasks, interruptMask, soundMask);
}

void EnsureGruntSchedules() {
    if (g_gruntSchedulesReady) {
        return;
    }

    array<Task> tlFail = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_SET_ACTIVITY, float(ACT_IDLE)),
        Task(TASK_WAIT, 2.0f),
        Task(TASK_WAIT_PVS, 0.0f)
    };
    g_schedFail = RegGruntSched("GruntFail", tlFail, bits_COND_CAN_RANGE_ATTACK1 | bits_COND_CAN_RANGE_ATTACK2 | bits_COND_CAN_MELEE_ATTACK1 | bits_COND_CAN_MELEE_ATTACK2, 0);

    array<Task> tlCombatFail = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_SET_ACTIVITY, float(ACT_IDLE)),
        Task(TASK_WAIT_FACE_ENEMY, 2.0f),
        Task(TASK_WAIT_PVS, 0.0f)
    };
    g_schedCombatFail = RegGruntSched("GruntCombatFail", tlCombatFail, bits_COND_CAN_RANGE_ATTACK1 | bits_COND_CAN_RANGE_ATTACK2, 0);

    array<Task> tlVictoryDance = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_WAIT, 1.5f),
        Task(TASK_GET_PATH_TO_ENEMY_CORPSE, 0.0f),
        Task(TASK_WALK_PATH, 0.0f),
        Task(TASK_WAIT_FOR_MOVEMENT, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_PLAY_SEQUENCE, float(ACT_VICTORY_DANCE))
    };
    g_schedVictoryDance = RegGruntSched("GruntVictoryDance", tlVictoryDance, bits_COND_NEW_ENEMY | bits_COND_LIGHT_DAMAGE | bits_COND_HEAVY_DAMAGE, 0);

    array<Task> tlEstablishLOF = {
        Task(TASK_SET_FAIL_SCHEDULE, float(SCHED_GRUNT_ELOF_FAIL)),
        Task(TASK_GET_PATH_TO_ENEMY, 0.0f),
        Task(TASK_GRUNT_SPEAK_SENTENCE, 0.0f),
        Task(TASK_RUN_PATH, 0.0f),
        Task(TASK_WAIT_FOR_MOVEMENT, 0.0f)
    };
    g_schedEstablishLineOfFire = RegGruntSched("GruntEstablishLineOfFire", tlEstablishLOF, bits_COND_NEW_ENEMY | bits_COND_ENEMY_DEAD | bits_COND_CAN_RANGE_ATTACK1 | bits_COND_CAN_MELEE_ATTACK1 | bits_COND_CAN_RANGE_ATTACK2 | bits_COND_CAN_MELEE_ATTACK2 | bits_COND_HEAR_SOUND, bits_SOUND_DANGER);

    array<Task> tlFoundEnemy = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_PLAY_SEQUENCE_FACE_ENEMY, float(ACT_SIGNAL1))
    };
    g_schedFoundEnemy = RegGruntSched("GruntFoundEnemy", tlFoundEnemy, bits_COND_HEAR_SOUND, bits_SOUND_DANGER);

    array<Task> tlCombatFace = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_SET_ACTIVITY, float(ACT_IDLE)),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_WAIT, 1.5f),
        Task(TASK_SET_SCHEDULE, float(SCHED_GRUNT_SWEEP))
    };
    g_schedCombatFace = RegGruntSched("GruntCombatFace", tlCombatFace, bits_COND_NEW_ENEMY | bits_COND_ENEMY_DEAD | bits_COND_CAN_RANGE_ATTACK1 | bits_COND_CAN_RANGE_ATTACK2, 0);

    array<Task> tlSignalSuppress = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_FACE_IDEAL, 0.0f),
        Task(TASK_PLAY_SEQUENCE_FACE_ENEMY, float(ACT_SIGNAL2)),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f)
    };
    g_schedSignalSuppress = RegGruntSched("GruntSignalSuppress", tlSignalSuppress, bits_COND_ENEMY_DEAD | bits_COND_LIGHT_DAMAGE | bits_COND_HEAVY_DAMAGE | bits_COND_HEAR_SOUND | bits_COND_GRUNT_NOFIRE | bits_COND_NO_AMMO_LOADED, bits_SOUND_DANGER);

    array<Task> tlSuppress = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f)
    };
    g_schedSuppress = RegGruntSched("GruntSuppress", tlSuppress, bits_COND_ENEMY_DEAD | bits_COND_LIGHT_DAMAGE | bits_COND_HEAVY_DAMAGE | bits_COND_HEAR_SOUND | bits_COND_GRUNT_NOFIRE | bits_COND_NO_AMMO_LOADED, bits_SOUND_DANGER);

    array<Task> tlWaitInCover = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_SET_ACTIVITY, float(ACT_IDLE)),
        Task(TASK_WAIT_FACE_ENEMY, 1.0f)
    };
    g_schedWaitInCover = RegGruntSched("GruntWaitInCover", tlWaitInCover, bits_COND_NEW_ENEMY | bits_COND_HEAR_SOUND | bits_COND_CAN_RANGE_ATTACK1 | bits_COND_CAN_RANGE_ATTACK2 | bits_COND_CAN_MELEE_ATTACK1 | bits_COND_CAN_MELEE_ATTACK2, bits_SOUND_DANGER);

    array<Task> tlTakeCover = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_SET_FAIL_SCHEDULE, float(SCHED_GRUNT_TAKECOVER_FAILED)),
        Task(TASK_WAIT, 0.2f),
        Task(TASK_FIND_COVER_FROM_ENEMY, 0.0f),
        Task(TASK_GRUNT_SPEAK_SENTENCE, 0.0f),
        Task(TASK_RUN_PATH, 0.0f),
        Task(TASK_WAIT_FOR_MOVEMENT, 0.0f),
        Task(TASK_REMEMBER, float(bits_MEMORY_INCOVER)),
        Task(TASK_SET_SCHEDULE, float(SCHED_GRUNT_WAIT_FACE_ENEMY))
    };
    g_schedTakeCover = RegGruntSched("GruntTakeCover", tlTakeCover, 0, 0);

    array<Task> tlGrenadeCover = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_FIND_COVER_FROM_ENEMY, 99.0f),
        Task(TASK_FIND_FAR_NODE_COVER_FROM_ENEMY, 384.0f),
        Task(TASK_PLAY_SEQUENCE, float(ACT_SPECIAL_ATTACK1)),
        Task(TASK_CLEAR_MOVE_WAIT, 0.0f),
        Task(TASK_RUN_PATH, 0.0f),
        Task(TASK_WAIT_FOR_MOVEMENT, 0.0f),
        Task(TASK_SET_SCHEDULE, float(SCHED_GRUNT_WAIT_FACE_ENEMY))
    };
    g_schedGrenadeCover = RegGruntSched("GruntGrenadeCover", tlGrenadeCover, 0, 0);

    array<Task> tlTossGrenadeCover = {
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_RANGE_ATTACK2, 0.0f),
        Task(TASK_SET_SCHEDULE, float(SCHED_TAKE_COVER_FROM_ENEMY))
    };
    g_schedTossGrenadeCover = RegGruntSched("GruntTossGrenadeCover", tlTossGrenadeCover, 0, 0);

    array<Task> tlTakeCoverBestSound = {
        Task(TASK_SET_FAIL_SCHEDULE, float(SCHED_COWER)),
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_FIND_COVER_FROM_BEST_SOUND, 0.0f),
        Task(TASK_RUN_PATH, 0.0f),
        Task(TASK_WAIT_FOR_MOVEMENT, 0.0f),
        Task(TASK_REMEMBER, float(bits_MEMORY_INCOVER)),
        Task(TASK_TURN_LEFT, 179.0f)
    };
    g_schedTakeCoverFromBestSound = RegGruntSched("GruntTakeCoverFromBestSound", tlTakeCoverBestSound, 0, 0);

    array<Task> tlHideReload = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_SET_FAIL_SCHEDULE, float(SCHED_RELOAD)),
        Task(TASK_FIND_COVER_FROM_ENEMY, 0.0f),
        Task(TASK_RUN_PATH, 0.0f),
        Task(TASK_WAIT_FOR_MOVEMENT, 0.0f),
        Task(TASK_REMEMBER, float(bits_MEMORY_INCOVER)),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_PLAY_SEQUENCE, float(ACT_RELOAD))
    };
    g_schedHideReload = RegGruntSched("GruntHideReload", tlHideReload, bits_COND_HEAVY_DAMAGE | bits_COND_HEAR_SOUND, bits_SOUND_DANGER);

    array<Task> tlSweep = {
        Task(TASK_TURN_LEFT, 179.0f),
        Task(TASK_WAIT, 1.0f),
        Task(TASK_TURN_LEFT, 179.0f),
        Task(TASK_WAIT, 1.0f)
    };
    g_schedSweep = RegGruntSched("GruntSweep", tlSweep, bits_COND_NEW_ENEMY | bits_COND_LIGHT_DAMAGE | bits_COND_HEAVY_DAMAGE | bits_COND_CAN_RANGE_ATTACK1 | bits_COND_CAN_RANGE_ATTACK2 | bits_COND_HEAR_SOUND, bits_SOUND_WORLD | bits_SOUND_DANGER | bits_SOUND_PLAYER);

    array<Task> tlRange1A = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_PLAY_SEQUENCE_FACE_ENEMY, float(ACT_CROUCH)),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f)
    };
    g_schedRangeAttack1A = RegGruntSched("GruntRangeAttack1A", tlRange1A, bits_COND_NEW_ENEMY | bits_COND_ENEMY_DEAD | bits_COND_HEAVY_DAMAGE | bits_COND_ENEMY_OCCLUDED | bits_COND_HEAR_SOUND | bits_COND_GRUNT_NOFIRE | bits_COND_NO_AMMO_LOADED, bits_SOUND_DANGER);

    array<Task> tlRange1B = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_PLAY_SEQUENCE_FACE_ENEMY, float(ACT_IDLE_ANGRY)),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_GRUNT_CHECK_FIRE, 0.0f),
        Task(TASK_RANGE_ATTACK1, 0.0f)
    };
    g_schedRangeAttack1B = RegGruntSched("GruntRangeAttack1B", tlRange1B, bits_COND_NEW_ENEMY | bits_COND_ENEMY_DEAD | bits_COND_HEAVY_DAMAGE | bits_COND_ENEMY_OCCLUDED | bits_COND_NO_AMMO_LOADED | bits_COND_GRUNT_NOFIRE | bits_COND_HEAR_SOUND, bits_SOUND_DANGER);

    array<Task> tlRange2 = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_GRUNT_FACE_TOSS_DIR, 0.0f),
        Task(TASK_PLAY_SEQUENCE, float(ACT_RANGE_ATTACK2)),
        Task(TASK_SET_SCHEDULE, float(SCHED_GRUNT_WAIT_FACE_ENEMY))
    };
    g_schedRangeAttack2 = RegGruntSched("GruntRangeAttack2", tlRange2, 0, 0);

    array<Task> tlRepel = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_CLEAR_HINTNODE, 0.0f),
        Task(TASK_SET_ACTIVITY, float(ACT_GLIDE))
    };
    g_schedRepel = RegGruntSched("GruntRepel", tlRepel, bits_COND_SEE_ENEMY | bits_COND_NEW_ENEMY | bits_COND_LIGHT_DAMAGE | bits_COND_HEAVY_DAMAGE | bits_COND_HEAR_SOUND, bits_SOUND_DANGER | bits_SOUND_COMBAT | bits_SOUND_PLAYER);

    array<Task> tlRepelAttack = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_FACE_ENEMY, 0.0f),
        Task(TASK_PLAY_SEQUENCE, float(ACT_FLY))
    };
    g_schedRepelAttack = RegGruntSched("GruntRepelAttack", tlRepelAttack, bits_COND_ENEMY_OCCLUDED, 0);

    array<Task> tlRepelLand = {
        Task(TASK_STOP_MOVING, 0.0f),
        Task(TASK_PLAY_SEQUENCE, float(ACT_LAND)),
        Task(TASK_GET_PATH_TO_LASTPOSITION, 0.0f),
        Task(TASK_RUN_PATH, 0.0f),
        Task(TASK_WAIT_FOR_MOVEMENT, 0.0f),
        Task(TASK_CLEAR_LASTPOSITION, 0.0f)
    };
    g_schedRepelLand = RegGruntSched("GruntRepelLand", tlRepelLand, bits_COND_SEE_ENEMY | bits_COND_NEW_ENEMY | bits_COND_LIGHT_DAMAGE | bits_COND_HEAVY_DAMAGE | bits_COND_HEAR_SOUND, bits_SOUND_DANGER | bits_SOUND_COMBAT | bits_SOUND_PLAYER);

    g_gruntSchedulesReady = true;
}

[Hook("MapPrecache")]
void OnGruntMapPrecache() {
    EnsureGruntSchedules();
}

void PluginInit() {
    EnsureGruntSchedules();
}

[ReplaceEntity("monster_human_grunt")]
class ScriptedHGrunt : CSquadMonster {
    float flNextGrenadeCheck = 0.0f;
    float flNextPainTime = 0.0f;
    float flLastEnemySightTime = 0.0f;
    Vector vecTossVelocity;
    bool fThrowGrenade = false;
    bool fStanding = false;
    bool fFirstEncounter = true;
    int cClipSize = GRUNT_CLIP_SIZE;
    int voicePitch = 100;
    int iBrassShell = 0;
    int iShotgunShell = 0;
    int iSentence = HGRUNT_SENT_NONE;
    int cAmmoLoaded = GRUNT_CLIP_SIZE;
    int weapons = HGRUNT_9MMAR | HGRUNT_HANDGRENADE;

    bool FOkToSpeak() {
        if (g_flNextGruntSpeakTime > gpGlobals.time) {
            return false;
        }
        if ((pev.spawnflags & SF_MONSTER_GAG) != 0) {
            return false;
        }
        return true;
    }

    void JustSpoke() {
        g_flNextGruntSpeakTime = gpGlobals.time + Engine::RandomFloat(1.5f, 2.5f);
    }

    void SpeakSentence() {
        if (iSentence == HGRUNT_SENT_NONE || iSentence < 0 || iSentence >= int(g_gruntSentences.length())) {
            return;
        }
        if (FOkToSpeak()) {
            Engine::PlaySentence(this.edict, g_gruntSentences[iSentence], HGRUNT_SENTENCE_VOLUME, GRUNT_ATTN, 0, voicePitch);
            JustSpoke();
        }
    }

    void Precache() {
        Engine::PrecacheModel("models/hgrunt.mdl");
        Engine::PrecacheSound("hgrunt/gr_die1.wav");
        Engine::PrecacheSound("hgrunt/gr_die2.wav");
        Engine::PrecacheSound("hgrunt/gr_die3.wav");
        Engine::PrecacheSound("hgrunt/gr_pain1.wav");
        Engine::PrecacheSound("hgrunt/gr_pain2.wav");
        Engine::PrecacheSound("hgrunt/gr_pain3.wav");
        Engine::PrecacheSound("hgrunt/gr_pain4.wav");
        Engine::PrecacheSound("hgrunt/gr_pain5.wav");
        Engine::PrecacheSound("hgrunt/gr_mgun1.wav");
        Engine::PrecacheSound("hgrunt/gr_mgun2.wav");
        Engine::PrecacheSound("hgrunt/gr_reload1.wav");
        Engine::PrecacheSound("weapons/glauncher.wav");
        Engine::PrecacheSound("weapons/sbarrel1.wav");
        Engine::PrecacheSound("zombie/claw_miss2.wav");
        iBrassShell = Engine::PrecacheModel("models/shell.mdl");
        iShotgunShell = Engine::PrecacheModel("models/shotgunshell.mdl");
    }

    bool KeyValue(const string &in key, const string &in value) {
        if (key == "weapons") {
            weapons = parseInt(value);
            return true;
        }
        return false;
    }

    void Spawn() {
        EnsureGruntSchedules();
        Precache();
        Engine::SetModel(this.edict, "models/hgrunt.mdl");
        Engine::SetSize(this.edict, Vector(-16, -16, 0), Vector(16, 16, 72));
        pev.solid = SOLID_SLIDEBOX;
        pev.movetype = MOVETYPE_STEP;
        pev.health = Engine::GetSkillFloat("hgruntHealth");
        if (pev.health <= 0.0f) {
            pev.health = 50.0f;
        }
        pev.view_ofs = Vector(0, 0, 50);
        pev.effects = 0;

        if (pev.weapons != 0) {
            weapons = pev.weapons;
        } else {
            weapons = HGRUNT_9MMAR | HGRUNT_HANDGRENADE;
        }
        if ((weapons & HGRUNT_9MMAR) != 0) {
            SetBodygroup(GUN_GROUP, GUN_MP5);
            cClipSize = GRUNT_CLIP_SIZE;
        } else if ((weapons & HGRUNT_SHOTGUN) != 0) {
            SetBodygroup(GUN_GROUP, GUN_SHOTGUN);
            cClipSize = 8;
        } else {
            SetBodygroup(GUN_GROUP, GUN_NONE);
            cClipSize = GRUNT_CLIP_SIZE;
        }
        cAmmoLoaded = cClipSize;

        if (pev.body == -1) {
            SetBodygroup(HEAD_GROUP, Engine::RandomLong(0, 1));
        }
        if ((weapons & HGRUNT_SHOTGUN) != 0) {
            SetBodygroup(HEAD_GROUP, HEAD_SHOTGUN);
        } else if ((weapons & HGRUNT_GRENADELAUNCHER) != 0) {
            SetBodygroup(HEAD_GROUP, HEAD_M203);
        }

        voicePitch = 90 + Engine::RandomLong(0, 20);
        flNextGrenadeCheck = gpGlobals.time + 1.0f;
        fFirstEncounter = true;
        iSentence = HGRUNT_SENT_NONE;
        MonsterInit();
    }

    int Classify() {
        return CLASS_HUMAN_MILITARY;
    }

    int ISoundMask() {
        return bits_SOUND_WORLD | bits_SOUND_COMBAT | bits_SOUND_PLAYER | bits_SOUND_DANGER;
    }

    int IRelationship(const EHANDLE &in target) {
        string cls = Server::GetEntityClassname(target);
        if (cls == "monster_alien_grunt" || cls == "monster_gargantua") {
            return R_NM;
        }
        return CBaseMonster::IRelationship(target);
    }

    void SetYawSpeed() {
        pev.yaw_speed = 90.0f;
    }

    Vector GetGunPosition() {
        if (fStanding) {
            return pev.origin + Vector(0, 0, 60);
        }
        return pev.origin + Vector(0, 0, 48);
    }

    void CheckAmmo() {
        if (cAmmoLoaded <= 0) {
            SetConditions(bits_COND_NO_AMMO_LOADED);
        }
    }

    void SetActivity(int newActivity) {
        CBaseMonster::SetActivity(newActivity);
    }

    void PrescheduleThink() {
        if (InSquad() && HasEnemy()) {
            if (HasConditions(bits_COND_SEE_ENEMY)) {
                flLastEnemySightTime = gpGlobals.time;
            }
        }
        CBaseMonster::PrescheduleThink();
    }

    bool FCanCheckAttacks() {
        if (!HasConditions(bits_COND_ENEMY_TOOFAR)) {
            return true;
        }
        return false;
    }

    bool CheckMeleeAttack1(float flDot, float flDist) {
        if (flDist <= 64.0f && flDot >= 0.7f) {
            return true;
        }
        return false;
    }

    bool CheckRangeAttack1(float flDot, float flDist) {
        if (flDist > 64.0f && flDist <= 2048.0f && flDot >= 0.5f && NoFriendlyFire()) {
            TraceResult tr;
            Engine::TraceLine(GetGunPosition(), GetEnemyLKP(), DONT_IGNORE_MONSTERS, this.edict, tr);
            if (tr.flFraction == 1.0f || tr.pHit.edictIndex == GetEnemy().edictIndex) {
                return true;
            }
        }
        return false;
    }

    bool CheckRangeAttack2(float flDot, float flDist) {
        if ((weapons & (HGRUNT_HANDGRENADE | HGRUNT_GRENADELAUNCHER)) == 0) {
            return false;
        }
        if (flDist < 256.0f || !NoFriendlyFire()) {
            return false;
        }
        if (gpGlobals.time < flNextGrenadeCheck) {
            return fThrowGrenade;
        }
        flNextGrenadeCheck = gpGlobals.time + 1.0f;

        Vector vecToss;
        if ((weapons & HGRUNT_HANDGRENADE) != 0) {
            vecToss = Engine::VecCheckToss(this.edict, GetGunPosition(), GetEnemyLKP(), 0.5f);
        } else {
            float speed = Engine::GetSkillFloat("hgruntGrenadeSpeed");
            if (speed <= 0.0f) {
                speed = 800.0f;
            }
            vecToss = Engine::VecCheckThrow(this.edict, GetGunPosition(), GetEnemyLKP(), speed, 0.5f);
        }
        if (vecToss.Length() > 0.0f) {
            vecTossVelocity = vecToss;
            fThrowGrenade = true;
            return true;
        }
        fThrowGrenade = false;
        return false;
    }

    void Shoot() {
        if (!HasEnemy()) {
            return;
        }
        Engine::MakeVectors(pev.angles);
        Vector src = GetGunPosition();
        Vector dir = (GetEnemyLKP() - src).Normalize();
        FireBullets(1, src, dir, Vector(0.05f, 0.05f, 0.05f), 2048.0f, BULLET_MONSTER_MP5, 2, 0, this.pev);
        Vector brassVel = gpGlobals.v_right * Engine::RandomFloat(50.0f, 70.0f);
        Engine::EjectBrass(src, brassVel, pev.angles.y, iBrassShell, TE_BOUNCE_SHELL);
        pev.effects = pev.effects | EF_MUZZLEFLASH;
        cAmmoLoaded--;
    }

    void Shotgun() {
        if (!HasEnemy()) {
            return;
        }
        Engine::MakeVectors(pev.angles);
        Vector src = GetGunPosition();
        Vector dir = (GetEnemyLKP() - src).Normalize();
        int pellets = int(Engine::GetSkillFloat("hgruntShotgunPellets"));
        if (pellets <= 0) {
            pellets = 5;
        }
        FireBullets(uint(pellets), src, dir, Vector(0.08f, 0.08f, 0.0f), 2048.0f, BULLET_MONSTER_12MM, 1, 0, this.pev);
        Vector brassVel = gpGlobals.v_right * Engine::RandomFloat(50.0f, 70.0f);
        Engine::EjectBrass(src, brassVel, pev.angles.y, iShotgunShell, TE_BOUNCE_SHOTSHELL);
        pev.effects = pev.effects | EF_MUZZLEFLASH;
        cAmmoLoaded--;
        Engine::EmitSound(this.edict, CHAN_WEAPON, "weapons/sbarrel1.wav", 1.0f, ATTN_NORM, 0, 94 + Engine::RandomLong(0, 15));
    }

    void Kick() {
        Engine::MakeVectors(pev.angles);
        TraceResult tr;
        Engine::TraceHull(pev.origin, pev.origin + gpGlobals.v_forward * 70.0f, DONT_IGNORE_MONSTERS, HULL_HEAD, this.edict, tr);
        if (tr.flFraction < 1.0f && Server::IsHandleValid(tr.pHit)) {
            float dmg = Engine::GetSkillFloat("hgruntDmgKick");
            if (dmg <= 0.0f) {
                dmg = 10.0f;
            }
            Engine::EmitSound(this.edict, CHAN_WEAPON, "zombie/claw_miss2.wav", 1.0f, ATTN_NORM, 0, 100);
            entvars_t@ hurtPev = Server::GetEntVars(tr.pHit);
            if (hurtPev !is null) {
                Vector punch = hurtPev.punchangle;
                punch.x = 15.0f;
                hurtPev.punchangle = punch;
                hurtPev.velocity = hurtPev.velocity + gpGlobals.v_forward * 100.0f + gpGlobals.v_up * 50.0f;
            }
            Engine::TakeDamage(tr.pHit, this.pev, this.pev, dmg, DMG_CLUB);
        }
    }

    void HandleAnimEvent(const MonsterEvent &in evt) {
        switch (evt.eventId) {
        case HGRUNT_AE_RELOAD:
            Engine::EmitSound(this.edict, CHAN_WEAPON, "hgrunt/gr_reload1.wav", 1.0f, ATTN_NORM, 0, 100);
            cAmmoLoaded = cClipSize;
            ClearConditions(bits_COND_NO_AMMO_LOADED);
            break;
        case HGRUNT_AE_KICK:
            Kick();
            break;
        case HGRUNT_AE_BURST1:
            if ((weapons & HGRUNT_9MMAR) != 0) {
                Shoot();
                if (Engine::RandomLong(0, 1) != 0) {
                    Engine::EmitSound(this.edict, CHAN_WEAPON, "hgrunt/gr_mgun1.wav", 1.0f, ATTN_NORM, 0, 100);
                } else {
                    Engine::EmitSound(this.edict, CHAN_WEAPON, "hgrunt/gr_mgun2.wav", 1.0f, ATTN_NORM, 0, 100);
                }
            } else {
                Shotgun();
            }
            Engine::InsertSound(bits_SOUND_COMBAT, pev.origin, 384, 0.3f);
            break;
        case HGRUNT_AE_BURST2:
        case HGRUNT_AE_BURST3:
            if ((weapons & HGRUNT_9MMAR) != 0) {
                Shoot();
            }
            break;
        case HGRUNT_AE_GREN_TOSS:
            Engine::ShootTimedGrenade(this.edict, GetGunPosition(), vecTossVelocity, 3.5f);
            fThrowGrenade = false;
            flNextGrenadeCheck = gpGlobals.time + 6.0f;
            break;
        case HGRUNT_AE_GREN_LAUNCH:
            Engine::EmitSound(this.edict, CHAN_WEAPON, "weapons/glauncher.wav", 0.8f, ATTN_NORM, 0, 100);
            Engine::ShootContactGrenade(this.edict, GetGunPosition(), vecTossVelocity);
            fThrowGrenade = false;
            flNextGrenadeCheck = gpGlobals.time + 6.0f;
            break;
        case HGRUNT_AE_GREN_DROP:
            Engine::ShootTimedGrenade(this.edict, GetGunPosition(), Vector(0, 0, 0), 3.0f);
            break;
        case HGRUNT_AE_CAUGHT_ENEMY:
            if (FOkToSpeak()) {
                iSentence = HGRUNT_SENT_ALERT;
                SpeakSentence();
            }
            break;
        case HGRUNT_AE_DROP_GUN: {
            if (GetBodygroup(GUN_GROUP) != GUN_NONE) {
                Vector pos;
                Vector ang;
                GetAttachment(0, pos, ang);
                if ((weapons & HGRUNT_SHOTGUN) != 0) {
                    Engine::DropItem(this.edict, "weapon_shotgun", pos, ang);
                } else {
                    Engine::DropItem(this.edict, "weapon_9mmAR", pos, ang);
                }
                SetBodygroup(GUN_GROUP, GUN_NONE);
            }
            break;
        }
        default:
            CBaseMonster::HandleAnimEvent(evt);
            break;
        }
    }

    void TraceAttack(entvars_t@ pevAttacker, float flDamage, const Vector &in vecDir, TraceResult &in ptr, int bitsDamageType) {
        if (ptr.iHitgroup == HITGROUP_CHEST && (bitsDamageType & (DMG_BULLET | DMG_SLASH | DMG_BLAST)) != 0) {
            if (flDamage < 15.0f) {
                Engine::Ricochet(ptr.vecEndPos, 1.0f);
            }
            flDamage = flDamage * 0.6f;
        }
        if (ptr.iHitgroup == HITGROUP_HEAD && (bitsDamageType & HGRUNT_DMG_HEADSHOT) != 0 && flDamage >= HGRUNT_MINIMUM_HEADSHOT_DAMAGE) {
            flDamage = flDamage * 3.0f;
        }
        CBaseMonster::TraceAttack(pevAttacker, flDamage, vecDir, ptr, bitsDamageType);
    }

    int TakeDamage(entvars_t@ pevInflictor, entvars_t@ pevAttacker, float flDamage, int bitsDamageType) {
        Forget(bits_MEMORY_INCOVER);
        return CBaseMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
    }

    void PainSound() {
        if (flNextPainTime > gpGlobals.time) {
            return;
        }
        int r = Engine::RandomLong(0, 4);
        string snd = "hgrunt/gr_pain1.wav";
        if (r == 1) snd = "hgrunt/gr_pain2.wav";
        else if (r == 2) snd = "hgrunt/gr_pain3.wav";
        else if (r == 3) snd = "hgrunt/gr_pain4.wav";
        else if (r == 4) snd = "hgrunt/gr_pain5.wav";
        Engine::EmitSound(this.edict, CHAN_VOICE, snd, 1.0f, ATTN_NORM, 0, voicePitch);
        flNextPainTime = gpGlobals.time + 1.0f;
    }

    void DeathSound() {
        int r = Engine::RandomLong(0, 2);
        string snd = "hgrunt/gr_die1.wav";
        if (r == 1) snd = "hgrunt/gr_die2.wav";
        else if (r == 2) snd = "hgrunt/gr_die3.wav";
        Engine::EmitSound(this.edict, CHAN_VOICE, snd, 1.0f, ATTN_NORM, 0, voicePitch);
    }

    void IdleSound() {
        if (FOkToSpeak()) {
            iSentence = HGRUNT_SENT_TAUNT;
            SpeakSentence();
        }
    }

    void GibMonster() {
        if (GetBodygroup(GUN_GROUP) != GUN_NONE) {
            Vector pos;
            Vector ang;
            GetAttachment(0, pos, ang);
            if ((weapons & HGRUNT_SHOTGUN) != 0) {
                Engine::DropItem(this.edict, "weapon_shotgun", pos, ang);
            } else {
                Engine::DropItem(this.edict, "weapon_9mmAR", pos, ang);
            }
            SetBodygroup(GUN_GROUP, GUN_NONE);
        }
        CBaseMonster::GibMonster();
    }

    void StartTask(const Task &in task) {
        switch (task.iTask) {
        case TASK_GRUNT_CHECK_FIRE:
            if (!NoFriendlyFire()) {
                SetConditions(bits_COND_GRUNT_NOFIRE);
            } else {
                ClearConditions(bits_COND_GRUNT_NOFIRE);
            }
            TaskComplete();
            break;
        case TASK_GRUNT_SPEAK_SENTENCE:
            SpeakSentence();
            TaskComplete();
            break;
        case TASK_GRUNT_FACE_TOSS_DIR:
            MakeIdealYaw(pev.origin + vecTossVelocity * 64.0f);
            break;
        default:
            CBaseMonster::StartTask(task);
            break;
        }
    }

    void RunTask(const Task &in task) {
        if (task.iTask == TASK_GRUNT_FACE_TOSS_DIR) {
            MakeIdealYaw(pev.origin + vecTossVelocity * 64.0f);
            ChangeYaw(int(pev.yaw_speed));
            if (FacingIdeal()) {
                TaskComplete();
            }
            return;
        }
        CBaseMonster::RunTask(task);
    }

    int GetSchedule() {
        EnsureGruntSchedules();
        if (HasConditions(bits_COND_HEAR_SOUND)) {
            SoundInfo snd;
            AI::GetBestSound(this.edict, snd);
            if (snd.valid && (snd.type & bits_SOUND_DANGER) != 0) {
                iSentence = HGRUNT_SENT_GREN;
                return g_schedTakeCoverFromBestSound;
            }
        }
        if (HasConditions(bits_COND_NO_AMMO_LOADED)) {
            return g_schedHideReload;
        }
        if (HasConditions(bits_COND_CAN_RANGE_ATTACK2)) {
            iSentence = HGRUNT_SENT_THROW;
            return g_schedRangeAttack2;
        }
        if (HasConditions(bits_COND_CAN_RANGE_ATTACK1)) {
            if (OccupySlot(bits_SLOT_HGRUNT_ENGAGE1) || OccupySlot(bits_SLOT_HGRUNT_ENGAGE2)) {
                return Engine::RandomLong(0, 1) == 0 ? g_schedRangeAttack1A : g_schedRangeAttack1B;
            }
            return g_schedSuppress;
        }
        if (HasConditions(bits_COND_ENEMY_DEAD)) {
            return g_schedVictoryDance;
        }
        if (HasConditions(bits_COND_NEW_ENEMY)) {
            iSentence = HGRUNT_SENT_ALERT;
            return g_schedFoundEnemy;
        }
        if (HasConditions(bits_COND_ENEMY_OCCLUDED)) {
            return g_schedEstablishLineOfFire;
        }
        return -1;
    }

    int GetScheduleOfType(int schedType) {
        EnsureGruntSchedules();
        switch (schedType) {
        case SCHED_FAIL:
            return HasEnemy() ? g_schedCombatFail : g_schedFail;
        case SCHED_TAKE_COVER_FROM_ENEMY:
            return g_schedTakeCover;
        case SCHED_TAKE_COVER_FROM_BEST_SOUND:
            return g_schedTakeCoverFromBestSound;
        case SCHED_GRUNT_SUPPRESS:
            return g_schedSuppress;
        case SCHED_GRUNT_ESTABLISH_LINE_OF_FIRE:
            return g_schedEstablishLineOfFire;
        case SCHED_GRUNT_COVER_AND_RELOAD:
            return g_schedHideReload;
        case SCHED_GRUNT_SWEEP:
            return g_schedSweep;
        case SCHED_GRUNT_FOUND_ENEMY:
            return g_schedFoundEnemy;
        case SCHED_GRUNT_WAIT_FACE_ENEMY:
            return g_schedWaitInCover;
        case SCHED_GRUNT_TAKECOVER_FAILED:
            return g_schedCombatFail;
        case SCHED_GRUNT_ELOF_FAIL:
            return g_schedTakeCover;
        case SCHED_GRUNT_REPEL:
            return g_schedRepel;
        case SCHED_GRUNT_REPEL_ATTACK:
            return g_schedRepelAttack;
        case SCHED_GRUNT_REPEL_LAND:
            return g_schedRepelLand;
        default:
            return -1;
        }
    }
}
