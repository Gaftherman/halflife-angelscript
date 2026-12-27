# Stage 19B | All 14 weapons and their gameplay dependencies in AngelScript

## Start condition and scope

Start implementation only after [Stage 19A](STAGE19A-AGENT-PLAN.md) has a recorded practical-limit decision, an accepted exact SHA and clean-checkout results. Use that SHA as the immediate control and retain 34bb111 as the historical reference. If 19A lacks acceptance, finish its open checks first. Read [AGENTS.md](../AGENTS.md), [PLAN](PLAN.md), [BUILD](BUILD.md), [TESTING](TESTING.md), [HANDOFF](HANDOFF.md) and the shared verification section of 19A. The lead agent may continue alone or resume in a fresh context.

The owner chose the full port. Move all weapon-specific behavior, ammunition, projectiles, explosives, effects, event decisions, prediction, save and restore into AngelScript. Retain engine services, generic ABI adapters, rendering and sound primitives, general entity management and the runtime in C++. Preserve native behavior for other game systems. Stage 20 still owns unrelated items and chargers.

Use one category switch, `HL_SCRIPTED_WEAPONS`, across server and client. Keep OFF as a native reference and rollback configuration. The assignment does not change the SDK optimization patch default. Never confuse the weapon switch with `HL_AS_JIT_OPT_PATCH`. Keep the native source available for the control build.

## 19B.0 | Establish the inventory and independent oracle

1. Start an isolated branch such as `codex/hl1-stage19b-weapons` from accepted 19A. Verify remote, ancestry, pins and working tree. Preserve existing changes and original Valve reference paths. Keep implementation and evidence separate from 19A.
2. Build a per-weapon inventory from actual server and client source lists, compile commands, registration macros, runtime bindings, mod plugin lists, event hooks, network fields and save descriptors. Check [CMakeLists.txt](../CMakeLists.txt) and [Stage4Client.cmake](../cmake/Stage4Client.cmake). Both compile dlls/wpn_shared/hl_wpn_glock.cpp. Avoid treating the other Glock source as the active reference.
3. Count 14 active IDs from [weapons.h](../dlls/weapons.h) and [client prediction](../cl_dll/hl/hl_weapons.cpp). Preserve gaps, aliases, slot order, ammo indices, pickup class names and case. WEAPON_CHAINGUN is a reserved gap. Aliases do not add weapons. Inventory shared consumers before excluding any native object file.
4. Capture an OFF run with all weapon replacement plugins disabled, including Glock and crowbar. Prove which implementation handles each event. Keep other plugins and gameplay settings matched. Record engine build, game directory, map, skill, game rules, prediction settings, client commands, seeds and timing. Preserve immutable native demos, saves and traces outside Git.
5. For each ID maintain a row with source files, script modules, aliases, dependencies, scripts and assets packaged, OFF reference, ON registration, server tests, client tests, save cases, symbol check, verdict and evidence. A weapon is complete only when its dependency rows pass.

## 19B.1 | Prove persistence before scaling the port

Start with a narrow integration slice for the shotgun and RPG. The purpose is to surface format and callback risks before repeating the design. Keep the remaining weapons available in the development control until each dependency is covered. The final ON build must pass the full exclusion audit.

### Native format and lifecycle

- Inspect [ScriptRuntime.cpp](../scripting/hl1/ScriptRuntime.cpp), dlls/script_bridge.cpp, dlls/cbase.cpp, dlls/util.cpp, dlls/player.cpp, dlls/weapons.cpp and per-entity descriptors. In 34bb111 the save and restore-complete hooks are empty. Restore-begin invalidates instances. Verify what 19A retained. Hot reload metadata alone does not implement game saves.
- Capture real native saves in a save-capable single-player client or listen server. Confirm a file was written and can be loaded in a fresh process. Keep backups. A headless HLDS run, mocked serializer or successful console command alone cannot certify a saved game.
- Build a schema map for each class and inherited block. Preserve block order, names, field types, counts, default omission and engine-relative time and position semantics. Inspect repeated descriptors such as m_flNextReload. Match the native reader and writer before simplifying anything. Distinguish persistent data from temporary render handles that native code recreates.
- Use generic native serialization services with script-owned data and descriptors. Restore references through the engine entity table, then create fresh validated script handles. Resolve player inventory chains, active and last weapon, weapon boxes, owners, launchers, attached mines and live projectiles. Defer callbacks until their required links are valid. Reject stale epochs and reused slots. Never serialize process pointers, script object addresses, temporary function IDs or JIT code.
- Inventory FIELD_FUNCTION names for Think, Touch, Use and Blocked, including delayed crowbar actions. Test native name lookup on each target. Where feasible, translate historical names to script actions at the serialization boundary and write the native name on export. Keep game logic in scripts. Do not rely on a script-only callback name or mandatory sidecar when claiming native compatibility.
- Prove that a native reader with no script runtime changes can open the script-written save. If a compatibility export is unavoidable, document the exact ABI requirement and seek a scope decision before relaxing the zero-native-weapon-symbol requirement. Do not silently keep a C++ weapon implementation or drop state.

