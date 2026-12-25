from typing import Dict, List, Tuple

from .ast_scanner import ClassInfo, FieldInfo, MethodInfo, ScanResult
from .emit_as import _order_classes


def _c_bridge_sym(class_name: str, suffix: str) -> str:
    return f"HL_Script_Tu_{class_name}_{suffix}"


def _emit_tu_field_bridge(cinfo: ClassInfo, fields: List[FieldInfo], field_ids: Dict[str, int], root_cls: str) -> str:
    cname = cinfo.name
    ns = f"hl_tu_access_{cname}"
    lines = [
        f"namespace {ns} {{",
        "template <typename Tag, typename MemPtr, MemPtr Ptr>",
        "struct FieldAccess {",
        "    friend MemPtr GetFieldPtr(Tag) noexcept { return Ptr; }",
        "};",
    ]
    for f in fields:
        tag = f"Tag_{f.field_id}"
        mtype = f"{f.mapped.cpp_type} {cname}::*"
        lines.append(f"struct {tag} {{}};")
        lines.append(f"typedef {mtype} PtrType_{f.field_id};")
        lines.append(f"PtrType_{f.field_id} GetFieldPtr({tag}) noexcept;")
        lines.append(f"template struct FieldAccess<{tag}, PtrType_{f.field_id}, &{cname}::{f.name}>;")
    lines = [ln for ln in lines if ln is not None]
    lines.append("}")
    lines.append("")
    lines.append(f"static {cname}* As_{cname}(void* self) {{")
    lines.append("    if (self == NULL) return NULL;")
    lines.append(f"    return dynamic_cast<{cname}*>(static_cast<{root_cls}*>(self));")
    lines.append("}")
    lines.append("")

    for f in fields:
        fid = f.field_id
        tag = f"{ns}::Tag_{fid}()"
        kind = f.mapped.cpp_kind
        ctype = f.mapped.cpp_type
        if kind in ("Int", "Enum"):
            lines.append(f"static int GetInt_{fid}(void* self) {{ {cname}* o = As_{cname}(self); return o ? static_cast<int>(o->*{ns}::GetFieldPtr({tag})) : 0; }}")
            if f.is_const:
                lines.append(f"static int SetInt_{fid}(void*, int) {{ return 0; }}")
            else:
                lines.append(f"static int SetInt_{fid}(void* self, int v) {{ {cname}* o = As_{cname}(self); if (!o) return 0; o->*{ns}::GetFieldPtr({tag}) = static_cast<{ctype}>(v); return 1; }}")
        elif kind == "Float":
            lines.append(f"static float GetFloat_{fid}(void* self) {{ {cname}* o = As_{cname}(self); return o ? static_cast<float>(o->*{ns}::GetFieldPtr({tag})) : 0.0f; }}")
            if f.is_const:
                lines.append(f"static int SetFloat_{fid}(void*, float) {{ return 0; }}")
            else:
                lines.append(f"static int SetFloat_{fid}(void* self, float v) {{ {cname}* o = As_{cname}(self); if (!o) return 0; o->*{ns}::GetFieldPtr({tag}) = v; return 1; }}")
        elif kind == "Bool":
            lines.append(f"static int GetBool_{fid}(void* self) {{ {cname}* o = As_{cname}(self); return (o && (o->*{ns}::GetFieldPtr({tag})) != 0) ? 1 : 0; }}")
            if f.is_const:
                lines.append(f"static int SetBool_{fid}(void*, int) {{ return 0; }}")
            else:
                lines.append(f"static int SetBool_{fid}(void* self, int v) {{ {cname}* o = As_{cname}(self); if (!o) return 0; o->*{ns}::GetFieldPtr({tag}) = static_cast<{ctype}>(v ? 1 : 0); return 1; }}")
        elif kind == "Vec":
            lines.append(f"static void GetVec_{fid}(void* self, float* ox, float* oy, float* oz) {{ {cname}* o = As_{cname}(self); if (!o) {{ *ox = 0.0f; *oy = 0.0f; *oz = 0.0f; return; }} const Vector& v = o->*{ns}::GetFieldPtr({tag}); *ox = v.x; *oy = v.y; *oz = v.z; }}")
            if f.is_const:
                lines.append(f"static int SetVec_{fid}(void*, float, float, float) {{ return 0; }}")
            else:
                lines.append(f"static int SetVec_{fid}(void* self, float x, float y, float z) {{ {cname}* o = As_{cname}(self); if (!o) return 0; o->*{ns}::GetFieldPtr({tag}) = Vector(x, y, z); return 1; }}")
        elif kind == "String":
            lines.append(f"static const char* GetStr_{fid}(void* self) {{ {cname}* o = As_{cname}(self); if (!o) return \"\"; string_t st = o->*{ns}::GetFieldPtr({tag}); return st ? STRING(st) : \"\"; }}")
            if f.is_const:
                lines.append(f"static int SetStr_{fid}(void*, const char*) {{ return 0; }}")
            else:
                lines.append(f"static int SetStr_{fid}(void* self, const char* v) {{ {cname}* o = As_{cname}(self); if (!o || !v) return 0; o->*{ns}::GetFieldPtr({tag}) = ALLOC_STRING(v); return 1; }}")
        elif kind == "Edict":
            lines.append(f"static int GetEdict_{fid}(void* self) {{ {cname}* o = As_{cname}(self); if (!o) return -1; edict_t* e = (o->*{ns}::GetFieldPtr({tag})).Get(); return (e && !e->free) ? g_engfuncs.pfnIndexOfEdict(e) : -1; }}")
            if f.is_const:
                lines.append(f"static int SetEdict_{fid}(void*, int) {{ return 0; }}")
            else:
                lines.append(f"static int SetEdict_{fid}(void* self, int idx) {{ {cname}* o = As_{cname}(self); if (!o) return 0; edict_t* t = NULL; if (idx >= 0 && gpGlobals != NULL && idx < gpGlobals->maxEntities && g_engfuncs.pfnPEntityOfEntIndex != NULL) {{ t = g_engfuncs.pfnPEntityOfEntIndex(idx); if (t && t->free) t = NULL; }} (o->*{ns}::GetFieldPtr({tag})).Set(t); return 1; }}")

    lines.append("")
    lines.append("extern \"C\" {")
    lines.append(f"int {_c_bridge_sym(cname, 'IsClass')}(void* self) {{ return As_{cname}(self) != NULL ? 1 : 0; }}")

    # Emit O(1) flat slot descriptor table indexed by local offset mapped in central table.
    by_kind = {
        "Int": [f for f in fields if f.mapped.cpp_kind in ("Int", "Enum")],
        "Float": [f for f in fields if f.mapped.cpp_kind == "Float"],
        "Bool": [f for f in fields if f.mapped.cpp_kind == "Bool"],
        "Vec": [f for f in fields if f.mapped.cpp_kind == "Vec"],
        "String": [f for f in fields if f.mapped.cpp_kind == "String"],
        "Edict": [f for f in fields if f.mapped.cpp_kind == "Edict"],
    }

    for kind, kfields in by_kind.items():
        if kind == "Int":
            lines.append(f"static int (*const k_{cname}_GetInt[])(void*) = {{ " + ", ".join(f"GetInt_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"static int (*const k_{cname}_SetInt[])(void*, int) = {{ " + ", ".join(f"SetInt_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"int {_c_bridge_sym(cname, 'GetInt')}(void* self, int slot) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_GetInt[slot](self) : 0; }}")
            lines.append(f"int {_c_bridge_sym(cname, 'SetInt')}(void* self, int slot, int v) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_SetInt[slot](self, v) : 0; }}")
        elif kind == "Float":
            lines.append(f"static float (*const k_{cname}_GetFloat[])(void*) = {{ " + ", ".join(f"GetFloat_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"static int (*const k_{cname}_SetFloat[])(void*, float) = {{ " + ", ".join(f"SetFloat_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"float {_c_bridge_sym(cname, 'GetFloat')}(void* self, int slot) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_GetFloat[slot](self) : 0.0f; }}")
            lines.append(f"int {_c_bridge_sym(cname, 'SetFloat')}(void* self, int slot, float v) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_SetFloat[slot](self, v) : 0; }}")
        elif kind == "Bool":
            lines.append(f"static int (*const k_{cname}_GetBool[])(void*) = {{ " + ", ".join(f"GetBool_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"static int (*const k_{cname}_SetBool[])(void*, int) = {{ " + ", ".join(f"SetBool_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"int {_c_bridge_sym(cname, 'GetBool')}(void* self, int slot) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_GetBool[slot](self) : 0; }}")
            lines.append(f"int {_c_bridge_sym(cname, 'SetBool')}(void* self, int slot, int v) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_SetBool[slot](self, v) : 0; }}")
        elif kind == "Vec":
            lines.append(f"static void (*const k_{cname}_GetVec[])(void*, float*, float*, float*) = {{ " + ", ".join(f"GetVec_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"static int (*const k_{cname}_SetVec[])(void*, float, float, float) = {{ " + ", ".join(f"SetVec_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"void {_c_bridge_sym(cname, 'GetVec')}(void* self, int slot, float* ox, float* oy, float* oz) {{ if (slot >= 0 && slot < {len(kfields)}) k_{cname}_GetVec[slot](self, ox, oy, oz); else {{ *ox = 0.0f; *oy = 0.0f; *oz = 0.0f; }} }}")
            lines.append(f"int {_c_bridge_sym(cname, 'SetVec')}(void* self, int slot, float x, float y, float z) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_SetVec[slot](self, x, y, z) : 0; }}")
        elif kind == "String":
            lines.append(f"static const char* (*const k_{cname}_GetStr[])(void*) = {{ " + ", ".join(f"GetStr_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"static int (*const k_{cname}_SetStr[])(void*, const char*) = {{ " + ", ".join(f"SetStr_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"const char* {_c_bridge_sym(cname, 'GetStr')}(void* self, int slot) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_GetStr[slot](self) : \"\"; }}")
            lines.append(f"int {_c_bridge_sym(cname, 'SetStr')}(void* self, int slot, const char* v) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_SetStr[slot](self, v) : 0; }}")
        elif kind == "Edict":
            lines.append(f"static int (*const k_{cname}_GetEdict[])(void*) = {{ " + ", ".join(f"GetEdict_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"static int (*const k_{cname}_SetEdict[])(void*, int) = {{ " + ", ".join(f"SetEdict_{f.field_id}" for f in kfields) + (", " if kfields else "") + "NULL };")
            lines.append(f"int {_c_bridge_sym(cname, 'GetEdict')}(void* self, int slot) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_GetEdict[slot](self) : -1; }}")
            lines.append(f"int {_c_bridge_sym(cname, 'SetEdict')}(void* self, int slot, int idx) {{ return (slot >= 0 && slot < {len(kfields)}) ? k_{cname}_SetEdict[slot](self, idx) : 0; }}")

    lines.append("}")
    lines.append("")
    return "\n".join(lines)


def emit_fields_cpp(
    scan: ScanResult,
    types_config: Dict,
    all_fields: List[FieldInfo],
    field_ids: Dict[str, int],
) -> Tuple[str, str, Dict[str, str]]:
    ordered = _order_classes(scan.classes, types_config.get("class_id_order", []))
    root_cls = types_config.get("root_base_class", "CBaseEntity")
    header_fields = [f for f in all_fields if f.source_kind == "header"]
    tu_classes = [c for c in ordered if c.source_kind == "tu"]
    header_classes = [c for c in ordered if c.source_kind == "header"]

    tu_footers: Dict[str, str] = {}
    tu_slot_map: Dict[str, Tuple[int, int]] = {}
    tu_index_map: Dict[str, int] = {}

    for ti, cinfo in enumerate(tu_classes):
        tu_index_map[cinfo.name] = ti
        cfields = [f for f in all_fields if f.class_name == cinfo.name]
        tu_footers[cinfo.source_file] = tu_footers.get(cinfo.source_file, "") + _emit_tu_field_bridge(
            cinfo, cfields, field_ids, root_cls
        )
        counters = {"Int": 0, "Float": 0, "Bool": 0, "Vec": 0, "String": 0, "Edict": 0}
        for f in cfields:
            key = "Int" if f.mapped.cpp_kind in ("Int", "Enum") else f.mapped.cpp_kind
            tu_slot_map[f.field_id] = (ti, counters[key])
            counters[key] += 1

    h_lines = [
        "#pragma once",
        "",
        "#include <string>",
        "#include \"scripting/hl1/IGoldSrcHost.h\"",
        "",
        "namespace hl::scripting::generated {",
        "",
        "enum class EntityFieldId : int {",
    ]
    for f in all_fields:
        h_lines.append(f"    {f.field_id} = {field_ids[f.field_id]},")
    h_lines.extend(
        [
            f"    Count = {len(all_fields)},",
            "};",
            "",
            "int HL_GetEntityFieldInt(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldInt(int edictIndex, int fieldId, int value) noexcept;",
            "float HL_GetEntityFieldFloat(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldFloat(int edictIndex, int fieldId, float value) noexcept;",
            "bool HL_GetEntityFieldBool(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldBool(int edictIndex, int fieldId, bool value) noexcept;",
            "Vec3Value HL_GetEntityFieldVec(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldVec(int edictIndex, int fieldId, const Vec3Value& value) noexcept;",
            "std::string HL_GetEntityFieldString(int edictIndex, int fieldId);",
            "bool HL_SetEntityFieldString(int edictIndex, int fieldId, const std::string& value);",
            "int HL_GetEntityFieldEdict(int edictIndex, int fieldId) noexcept;",
            "bool HL_SetEntityFieldEdict(int edictIndex, int fieldId, int targetEdictIndex) noexcept;",
            "",
            "int HL_CallBaseTakeDamage(int edictIndex, BaseClassId baseClass, int inflictorIndex, int attackerIndex, float damage, int bitsDamageType);",
            "void HL_CallBaseSpawn(int edictIndex, BaseClassId baseClass);",
            "void HL_CallBasePrecache(int edictIndex, BaseClassId baseClass);",
            "bool HL_IsEntityOfClass(int edictIndex, BaseClassId cls) noexcept;",
            "",
            "}",
            "",
        ]
    )

    c_lines = [f'#include "{inc}"' for inc in types_config.get("header_includes", [])]
    c_lines.extend(
        [
            '#include "stage5_fields_gen.h"',
            "",
            'extern "C" {',
        ]
    )
    for cinfo in tu_classes:
        cn = cinfo.name
        c_lines.extend(
            [
                f"int {_c_bridge_sym(cn, 'IsClass')}(void* self);",
                f"int {_c_bridge_sym(cn, 'GetInt')}(void* self, int slot);",
                f"int {_c_bridge_sym(cn, 'SetInt')}(void* self, int slot, int v);",
                f"float {_c_bridge_sym(cn, 'GetFloat')}(void* self, int slot);",
                f"int {_c_bridge_sym(cn, 'SetFloat')}(void* self, int slot, float v);",
                f"int {_c_bridge_sym(cn, 'GetBool')}(void* self, int slot);",
                f"int {_c_bridge_sym(cn, 'SetBool')}(void* self, int slot, int v);",
                f"void {_c_bridge_sym(cn, 'GetVec')}(void* self, int slot, float* ox, float* oy, float* oz);",
                f"int {_c_bridge_sym(cn, 'SetVec')}(void* self, int slot, float x, float y, float z);",
                f"const char* {_c_bridge_sym(cn, 'GetStr')}(void* self, int slot);",
                f"int {_c_bridge_sym(cn, 'SetStr')}(void* self, int slot, const char* v);",
                f"int {_c_bridge_sym(cn, 'GetEdict')}(void* self, int slot);",
                f"int {_c_bridge_sym(cn, 'SetEdict')}(void* self, int slot, int idx);",
            ]
        )
    c_lines.append("}")
    c_lines.append("")

    c_lines.extend(
        [
            "namespace hl_gen_access {",
            "template <typename Tag, typename MemPtr, MemPtr Ptr>",
            "struct FieldAccess {",
            "    friend MemPtr GetFieldPtr(Tag) noexcept { return Ptr; }",
            "};",
        ]
    )
    for f in header_fields:
        tag = f"Tag_{f.field_id}"
        c_lines.append(f"struct {tag} {{}};")
        c_lines.append(f"typedef {f.mapped.cpp_type} {f.class_name}::* PtrType_{f.field_id};")
        c_lines.append(f"PtrType_{f.field_id} GetFieldPtr({tag}) noexcept;")
        c_lines.append(f"template struct FieldAccess<{tag}, PtrType_{f.field_id}, &{f.class_name}::{f.name}>;")
    c_lines.append("}")
    c_lines.append("")

    c_lines.extend(
        [
            "namespace hl::scripting::generated {",
            "namespace {",
            "",
            f"{root_cls}* ResolveEntity(int edictIndex) noexcept {{",
            "    if (edictIndex < 0 || gpGlobals == nullptr || edictIndex >= gpGlobals->maxEntities || g_engfuncs.pfnPEntityOfEntIndex == nullptr) {",
            "        return nullptr;",
            "    }",
            "    edict_t* e = g_engfuncs.pfnPEntityOfEntIndex(edictIndex);",
            "    if (e == nullptr || e->free || e->pvPrivateData == nullptr) {",
            "        return nullptr;",
            "    }",
            f"    return static_cast<{root_cls}*>(e->pvPrivateData);",
            "}",
            "",
            "edict_t* ResolveEdict(int edictIndex) noexcept {",
            "    if (edictIndex < 0 || gpGlobals == nullptr || edictIndex >= gpGlobals->maxEntities || g_engfuncs.pfnPEntityOfEntIndex == nullptr) {",
            "        return nullptr;",
            "    }",
            "    edict_t* e = g_engfuncs.pfnPEntityOfEntIndex(edictIndex);",
            "    return (e != nullptr && !e->free) ? e : nullptr;",
            "}",
            "",
            "struct TuFieldBridge {",
            "    int (*isClass)(void*);",
            "    int (*getInt)(void*, int);",
            "    int (*setInt)(void*, int, int);",
            "    float (*getFloat)(void*, int);",
            "    int (*setFloat)(void*, int, float);",
            "    int (*getBool)(void*, int);",
            "    int (*setBool)(void*, int, int);",
            "    void (*getVec)(void*, int, float*, float*, float*);",
            "    int (*setVec)(void*, int, float, float, float);",
            "    const char* (*getStr)(void*, int);",
            "    int (*setStr)(void*, int, const char*);",
            "    int (*getEdict)(void*, int);",
            "    int (*setEdict)(void*, int, int);",
            "};",
            "",
            "const TuFieldBridge kTuBridges[] = {",
        ]
    )
    for cinfo in tu_classes:
        cn = cinfo.name
        c_lines.append(
            f"    {{ {_c_bridge_sym(cn, 'IsClass')}, {_c_bridge_sym(cn, 'GetInt')}, {_c_bridge_sym(cn, 'SetInt')}, "
            f"{_c_bridge_sym(cn, 'GetFloat')}, {_c_bridge_sym(cn, 'SetFloat')}, {_c_bridge_sym(cn, 'GetBool')}, "
            f"{_c_bridge_sym(cn, 'SetBool')}, {_c_bridge_sym(cn, 'GetVec')}, {_c_bridge_sym(cn, 'SetVec')}, "
            f"{_c_bridge_sym(cn, 'GetStr')}, {_c_bridge_sym(cn, 'SetStr')}, {_c_bridge_sym(cn, 'GetEdict')}, "
            f"{_c_bridge_sym(cn, 'SetEdict')} }},"
        )
    if not tu_classes:
        c_lines.append("    { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr },")
    c_lines.append("};")
    c_lines.append("")

    for f in header_fields:
        fid = f.field_id
        cls = f.class_name
        ctype = f.mapped.cpp_type
        tag = f"hl_gen_access::Tag_{fid}()"
        kind = f.mapped.cpp_kind
        cast = f"auto* o = dynamic_cast<{cls}*>(ent); if (!o) "
        if kind in ("Int", "Enum"):
            c_lines.append(f"int HGetInt_{fid}({root_cls}* ent) noexcept {{ {cast}return 0; return static_cast<int>(o->*hl_gen_access::GetFieldPtr({tag})); }}")
            if f.is_const:
                c_lines.append(f"bool HSetInt_{fid}({root_cls}*, int) noexcept {{ return false; }}")
            else:
                c_lines.append(f"bool HSetInt_{fid}({root_cls}* ent, int v) noexcept {{ {cast}return false; o->*hl_gen_access::GetFieldPtr({tag}) = static_cast<{ctype}>(v); return true; }}")
        elif kind == "Float":
            c_lines.append(f"float HGetFloat_{fid}({root_cls}* ent) noexcept {{ {cast}return 0.0f; return static_cast<float>(o->*hl_gen_access::GetFieldPtr({tag})); }}")
            if f.is_const:
                c_lines.append(f"bool HSetFloat_{fid}({root_cls}*, float) noexcept {{ return false; }}")
            else:
                c_lines.append(f"bool HSetFloat_{fid}({root_cls}* ent, float v) noexcept {{ {cast}return false; o->*hl_gen_access::GetFieldPtr({tag}) = v; return true; }}")
        elif kind == "Bool":
            c_lines.append(f"bool HGetBool_{fid}({root_cls}* ent) noexcept {{ {cast}return false; return (o->*hl_gen_access::GetFieldPtr({tag})) != 0; }}")
            if f.is_const:
                c_lines.append(f"bool HSetBool_{fid}({root_cls}*, bool) noexcept {{ return false; }}")
            else:
                c_lines.append(f"bool HSetBool_{fid}({root_cls}* ent, bool v) noexcept {{ {cast}return false; o->*hl_gen_access::GetFieldPtr({tag}) = static_cast<{ctype}>(v ? 1 : 0); return true; }}")
        elif kind == "Vec":
            c_lines.append(f"Vec3Value HGetVec_{fid}({root_cls}* ent) noexcept {{ {cast}return {{}}; const Vector& v = o->*hl_gen_access::GetFieldPtr({tag}); return {{v.x, v.y, v.z}}; }}")
            if f.is_const:
                c_lines.append(f"bool HSetVec_{fid}({root_cls}*, const Vec3Value&) noexcept {{ return false; }}")
            else:
                c_lines.append(f"bool HSetVec_{fid}({root_cls}* ent, const Vec3Value& v) noexcept {{ {cast}return false; o->*hl_gen_access::GetFieldPtr({tag}) = Vector(v.x, v.y, v.z); return true; }}")
        elif kind == "String":
            c_lines.append(f"const char* HGetStr_{fid}({root_cls}* ent) noexcept {{ {cast}return \"\"; string_t st = o->*hl_gen_access::GetFieldPtr({tag}); return st ? STRING(st) : \"\"; }}")
            if f.is_const:
                c_lines.append(f"bool HSetStr_{fid}({root_cls}*, const char*) noexcept {{ return false; }}")
            else:
                c_lines.append(f"bool HSetStr_{fid}({root_cls}* ent, const char* v) noexcept {{ {cast}return false; o->*hl_gen_access::GetFieldPtr({tag}) = ALLOC_STRING(v); return true; }}")
        elif kind == "Edict":
            c_lines.append(f"int HGetEdict_{fid}({root_cls}* ent) noexcept {{ {cast}return -1; edict_t* e = (o->*hl_gen_access::GetFieldPtr({tag})).Get(); return (e != nullptr && !e->free) ? g_engfuncs.pfnIndexOfEdict(e) : -1; }}")
            if f.is_const:
                c_lines.append(f"bool HSetEdict_{fid}({root_cls}*, int) noexcept {{ return false; }}")
            else:
                c_lines.append(f"bool HSetEdict_{fid}({root_cls}* ent, int idx) noexcept {{ {cast}return false; (o->*hl_gen_access::GetFieldPtr({tag})).Set(ResolveEdict(idx)); return true; }}")

    c_lines.extend(
        [
            "",
            "enum class FieldKind : unsigned char { Int, Float, Bool, Vec, String, Edict };",
            "struct FieldDesc {",
            "    FieldKind kind;",
            "    short tuIndex;",
            "    int tuSlot;",
            f"    int (*getInt)({root_cls}*) noexcept;",
            f"    bool (*setInt)({root_cls}*, int) noexcept;",
            f"    float (*getFloat)({root_cls}*) noexcept;",
            f"    bool (*setFloat)({root_cls}*, float) noexcept;",
            f"    bool (*getBool)({root_cls}*) noexcept;",
            f"    bool (*setBool)({root_cls}*, bool) noexcept;",
            f"    Vec3Value (*getVec)({root_cls}*) noexcept;",
            f"    bool (*setVec)({root_cls}*, const Vec3Value&) noexcept;",
            f"    const char* (*getStr)({root_cls}*) noexcept;",
            f"    bool (*setStr)({root_cls}*, const char*) noexcept;",
            f"    int (*getEdict)({root_cls}*) noexcept;",
            f"    bool (*setEdict)({root_cls}*, int) noexcept;",
            "};",
            "",
            f"constexpr int kFieldCount = {len(all_fields)};",
            "const FieldDesc kFieldTable[kFieldCount > 0 ? kFieldCount : 1] = {",
        ]
    )

    for f in all_fields:
        fid = f.field_id
        k = "Int" if f.mapped.cpp_kind in ("Int", "Enum") else f.mapped.cpp_kind
        if f.source_kind == "tu":
            ti, slot = tu_slot_map[fid]
            c_lines.append(
                f"    {{ FieldKind::{k}, {ti}, {slot}, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr }},"
            )
        else:
            gi = f"HGetInt_{fid}" if k == "Int" else "nullptr"
            si = f"HSetInt_{fid}" if k == "Int" else "nullptr"
            gf = f"HGetFloat_{fid}" if k == "Float" else "nullptr"
            sf = f"HSetFloat_{fid}" if k == "Float" else "nullptr"
            gb = f"HGetBool_{fid}" if k == "Bool" else "nullptr"
            sb = f"HSetBool_{fid}" if k == "Bool" else "nullptr"
            gv = f"HGetVec_{fid}" if k == "Vec" else "nullptr"
            sv = f"HSetVec_{fid}" if k == "Vec" else "nullptr"
            gs = f"HGetStr_{fid}" if k == "String" else "nullptr"
            ss = f"HSetStr_{fid}" if k == "String" else "nullptr"
            ge = f"HGetEdict_{fid}" if k == "Edict" else "nullptr"
            se = f"HSetEdict_{fid}" if k == "Edict" else "nullptr"
            c_lines.append(
                f"    {{ FieldKind::{k}, -1, -1, {gi}, {si}, {gf}, {sf}, {gb}, {sb}, {gv}, {sv}, {gs}, {ss}, {ge}, {se} }},"
            )
    if not all_fields:
        c_lines.append("    { FieldKind::Int, -1, -1, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr },")

    c_lines.extend(
        [
            "};",
            "",
            "const FieldDesc* LookupField(int fieldId) noexcept {",
            "    if (fieldId < 0 || fieldId >= kFieldCount) return nullptr;",
            "    return &kFieldTable[fieldId];",
            "}",
            "",
            "}",
            "",
            "int HL_GetEntityFieldInt(int edictIndex, int fieldId) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Int) return 0;",
            "    return d->tuIndex >= 0 ? kTuBridges[d->tuIndex].getInt(ent, d->tuSlot) : (d->getInt ? d->getInt(ent) : 0);",
            "}",
            "bool HL_SetEntityFieldInt(int edictIndex, int fieldId, int value) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Int) return false;",
            "    return d->tuIndex >= 0 ? (kTuBridges[d->tuIndex].setInt(ent, d->tuSlot, value) != 0) : (d->setInt && d->setInt(ent, value));",
            "}",
            "float HL_GetEntityFieldFloat(int edictIndex, int fieldId) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Float) return 0.0f;",
            "    return d->tuIndex >= 0 ? kTuBridges[d->tuIndex].getFloat(ent, d->tuSlot) : (d->getFloat ? d->getFloat(ent) : 0.0f);",
            "}",
            "bool HL_SetEntityFieldFloat(int edictIndex, int fieldId, float value) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Float) return false;",
            "    return d->tuIndex >= 0 ? (kTuBridges[d->tuIndex].setFloat(ent, d->tuSlot, value) != 0) : (d->setFloat && d->setFloat(ent, value));",
            "}",
            "bool HL_GetEntityFieldBool(int edictIndex, int fieldId) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Bool) return false;",
            "    return d->tuIndex >= 0 ? (kTuBridges[d->tuIndex].getBool(ent, d->tuSlot) != 0) : (d->getBool && d->getBool(ent));",
            "}",
            "bool HL_SetEntityFieldBool(int edictIndex, int fieldId, bool value) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Bool) return false;",
            "    return d->tuIndex >= 0 ? (kTuBridges[d->tuIndex].setBool(ent, d->tuSlot, value ? 1 : 0) != 0) : (d->setBool && d->setBool(ent, value));",
            "}",
            "Vec3Value HL_GetEntityFieldVec(int edictIndex, int fieldId) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Vec) return {};",
            "    if (d->tuIndex >= 0) { Vec3Value out{}; kTuBridges[d->tuIndex].getVec(ent, d->tuSlot, &out.x, &out.y, &out.z); return out; }",
            "    return d->getVec ? d->getVec(ent) : Vec3Value{};",
            "}",
            "bool HL_SetEntityFieldVec(int edictIndex, int fieldId, const Vec3Value& value) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Vec) return false;",
            "    return d->tuIndex >= 0 ? (kTuBridges[d->tuIndex].setVec(ent, d->tuSlot, value.x, value.y, value.z) != 0) : (d->setVec && d->setVec(ent, value));",
            "}",
            "std::string HL_GetEntityFieldString(int edictIndex, int fieldId) {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::String) return {};",
            "    const char* s = d->tuIndex >= 0 ? kTuBridges[d->tuIndex].getStr(ent, d->tuSlot) : (d->getStr ? d->getStr(ent) : \"\");",
            "    return s ? std::string(s) : std::string();",
            "}",
            "bool HL_SetEntityFieldString(int edictIndex, int fieldId, const std::string& value) {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::String) return false;",
            "    return d->tuIndex >= 0 ? (kTuBridges[d->tuIndex].setStr(ent, d->tuSlot, value.c_str()) != 0) : (d->setStr && d->setStr(ent, value.c_str()));",
            "}",
            "int HL_GetEntityFieldEdict(int edictIndex, int fieldId) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Edict) return -1;",
            "    return d->tuIndex >= 0 ? kTuBridges[d->tuIndex].getEdict(ent, d->tuSlot) : (d->getEdict ? d->getEdict(ent) : -1);",
            "}",
            "bool HL_SetEntityFieldEdict(int edictIndex, int fieldId, int targetEdictIndex) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    const FieldDesc* d = LookupField(fieldId);",
            "    if (!ent || !d || d->kind != FieldKind::Edict) return false;",
            "    return d->tuIndex >= 0 ? (kTuBridges[d->tuIndex].setEdict(ent, d->tuSlot, targetEdictIndex) != 0) : (d->setEdict && d->setEdict(ent, targetEdictIndex));",
            "}",
            "",
            "int HL_CallBaseTakeDamage(int edictIndex, BaseClassId baseClass, int inflictorIndex, int attackerIndex, float damage, int bitsDamageType) {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    if (!ent) return 0;",
            "    edict_t* infE = ResolveEdict(inflictorIndex);",
            "    edict_t* atkE = ResolveEdict(attackerIndex);",
            "    entvars_t* inf = infE ? &infE->v : nullptr;",
            "    entvars_t* atk = atkE ? &atkE->v : nullptr;",
            "    switch (baseClass) {",
        ]
    )
    base_bindings = types_config.get("base_method_bindings", {})
    for cinfo in header_classes:
        cn = cinfo.name
        if cn == root_cls:
            continue
        if any(m.get("name") == "TakeDamage" for m in base_bindings.get(cn, [])):
            c_lines.append(f"    case BaseClassId::{cn}:")
            c_lines.append(f"        if (auto* m = dynamic_cast<{cn}*>(ent)) return m->{cn}::TakeDamage(inf, atk, damage, bitsDamageType);")
            c_lines.append("        return 0;")
    c_lines.extend(
        [
            "    default:",
            f"        return ent->{root_cls}::TakeDamage(inf, atk, damage, bitsDamageType);",
            "    }",
            "}",
            "",
            "void HL_CallBaseSpawn(int edictIndex, BaseClassId baseClass) {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    if (!ent) return;",
            "    switch (baseClass) {",
        ]
    )
    for cinfo in header_classes:
        cn = cinfo.name
        if cn == root_cls:
            continue
        c_lines.append(f"    case BaseClassId::{cn}:")
        c_lines.append(f"        if (auto* m = dynamic_cast<{cn}*>(ent)) {{ m->{cn}::Spawn(); return; }}")
        c_lines.append("        break;")
    c_lines.extend(
        [
            "    default:",
            "        break;",
            "    }",
            f"    ent->{root_cls}::Spawn();",
            "}",
            "",
            "void HL_CallBasePrecache(int edictIndex, BaseClassId baseClass) {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    if (!ent) return;",
            "    switch (baseClass) {",
        ]
    )
    for cinfo in header_classes:
        cn = cinfo.name
        if cn == root_cls:
            continue
        c_lines.append(f"    case BaseClassId::{cn}:")
        c_lines.append(f"        if (auto* m = dynamic_cast<{cn}*>(ent)) {{ m->{cn}::Precache(); return; }}")
        c_lines.append("        break;")
    c_lines.extend(
        [
            "    default:",
            "        break;",
            "    }",
            f"    ent->{root_cls}::Precache();",
            "}",
            "",
            "bool HL_IsEntityOfClass(int edictIndex, BaseClassId cls) noexcept {",
            f"    {root_cls}* ent = ResolveEntity(edictIndex);",
            "    if (!ent) return false;",
            "    switch (cls) {",
        ]
    )
    for cinfo in header_classes:
        cn = cinfo.name
        c_lines.append(f"    case BaseClassId::{cn}: return dynamic_cast<{cn}*>(ent) != nullptr;")
    for cinfo in tu_classes:
        cn = cinfo.name
        c_lines.append(f"    case BaseClassId::{cn}: return {_c_bridge_sym(cn, 'IsClass')}(ent) != 0;")
    c_lines.extend(
        [
            "    default: return false;",
            "    }",
            "}",
            "",
            "}",
            "",
        ]
    )

    return "\n".join(h_lines), "\n".join(c_lines), tu_footers


def emit_hooks_cpp(
    scan: ScanResult,
    types_config: Dict,
    config_sha: str,
    target_abi: str,
) -> Tuple[str, str, str, str]:
    ordered = _order_classes(scan.classes, types_config.get("class_id_order", []))
    dispatch_overrides = types_config.get("dispatch_overrides", {})
    pilot_hook_qname = types_config.get("compat_pilot_hook", "")

    all_hooks: List[MethodInfo] = []
    for cinfo in ordered:
        for hm in sorted(cinfo.hook_methods, key=lambda m: m.hook_id):
            all_hooks.append(hm)

    hh_lines = [
        "#pragma once",
        "",
        "namespace hl::scripting::generated {",
        "",
        "enum class GeneratedHookId : int {",
    ]
    for i, hm in enumerate(all_hooks):
        hh_lines.append(f"    {hm.hook_id} = {i},")
    hh_lines.extend(
        [
            f"    Count = {len(all_hooks)},",
            "};",
            "",
            "struct GeneratedHookDesc {",
            "    int id;",
            "    const char* qualifiedName;",
            "    const char* className;",
            "    const char* methodName;",
            "};",
            "",
            "const GeneratedHookDesc* GetHookDescriptors(int& outCount) noexcept;",
            "int FindGeneratedHookId(const char* qualifiedName) noexcept;",
            "",
            "}",
            "",
            "extern \"C\" {",
            "int HL_Script_IsHookActive(int hookId);",
            "void HL_Script_SetHookActive(int hookId, int active);",
            "int HL_Script_TrySpawnEntity(const char* mapClassname, struct entvars_s* pev);",
            "}",
            "",
        ]
    )

    hc_lines = [
        "#include \"as_hooks_gen.h\"",
        "#include <cstring>",
        "",
        "namespace hl::scripting::generated {",
        "namespace {",
        f"constexpr int kHookCount = {len(all_hooks)};",
        "const GeneratedHookDesc kHookDescs[kHookCount > 0 ? kHookCount : 1] = {",
    ]
    for i, hm in enumerate(all_hooks):
        hc_lines.append(
            f"    {{ {i}, \"{hm.qualified_name}\", \"{hm.class_name}\", \"{hm.name}\" }},"
        )
    if not all_hooks:
        hc_lines.append("    { -1, \"\", \"\", \"\" },")
    hc_lines.extend(
        [
            "};",
            "}",
            "",
            "const GeneratedHookDesc* GetHookDescriptors(int& outCount) noexcept {",
            "    outCount = kHookCount;",
            "    return kHookDescs;",
            "}",
            "",
            "int FindGeneratedHookId(const char* qualifiedName) noexcept {",
            "    if (!qualifiedName) return -1;",
            "    for (int i = 0; i < kHookCount; ++i) {",
            "        if (std::strcmp(kHookDescs[i].qualifiedName, qualifiedName) == 0) return i;",
            "    }",
            "    return -1;",
            "}",
            "",
            "}",
            "",
        ]
    )

    dh_lines = [
        "#pragma once",
        "",
        "struct entvars_s;",
        "",
        "namespace hl::scripting::generated {",
        f"inline constexpr const char* kManifestSha256 = \"{config_sha}\";",
        f"inline constexpr const char* kTargetAbi = \"{target_abi}\";",
        f"inline constexpr const char* kPilotHookId = \"{pilot_hook_qname}\";",
        f"inline constexpr int kSchemaVersion = {types_config.get('schema_version', 3)};",
        "}",
        "",
    ]
    hooks_by_qname = {hm.qualified_name: hm for c in scan.classes.values() for hm in c.hook_methods}
    for qname, ov in sorted(dispatch_overrides.items()):
        bfn = ov["bridge_function"]
        hm = hooks_by_qname.get(qname)
        if hm is None:
            continue
        ret_cpp = hm.return_type.cpp_type if hm.return_type.cpp_kind != "Enum" else hm.canonical_return
        ret_cpp = ret_cpp.replace("entvars_t", "struct entvars_s")
        param_decls = [f"{p.raw_type.replace('entvars_t', 'struct entvars_s')} {p.name}" for p in hm.params]
        orig_params = ", ".join(["void* self"] + param_decls)
        dh_lines.append(f'extern "C" {ret_cpp} {bfn}(')
        dh_lines.append("    int edictIndex,")
        for pd in param_decls:
            dh_lines.append(f"    {pd},")
        dh_lines.append(f"    {ret_cpp} (*origFn)({orig_params}),")
        dh_lines.append("    void* self);")
        dh_lines.append("")

    dc_lines = [
        "#include \"stage3_dispatch_gen.h\"",
        "",
        "namespace hl::scripting::generated {",
        "const char* GetManifestSha256() noexcept { return kManifestSha256; }",
        "const char* GetTargetAbi() noexcept { return kTargetAbi; }",
        "const char* GetPilotHookId() noexcept { return kPilotHookId; }",
        "}",
        "",
    ]

    return "\n".join(hh_lines), "\n".join(hc_lines), "\n".join(dh_lines), "\n".join(dc_lines)
