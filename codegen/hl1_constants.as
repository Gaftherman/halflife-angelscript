const int bits_SOUND_NONE = 0;
const int bits_SOUND_COMBAT = (1 << 0);
const int bits_SOUND_WORLD = (1 << 1);
const int bits_SOUND_PLAYER = (1 << 2);
const int bits_SOUND_CARCASS = (1 << 3);
const int bits_SOUND_MEAT = (1 << 4);
const int bits_SOUND_DANGER = (1 << 5);
const int bits_SOUND_GARBAGE = (1 << 6);

const int bits_COND_NO_AMMO_LOADED = (1 << 0);
const int bits_COND_SEE_HATE = (1 << 1);
const int bits_COND_SEE_FEAR = (1 << 2);
const int bits_COND_SEE_DISLIKE = (1 << 3);
const int bits_COND_ENEMY_OCCLUDED = (1 << 5);
const int bits_COND_SMELL_FOOD = (1 << 6);
const int bits_COND_ENEMY_TOOFAR = (1 << 7);
const int bits_COND_CAN_RANGE_ATTACK1 = (1 << 10);
const int bits_COND_CAN_MELEE_ATTACK1 = (1 << 11);
const int bits_COND_CAN_RANGE_ATTACK2 = (1 << 12);
const int bits_COND_CAN_MELEE_ATTACK2 = (1 << 13);
const int bits_COND_PROVOKED = (1 << 15);
const int bits_COND_NEW_ENEMY = (1 << 16);
const int bits_COND_HEAR_SOUND = (1 << 17);
const int bits_COND_SMELL = (1 << 18);
const int bits_COND_ENEMY_FACING_ME = (1 << 19);
const int bits_COND_SEE_CLIENT = (1 << 21);
const int bits_COND_SEE_NEMESIS = (1 << 22);
const int bits_COND_SPECIAL1 = (1 << 28);
const int bits_COND_SPECIAL2 = (1 << 29);
const int bits_COND_TASK_FAILED = (1 << 30);
const int bits_COND_SCHEDULE_DONE = int(0x80000000);
const int bits_COND_ALL_SPECIAL = (bits_COND_SPECIAL1 | bits_COND_SPECIAL2);
const int bits_COND_CAN_ATTACK = (bits_COND_CAN_RANGE_ATTACK1 | bits_COND_CAN_MELEE_ATTACK1 | bits_COND_CAN_RANGE_ATTACK2 | bits_COND_CAN_MELEE_ATTACK2);

const int bits_MEMORY_PROVOKED = (1 << 0);
const int bits_MEMORY_INCOVER = (1 << 1);
const int bits_MEMORY_SUSPICIOUS = (1 << 2);
const int bits_MEMORY_PATH_FINISHED = (1 << 3);
const int bits_MEMORY_ON_PATH = (1 << 4);
const int bits_MEMORY_MOVE_FAILED = (1 << 5);
const int bits_MEMORY_FLINCHED = (1 << 6);
const int bits_MEMORY_KILLED = (1 << 7);
const int bits_MEMORY_CUSTOM4 = (1 << 28);
const int bits_MEMORY_CUSTOM3 = (1 << 29);
const int bits_MEMORY_CUSTOM2 = (1 << 30);
const int bits_MEMORY_CUSTOM1 = int(0x80000000);

const int bits_CAP_DUCK = (1 << 0);
const int bits_CAP_JUMP = (1 << 1);
const int bits_CAP_STRAFE = (1 << 2);
const int bits_CAP_SQUAD = (1 << 3);
const int bits_CAP_SWIM = (1 << 4);
const int bits_CAP_CLIMB = (1 << 5);
const int bits_CAP_USE = (1 << 6);
const int bits_CAP_HEAR = (1 << 7);
const int bits_CAP_AUTO_DOORS = (1 << 8);
const int bits_CAP_OPEN_DOORS = (1 << 9);
const int bits_CAP_TURN_HEAD = (1 << 10);
const int bits_CAP_RANGE_ATTACK1 = (1 << 11);
const int bits_CAP_RANGE_ATTACK2 = (1 << 12);
const int bits_CAP_MELEE_ATTACK1 = (1 << 13);
const int bits_CAP_MELEE_ATTACK2 = (1 << 14);
const int bits_CAP_FLY = (1 << 15);
const int bits_CAP_DOORS_GROUP = (bits_CAP_USE | bits_CAP_AUTO_DOORS | bits_CAP_OPEN_DOORS);