### Save compatibility matrix

Use identical world state and the same supported engine, platform, map and mod configuration for each comparison. Record the exact native versions tested, including original unmodified readers where available. Test original saves on copies in isolated game directories. Report compatibility by version and direction. Cross-platform save portability requires its own evidence.

| Sequence | Required proof |
|---|---|
| Native to native | Establish the behavior actually preserved by the reference |
| Script to script | Restore script state and resume pending actions after a cold restart |
| Native to script | Load existing inventory, ammo, timers and live entities without duplication |
| Script to native | Unmodified native reader resumes the same supported state without auxiliary files |
| Native to script to native | Save again after advancing gameplay, restart at each leg, compare with matched native control |
| Script to native to script | Repeat in reverse, test for accumulated timer, ammo, ownership and callback drift |

For each sequence compare state immediately after load, after the next input or scheduled callback and after a level transition where supported. Include empty inventory, dropped weapons, partial reload, charge, delayed melee, flight, active mine, remote charge, missing owner, simultaneous effects and slot reuse. Verify a callback fires once with correct state and no stale references.

**Feasibility rule.** Bidirectional compatibility is required wherever technically viable. Preserve originals and prevent silent loss. For a failing case record the smallest save, failing field or callback, direction, native control, tested approaches and safe alternatives. Warn before writing incompatible output. Mark an unresolved direction BLOCKED and obtain the owner's decision on any exception. Do not claim universal compatibility from a subset. Continue unrelated work where safe.

## 19B.2 | Design the shared server and client boundary

1. Separate deterministic weapon state transitions from authoritative world changes and client presentation. Share script logic where native semantics agree. Keep engine time bases, frame deltas, command seeds, prediction replay, multiplayer rules, ammo and skill settings explicit. Preserve the existing 1:1 binding style and registration checks in Release.
2. Implement the category switch in both build graphs and the package. OFF resolves native classes with no script double registration. ON requires the scripting runtime and a complete matching script bundle. Validate the module set before exposing weapons. Fail clearly on missing or incompatible modules. Keep the previous live generation on rejected reload. Never fall back silently to a second implementation.
3. Expose reusable engine operations through typed interfaces with validated lifetimes. Avoid host methods that implement an entire weapon under a generic name. Keep gameplay identifiers and behavior out of scripting/jit and scripting/core. Preserve the engine ABI and existing map class entry points through generic registration or generated adapters.
4. Replace native concrete weapon assumptions in server, client prediction, precache, event dispatch, AI drops, save code and ammo logic. Prefer existing interfaces or generated build-directory changes over edits to Valve reference files. Check generated ABI, compile each source once and retain stock build behavior.
5. For RPG, audit dlls/client.cpp and both read/write paths in cl_dll/hl/hl_weapons.cpp, including vuser2 laser and rocket fields. Replace CRpg casts with a validated generic state contract consistent with the native field layout. Cover CRpgRocket::GetLauncher and ownership. Test rockets from func_tankrocket with no launcher. Release the player's count once on terminal paths, never for an unrelated turret rocket.
6. Keep server damage, projectile authority and item state separate from predicted visuals. Issue one-shot events only when allowed by runfuncs and the native event rules. Reconstruct persistent effects after reload or restore without replaying transient damage, recoil or sounds. Preserve exact resource paths and precache requirements.

**Exit:** demonstrate an ON server and client on the same commands, successful and rejected reload, a usable OFF control and real two-way saves for the initial slice. Resolve any ABI or save exceptions before broad rollout.

## 19B.3 | Implement and verify all fourteen

Suggested integration order starts with existing controls, the persistence slice, then related families. The order may change with dependency evidence. Each row includes primary and secondary actions, deploy, holster, idle, empty behavior, reload, ammo accounting, timings, animations, effects, death, drop and prediction wherever supported. Preserve native absences and restrictions.

| ID | Weapon | Dependencies and discriminating scenarios |
|---:|---|---|
| 1 | Crowbar | Revalidate weapon_crowbar.as, hit and miss, delayed SwingAgain and Smack, decals and multiplayer cadence |
| 2 | Glock | Revalidate weapon_glock.as, 9mmhandgun alias, shared 9 mm clips, fire modes, empty slide and prediction event parity |
| 7 | Shotgun | Buckshot pickup, double fire, per-shell reload, interruption, pump and save between shells |
| 8 | RPG | Rocket ammo, laser_spot, rpg_rocket, tracking, active count, launcher loss, reload and holster restrictions |
| 3 | Python | weapon_357 alias, ammo_357, zoom rules, FOV reset and recoil |
| 4 | MP5 | weapon_9mmAR, shared clips and box, grenade aliases, contact grenade, underwater and empty secondary |
| 6 | Crossbow | Bolts, scope, hit behavior by game mode, sticking, impact and explosion |
| 9 | Gauss | Shared energy ammo, charging, overcharge, recoil, wall penetration and reflected traces |
| 10 | Egon | Shared energy reserve, ammo pickup, continuous fire, beam lifecycle, resource cleanup and damage cadence |
| 11 | Hornetgun | Regeneration, alternate firing pattern, hornet tracking and direct flight, shared alien-grunt ownership |
| 12 | Hand grenade | Pin, timed fuse, hold, release, throw strength, detonation and shared grenade services |
| 13 | Tripmine | Placement, moving supports, owner, activation, beam interruption, explosion and restored links |
| 14 | Satchel | monster_satchel, remote selection, multiple charges, detonation, owner death, disconnect and cleanup |
| 15 | Snark | monster_snark, placement failure, movement, targeting, bites, ownership transfer and timed death |

