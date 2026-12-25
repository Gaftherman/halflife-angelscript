#pragma once

struct edict_s;
struct entvars_s;
class CGameRules;

void HL_Script_GiveFnptrsToDll();
void HL_Script_GetEntityAPI2();
void HL_Script_GetNewDLLFunctions();
void HL_Script_GameDLLInit();
CGameRules* HL_Script_WrapGameRules(CGameRules* inner);
void HL_Script_DestroyGameRules(CGameRules** ppGameRules);
void HL_Script_OnWorldSpawnBegin();
void HL_Script_OnWorldPrecache(bool fromSpawn);
void HL_Script_OnWorldSpawnEnd();
void HL_Script_OnEntitySpawn(struct edict_s* pent);
void HL_Script_OnEntitySave(struct edict_s* pent);
void HL_Script_OnEntityRestoreBegin(struct edict_s* pent);
void HL_Script_OnEntityRestoreComplete(struct edict_s* pent);
void HL_Script_OnServerActivate(struct edict_s* pEdictList, int edictCount, int clientMax);
void HL_Script_OnStartFrame();
bool HL_Script_OnClientConnect(struct edict_s* pEntity, const char* pszName, const char* pszAddress);
void HL_Script_OnClientPutInServer(struct edict_s* pEntity);
bool HL_Script_OnClientCommand(struct edict_s* pEntity);
void HL_Script_OnClientDisconnect(struct edict_s* pEntity);
void HL_Script_OnServerDeactivate();
void HL_Script_OnFreeEntPrivateData(struct edict_s* pEnt);
void HL_Script_OnGameShutdown();

extern "C" int HL_Script_Dispatch_CZombie_TakeDamage(int edictIndex, struct entvars_s* pevInflictor,
                                                     struct entvars_s* pevAttacker, float flDamage, int bitsDamageType,
                                                     int (*origFn)(void* self, struct entvars_s* pevInflictor,
                                                                   struct entvars_s* pevAttacker, float flDamage,
                                                                   int bitsDamageType),
                                                     void* self);