const int bits_SLOT_HGRUNT_ENGAGE1 = (1 << 0);
const int bits_SLOT_HGRUNT_ENGAGE2 = (1 << 1);
const int bits_SLOT_HGRUNT_GRENADE1 = (1 << 2);
const int bits_SLOT_HGRUNT_GRENADE2 = (1 << 3);
const int bits_SLOT_AGRUNT_HORNET1 = (1 << 4);
const int bits_SLOT_AGRUNT_HORNET2 = (1 << 5);
const int bits_SLOT_AGRUNT_CHASE = (1 << 6);
const int bits_SLOT_HOUND_ATTACK1 = (1 << 7);
const int bits_SLOT_HOUND_ATTACK2 = (1 << 8);
const int bits_SLOT_HOUND_ATTACK3 = (1 << 9);
const int bits_SLOT_SQUAD_SPLIT = (1 << 10);

const int CLASS_VEHICLE = 14;
const int CLASS_BARNACLE = 99;

const int R_AL = -2;
const int R_FR = -1;
const int R_NO = 0;
const int R_DL = 1;
const int R_HT = 2;
const int R_NM = 3;

const int DMG_SLOWBURN = (1 << 21);
const int DMG_SLOWFREEZE = (1 << 22);
const int DMG_MORTAR = (1 << 23);

const int SOLID_NOT = 0;
const int SOLID_TRIGGER = 1;
const int SOLID_BBOX = 2;
const int SOLID_SLIDEBOX = 3;
const int SOLID_BSP = 4;

const int MOVETYPE_NONE = 0;
const int MOVETYPE_WALK = 3;
const int MOVETYPE_STEP = 4;
const int MOVETYPE_FLY = 5;
const int MOVETYPE_TOSS = 6;
const int MOVETYPE_PUSH = 7;
const int MOVETYPE_NOCLIP = 8;
const int MOVETYPE_FLYMISSILE = 9;
const int MOVETYPE_BOUNCE = 10;
const int MOVETYPE_BOUNCEMISSILE = 11;
const int MOVETYPE_FOLLOW = 12;
const int MOVETYPE_PUSHSTEP = 13;

const int FL_FLY = (1 << 0);
const int FL_SWIM = (1 << 1);
const int FL_CONVEYOR = (1 << 2);
const int FL_CLIENT = (1 << 3);
const int FL_INWATER = (1 << 4);
const int FL_MONSTER = (1 << 5);
const int FL_GODMODE = (1 << 6);
const int FL_NOTARGET = (1 << 7);
const int FL_SKIPLOCALHOST = (1 << 8);
const int FL_ONGROUND = (1 << 9);
const int FL_PARTIALGROUND = (1 << 10);
const int FL_WATERJUMP = (1 << 11);
const int FL_FROZEN = (1 << 12);
const int FL_FAKECLIENT = (1 << 13);
const int FL_DUCKING = (1 << 14);
const int FL_FLOAT = (1 << 15);
const int FL_GRAPHED = (1 << 16);
const int FL_IMMUNE_WATER = (1 << 17);
const int FL_IMMUNE_SLIME = (1 << 18);
const int FL_IMMUNE_LAVA = (1 << 19);
const int FL_PROXY = (1 << 20);
const int FL_ALWAYSTHINK = (1 << 21);
const int FL_BASEVELOCITY = (1 << 22);
const int FL_MONSTERCLIP = (1 << 23);
const int FL_ONTRAIN = (1 << 24);
const int FL_WORLDBRUSH = (1 << 25);
const int FL_SPECTATOR = (1 << 26);
const int FL_CUSTOMENTITY = (1 << 29);
const int FL_KILLME = (1 << 30);
const int FL_DORMANT = int(0x80000000);

const int EF_BRIGHTFIELD = 1;
const int EF_MUZZLEFLASH = 2;
const int EF_BRIGHTLIGHT = 4;
const int EF_DIMLIGHT = 8;
const int EF_INVLIGHT = 16;
const int EF_NOINTERP = 32;
const int EF_LIGHT = 64;
const int EF_NODRAW = 128;

const int CHAN_AUTO = 0;
const int CHAN_WEAPON = 1;
const int CHAN_VOICE = 2;
const int CHAN_ITEM = 3;
const int CHAN_BODY = 4;
const int CHAN_STREAM = 5;
const int CHAN_STATIC = 6;

const float ATTN_NONE = 0.0f;
const float ATTN_NORM = 0.8f;
const float ATTN_IDLE = 2.0f;
const float ATTN_STATIC = 1.25f;

const int PITCH_NORM = 100;
const int PITCH_LOW = 95;
const int PITCH_HIGH = 120;