For each row capture a native trace, implement one complete script path, test it in M0 before M1/M2/M3, then compare OFF and ON on both sides of the network. Archive the first divergent command and reduce it to a regression case. Keep shared ammunition and projectiles in one authoritative implementation per behavior.

### Shared consumers

- Exercise map-spawned aliases, func_breakable drops, Barney and grunt drops, ammo at capacity, weapon boxes, respawn and duplicate pickups. Verify names, quantities and precache order. Preserve reserved IDs and existing event contracts.
- Test timed and contact grenades from player weapons and native and scripted grunts. Test hornets from players and alien grunts. Audit dlls/ggrenade.cpp, dlls/hornet.cpp and dlls/script_bridge.cpp. Preserve caller-specific ownership, trajectory, damage and timing through generic creation services.
- Include mixed inventories, shared ammo depletion across two weapons, rapid switching, respawn, disconnect, save/load and map changes with projectiles still active. Prevent double registration, double damage and stale callbacks.

## 19B.4 | Prove gameplay, prediction and removal of native logic

1. Record and replay identical command numbers, inputs, random seeds, time steps and initial state. Compare native versus script M0 first, then script M0 versus each JIT mode. Capture state before and after each command and after server correction. Compare discrete state exactly and establish operation-specific float tolerances before testing. Normalize entity identity and engine-relative time, never the outcome.
2. Run prediction with runfuncs enabled and suppressed, repeated commands, correction, latency, packet loss, quick switching and connection changes. Compare clip, reserve, attack deadlines, active weapon, FOV, recoil, spread, animations, traces, projectiles, damage and event order. Check exactly-once audio, effects and authoritative writes. Use actual clients and HLDS on supported Win32 and Linux hosts, plus single-player save tests. Mocks supplement live proof.
3. Require the full save matrix for all fourteen and their dependencies. Compare hot reload independently from disk restore. Include rejected module updates during active effects and verify that the prior generation resumes intact.
4. Audit ON/OFF compile commands, object lists, symbols before stripping, exports, linker maps, registration targets and live callbacks on both platforms. Check concrete weapon classes, projectile, ammo and event implementations, including shared translation units. Distinguish mandatory engine class exports from gameplay symbols. Require zero concrete C++ weapon implementations or disguised duplicate paths in ON. Demonstrate that removing a test script causes a clear failure rather than invoking native gameplay.
5. Extend scenario fuzzing with valid command sequences, save/load cut points, owner loss, pending events and reload. Add disposable mutants for incorrect ammo sharing, time base, duplicate prediction, wrong projectile owner, lost callback, stale restored handle and native bypass. Use the smallest detecting test and never run mutants on live hosts.

## 19B.5 | Measure the full mod and deliver

- Apply [19A shared verification and delivery](STAGE19A-AGENT-PLAN.md#shared-verification-and-delivery-for-19a-and-19b) to the exact 19B candidate. Exercise both weapon configurations and both SDK patch states on supported game targets. Retain portable JIT checks on the other tracks. Record each supported combination and any genuine platform limit. Keep weapon configuration distinct from JIT mode.
- Compare matched native and script packs with all 14 weapons available. Use combat, projectile-heavy and prediction-heavy windows, multiple players, idle frames, transitions, cold start and long runs. Record invocation counts, compilation pauses, code and heap size, p50/p95/p99, guard misses and VM exits. Use production binaries and pair runs as in 19A. Separate engine time, port overhead and JIT regressions. Revisit earlier assumptions using the real profiles. Do not alter gameplay to meet a timing goal.
- Update English documentation with load order, pack hashes, configuration, install, save-version compatibility, exceptions and rollback. Roll back server, client, configuration and scripts together. Preserve save backups and test recovery with supported native readers. Do not overwrite incompatible user data.
- Deliver the accepted 19A reference, final 19B SHA, per-ID matrix, dependency graph, prediction traces, save round trips, symbol audit, performance results, mutation ledger, verification verdict and release status. Preserve logs outside Git. Report incomplete cases explicitly. Only publish within owner authorization after the complete verification protocol. Stop before Stage 20.
