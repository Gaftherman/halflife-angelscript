# Third-Party Licenses and Provenance

| Component | Source / Pin | License |
| --- | --- | --- |
| Half-Life SDK | Valve LLC repository base | Half-Life 1 SDK license (see `README.md`) |
| AngelScript | `anjo76/angelscript` @ `4857f0b48a3122967478417c1270ecef1f4fe590` (2.39.0) | zlib |
| asbind20 | `HenryAWE/asbind20` @ `345570625e978efc0fe1a6f1536f9450490708a4` | MIT |
| AsmJit | `asmjit/asmjit` @ `c5e044a02494a0f01c2399940b7cd50e59880d67` | Zlib |

No original Valve game assets (`.bsp`, `.wad`, `.mdl`, `.wav`, `.spr`) are bundled in this mod distribution.

Note: Offline AOT and `angelscript-jit` (`angelsea` / MIR / fmt) were removed from the active branch in Stage 14 and preserved on the frozen `archive/hl1-aot-legacy` branch (`2ae24c82bca76d954e193a180735c3e8909cb336`). External reference repositories `DrAbcOfficial/angelscript_jit_x86` and `DrAbcOfficial/sven_jit` are GPL-3.0 and are NOT copied into or linked with this repository. Stage 14's `scripting/jit/` backend is written clean-room on top of `asmjit/asmjit` (Zlib).
