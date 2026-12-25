#pragma once

#ifdef HL_ENABLE_CLIENT_SCRIPTING
struct ref_params_s;
struct usercmd_s;
struct cl_entity_s;
struct event_args_s;

void HL_ClientScript_Initialize();
void HL_ClientScript_HudInit();
void HL_ClientScript_VidInit();
void HL_ClientScript_HudThink();
void HL_ClientScript_Reset();
void HL_ClientScript_Redraw(float time, int intermission);
void HL_ClientScript_Frame(double time);
void HL_ClientScript_Shutdown();

void HL_ClientScript_CalcRefdef(struct ref_params_s* pparams);
void HL_ClientScript_CreateMove(float frametime, struct usercmd_s* cmd, int active);
int HL_ClientScript_AddEntity(int type, struct cl_entity_s* ent, const char* modelname);
int HL_ClientScript_KeyEvent(int down, int keynum, const char* pszCurrentBinding);
void HL_ClientScript_RegisterStockUserMsg(const char* name, int (*stockFn)(const char*, int, void*));
void HL_ClientScript_RegisterStockEvent(const char* name, void (*stockFn)(struct event_args_s*));
int HL_ClientScript_IsHudElementReplaced(const void* hudElemPtr);
#endif
