#pragma once

#ifdef HL_ENABLE_CLIENT_SCRIPTING
void HL_ClientScript_Initialize();
void HL_ClientScript_HudInit();
void HL_ClientScript_VidInit();
void HL_ClientScript_Redraw(float time, int intermission);
void HL_ClientScript_Frame(double time);
void HL_ClientScript_Shutdown();
#endif
