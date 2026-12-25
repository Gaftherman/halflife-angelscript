# AngelScript and ABI

- Respect the scope of the active stage. Include official AngelScript, asbind20, and addons at the exact revisions pinned in `docs/PLAN.md`, using official gitlinks and recursive checkout.
- Maintain strict 1:1 Half-Life 1 API naming parity in both server and client AngelScript bindings. Never introduce invented wrapper namespaces or flattened underscore shortcuts:
  - Server forbids `Player::`, `Network::`, and `Engine::` namespaces (use `CBasePlayer@`, `CBaseEntity@`, `gpGlobals`, `gSkillData`, `g_pGameRules`, `gmsg*`, `MESSAGE_BEGIN`..`MESSAGE_END`, etc.).
  - Client forbids `Client::`, `Hud::`, `gHUD_*`, `pEfxAPI::`, `pEventAPI::`, and `pTriAPI::` (use `gHUD`, `SCREENINFO`, `gEngfuncs`, `gEngfuncs.pEfxAPI`, `gEngfuncs.pEventAPI`, `gEngfuncs.pTriAPI`, `ScreenWidth`, `ScreenHeight`, `FillRGBA`, `SPR_*`, `READ_*`, `UnpackRGB`, etc.).
- Check registration return codes in Release builds as well as Debug. Make ownership of the engine, contexts, functions, and modules explicit, and document their release order.
- Before crediting a binding, test its calling conventions and boundary types on both Win32 and Linux x86 (plus strict Linux x64 sanitizers). Record the version and the module loaded by each host.