const int SF_MONSTER_WAIT_TILL_SEEN = 1;
const int SF_MONSTER_GAG = 2;
const int SF_MONSTER_HITMONSTERCLIP = 4;
const int SF_MONSTER_PRISONER = 16;
const int SF_MONSTER_WAIT_FOR_SCRIPT = 128;
const int SF_MONSTER_PREDISASTER = 256;
const int SF_MONSTER_FADECORPSE = 512;
const int SF_MONSTER_FALL_TO_GROUND = int(0x80000000);

const int HITGROUP_GENERIC = 0;
const int HITGROUP_HEAD = 1;
const int HITGROUP_CHEST = 2;
const int HITGROUP_STOMACH = 3;
const int HITGROUP_LEFTARM = 4;
const int HITGROUP_RIGHTARM = 5;
const int HITGROUP_LEFTLEG = 6;
const int HITGROUP_RIGHTLEG = 7;

const int BULLET_NONE = 0;
const int BULLET_PLAYER_9MM = 1;
const int BULLET_PLAYER_MP5 = 2;
const int BULLET_PLAYER_357 = 3;
const int BULLET_PLAYER_BUCKSHOT = 4;
const int BULLET_PLAYER_CROWBAR = 5;
const int BULLET_MONSTER_9MM = 6;
const int BULLET_MONSTER_MP5 = 7;
const int BULLET_MONSTER_12MM = 8;

const int TE_BOUNCE_NULL = 0;
const int TE_BOUNCE_SHELL = 1;
const int TE_BOUNCE_SHOTSHELL = 2;

const int BLOOD_COLOR_GREEN = 195;

const int DONT_IGNORE_MONSTERS = 0;
const int IGNORE_MONSTERS = 1;
const int MISSILE_TRACE = 2;

const int HULL_POINT = 0;
const int HULL_HUMAN = 1;
const int HULL_LARGE = 2;
const int HULL_HEAD = 3;

const int DAMAGE_NO = 0;
const int DAMAGE_YES = 1;
const int DAMAGE_AIM = 2;

const int DEAD_NO = 0;
const int DEAD_DYING = 1;
const int DEAD_DEAD = 2;
const int DEAD_RESPAWNABLE = 3;
const int DEAD_DISCARDBODY = 4;

const int WEAPON_CROWBAR = 1;
const int WEAPON_NOCLIP = -1;
const int CROWBAR_WEIGHT = 0;
const int FEV_NOTHOST = (1 << 0);

const int PLAYER_IDLE = 0;
const int PLAYER_WALK = 1;
const int PLAYER_JUMP = 2;
const int PLAYER_SUPERJUMP = 3;
const int PLAYER_DIE = 4;
const int PLAYER_ATTACK1 = 5;

const int MSG_BROADCAST = 0;
const int MSG_ONE = 1;
const int MSG_ALL = 2;
const int MSG_INIT = 3;
const int MSG_PVS = 4;
const int MSG_PAS = 5;
const int MSG_PVS_R = 6;
const int MSG_PAS_R = 7;
const int MSG_ONE_UNRELIABLE = 8;
const int MSG_SPEC = 9;

const int WEAPON_GLOCK = 2;
const int GLOCK_MAX_CLIP = 17;
const int GLOCK_DEFAULT_GIVE = 17;
const int GLOCK_WEIGHT = 10;
const int _9MM_MAX_CARRY = 250;
const int AMMO_GLOCKCLIP_GIVE = 17;

const int QUIET_GUN_VOLUME = 200;
const int NORMAL_GUN_VOLUME = 1000;
const int LOUD_GUN_VOLUME = 2000;
const int DIM_GUN_FLASH = 256;
const int NORMAL_GUN_FLASH = 512;
const int BRIGHT_GUN_FLASH = 1024;

const float AUTOAIM_2DEGREES = 0.0348994967025f;
const float AUTOAIM_5DEGREES = 0.08715574274766f;
const float AUTOAIM_8DEGREES = 0.1391731009601f;
const float AUTOAIM_10DEGREES = 0.1736481776669f;

const int FCAP_CUSTOMSAVE = 0x00000001;
const int FCAP_ACROSS_TRANSITION = 0x00000002;
const int FCAP_MUST_SPAWN = 0x00000004;
const int FCAP_DONT_SAVE = int(0x80000000);
const int FCAP_IMPULSE_USE = 0x00000008;
const int FCAP_CONTINUOUS_USE = 0x00000010;
const int FCAP_ONOFF_USE = 0x00000020;
const int FCAP_DIRECTIONAL_USE = 0x00000040;
const int FCAP_MASTER = 0x00000080;
const int FCAP_FORCE_TRANSITION = 0x00000080;

const int SND_STOP = (1 << 5);
const int SND_CHANGE_VOL = (1 << 6);
const int SND_CHANGE_PITCH = (1 << 7);
const int SND_SPAWNING = (1 << 8);
