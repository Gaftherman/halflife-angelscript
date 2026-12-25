# Third-Party Licenses and Provenance

| Component | Source / Pin | License |
| --- | --- | --- |
| Half-Life SDK | Valve LLC repository base | Half-Life 1 SDK license (see `README.md`) |
| AngelScript | `anjo76/angelscript` @ `4857f0b48a3122967478417c1270ecef1f4fe590` (2.39.0) | zlib |
| asbind20 | `HenryAWE/asbind20` @ `345570625e978efc0fe1a6f1536f9450490708a4` | MIT |
| angelscript-jit (angelsea) | `angelscript-tools/angelscript-jit` @ `680351afa50b01563a85c7d5686e13ec1bc88861` | BSD-2-Clause |
| MIR (vendored by angelscript-jit) | `vendor/mir` @ `e317b0455fa22dcf4b75b4cb5dc960465041fa34` | MIT |
| fmt (vendored by angelscript-jit) | `vendor/fmt` @ `407c905e45ad75fc29bf0f9bb7c5c2fd3475976f` (12.1.0) | MIT |

No original Valve game assets (`.bsp`, `.wad`, `.mdl`, `.wav`, `.spr`) are bundled in this mod distribution.

Note: External reference repositories `DrAbcOfficial/angelscript_jit_x86` and `DrAbcOfficial/sven_jit` are GPL-3.0 and are NOT copied into or linked with this repository. Stage 14 will integrate `asmjit/asmjit` (Zlib license) directly.
