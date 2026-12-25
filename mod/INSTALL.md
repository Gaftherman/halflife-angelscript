# Installing Half-Life AngelScript (Modern Directory Layout)

This project ships as a clean standalone mod directory with a declarative `mod.json` manifest; no legacy VPKs or packed-module archives are required.

## Prerequisites

- An existing retail or Steam installation of Half-Life 1 (providing base `valve/` assets).
- Compiled server/client binaries for your platform (`dlls/hl.dll` + `cl_dlls/client.dll` on Win32, or `dlls/hl.so` + `cl_dlls/client.so` on Linux x86).

## Install

Use the reproducible packager/installer:

```bash
python tools/package_mod.py --source mod/half-life-angelscript --server-bin path/to/hl.dll --client-bin path/to/client.dll --install "<Half-Life>/half-life-angelscript" --verify-install
```

The installer verifies SHA-256 hashes, blocks prohibited Valve asset extensions (`.bsp`, `.wad`, `.mdl`, `.wav`, `.spr`), writes `install-manifest.json`, and leaves `valve/` untouched.

## Launch

- **Dedicated server (HLDS):**
  `hlds.exe -game half-life-angelscript -console +map c1a1b`
- **Client:**
  `hl.exe -game half-life-angelscript +cl_as_enable 1`

## Runtime Controls

- Server: `hl_as_enable` (`0`/`1`), `hl_as_jit_mode` (`0`=interp, `1`=safe+fast, `2`=max-perf), `as_jit_status`, `as_profile [reset]`.
- Client: `cl_as_enable` (`0`/`1`), `cl_as_jit_mode` (`0`/`1`/`2`), `cl_as_status`, `cl_as_reload`, `cl_as_defs`, `cl_as_profile [reset]`.

## Rollback

```bash
python tools/package_mod.py --rollback "<Half-Life>/half-life-angelscript" --backup "<backup-dir>"
```
