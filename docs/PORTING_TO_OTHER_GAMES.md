# Porting This AngelScript Architecture to Other C++ Games

This repository splits reflection, runtime management, and game integration into three decoupled pieces so the same design can be reused across any C++ game engine.

## 1. Annotation Header (`public/as_reflect.h`)

Drop `public/as_reflect.h` into your game's shared include path. All macros expand to empty unless both `__clang__` and `HL_AS_CODEGEN_PARSE` are defined, keeping production compilers (MSVC, GCC, Clang without the codegen flag) free of ABI or warning changes.

Annotate base classes and replaceable entities directly in C++:

```cpp
class AS_CLASS(expose_all) MyBaseEntity { ... };
class AS_ENTITY(enemy_grunt, expose_all, hook_virtuals, replaceable) MyGrunt : public MyBaseEntity { ... };
```

## 2. Game-Agnostic Code Generator (`tools/as_codegen/`)

`tools/as_codegen/` contains no engine- or entity-specific names. Provide a single types mapping file (see `codegen/hl1_types.json` as an example) describing:

- `root_base_class`: common polymorphic root used for RTTI-validated field access.
- `factory_macro`: macro connecting map classnames to C++ classes (for example `LINK_ENTITY_TO_CLASS`).
- `type_mappings`: primitive and engine value-type mappings to AngelScript types.
- `excluded_field_patterns`: optional glob patterns for internal pointers or non-scriptable fields.
- `expected_calling_convention`: ABI guard per target platform.

Run the generator against your project's `compile_commands.json`:

```bash
python3 tools/as_codegen/cli.py \
  --types-config codegen/<game>_types.json \
  --compile-commands build/analysis_compile_commands.json \
  --source-root . \
  --output-dir build/generated \
  --target-abi linux_gcc_x86 \
  --depfile build/generated/codegen.d
```

The generator emits:

- `scripts/hl_generated_base.as` and `scripts/hl_generated_extern.as` reflecting your inheritance tree and fields.
- `cpp/as_hooks_gen.{h,cpp}` with flat `GeneratedHookId` descriptors.
- `cpp/stage5_fields_gen.{h,cpp}` with O(1) function-pointer field tables and RTTI validation.
- Instrumented build-tree copies of translation units containing `AS_ENTITY` classes, leaving source files untouched.

## 3. Core Runtime (`scripting/core/`) vs Game Adapter (`scripting/<game>/`)

- Reuse `scripting/core/` as-is: `ScriptEngine`, `ScriptContextPool`, `ScriptModuleManager`, `ScriptJitManager`, `ScriptMetadata`, and `HookTable`.
- Replace `scripting/hl1/` with a thin adapter for your game's host interface, handle type, entity wrappers, and factory proxy.
- Use `HL_Script_IsHookActive(hookId)` for single-branch unhooked bypasses and `HL_Script_TrySpawnEntity(mapName, userPtr)` for `[ReplaceEntity("...")]` overrides.
