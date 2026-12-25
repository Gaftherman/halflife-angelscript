/***
*
*	Copyright (c) 1996-2002, Valve LLC. All rights reserved.
*	
*	This product contains software technology licensed from Id 
*	Software, Inc. ("Id Technology").  Id Technology (c) 1996 Id Software, Inc. 
*	All Rights Reserved.
*
*   Use, distribution, and modification of this source code and/or resulting
*   object code is restricted to non-commercial enhancements to products from
*   Valve LLC.  All other use, distribution, or modification is prohibited
*   without written permission from Valve LLC.
*
****/
#include "../hud.h"
#include "../cl_util.h"
#include "event_api.h"
#ifdef HL_ENABLE_CLIENT_SCRIPTING
#include "../client_script_bridge.h"
#define HL_HOOK_EVENT(name, fn) HL_ClientScript_RegisterStockEvent(name, fn)
#else
#define HL_HOOK_EVENT(name, fn) gEngfuncs.pfnHookEvent(name, fn)
#endif

extern "C"
{
// HLDM
void EV_FireGlock1( struct event_args_s *args  );
void EV_FireGlock2( struct event_args_s *args  );
void EV_FireShotGunSingle( struct event_args_s *args  );
void EV_FireShotGunDouble( struct event_args_s *args  );
void EV_FireMP5( struct event_args_s *args  );
void EV_FireMP52( struct event_args_s *args  );
void EV_FirePython( struct event_args_s *args  );
void EV_FireGauss( struct event_args_s *args  );
void EV_SpinGauss( struct event_args_s *args  );
void EV_Crowbar( struct event_args_s *args );
void EV_FireCrossbow( struct event_args_s *args );
void EV_FireCrossbow2( struct event_args_s *args );
void EV_FireRpg( struct event_args_s *args );
void EV_EgonFire( struct event_args_s *args );
void EV_EgonStop( struct event_args_s *args );
void EV_HornetGunFire( struct event_args_s *args );
void EV_TripmineFire( struct event_args_s *args );
void EV_SnarkFire( struct event_args_s *args );



void EV_TrainPitchAdjust( struct event_args_s *args );
}

/*
======================
Game_HookEvents

Associate script file name with callback functions.  Callback's must be extern "C" so
 the engine doesn't get confused about name mangling stuff.  Note that the format is
 always the same.  Of course, a clever mod team could actually embed parameters, behavior
 into the actual .sc files and create a .sc file parser and hook their functionality through
 that.. i.e., a scripting system.

That was what we were going to do, but we ran out of time...oh well.
======================
*/
void Game_HookEvents( void )
{
	HL_HOOK_EVENT( "events/glock1.sc",					EV_FireGlock1 );
	HL_HOOK_EVENT( "events/glock2.sc",					EV_FireGlock2 );
	HL_HOOK_EVENT( "events/shotgun1.sc",				EV_FireShotGunSingle );
	HL_HOOK_EVENT( "events/shotgun2.sc",				EV_FireShotGunDouble );
	HL_HOOK_EVENT( "events/mp5.sc",					EV_FireMP5 );
	HL_HOOK_EVENT( "events/mp52.sc",					EV_FireMP52 );
	HL_HOOK_EVENT( "events/python.sc",					EV_FirePython );
	HL_HOOK_EVENT( "events/gauss.sc",					EV_FireGauss );
	HL_HOOK_EVENT( "events/gaussspin.sc",				EV_SpinGauss );
	HL_HOOK_EVENT( "events/train.sc",					EV_TrainPitchAdjust );
	HL_HOOK_EVENT( "events/crowbar.sc",				EV_Crowbar );
	HL_HOOK_EVENT( "events/crossbow1.sc",				EV_FireCrossbow );
	HL_HOOK_EVENT( "events/crossbow2.sc",				EV_FireCrossbow2 );
	HL_HOOK_EVENT( "events/rpg.sc",					EV_FireRpg );
	HL_HOOK_EVENT( "events/egon_fire.sc",				EV_EgonFire );
	HL_HOOK_EVENT( "events/egon_stop.sc",				EV_EgonStop );
	HL_HOOK_EVENT( "events/firehornet.sc",				EV_HornetGunFire );
	HL_HOOK_EVENT( "events/tripfire.sc",				EV_TripmineFire );
	HL_HOOK_EVENT( "events/snarkfire.sc",				EV_SnarkFire );
}
