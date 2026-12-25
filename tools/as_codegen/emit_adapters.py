#!/usr/bin/env python3
from typing import Dict, List


_GROUP_METHODS: Dict[str, List[str]] = {
    "entity": [
        "Spawn",
        "Precache",
        "KeyValue",
        "Think",
        "Use",
        "Touch",
        "Blocked",
        "ObjectCaps",
        "TraceAttack",
        "TakeDamage",
        "TakeHealth",
        "Killed",
        "Classify",
        "IsAlive",
    ],
    "monster": [
        "Spawn",
        "Precache",
        "KeyValue",
        "Think",
        "Use",
        "Touch",
        "Blocked",
        "ObjectCaps",
        "SetYawSpeed",
        "Classify",
        "ISoundMask",
        "IRelationship",
        "GetGunPosition",
        "HandleAnimEvent",
        "FCanCheckAttacks",
        "CheckMeleeAttack1",
        "CheckRangeAttack1",
        "CheckRangeAttack2",
        "CheckAmmo",
        "SetActivity",
        "StartTask",
        "RunTask",
        "DeathSound",
        "PainSound",
        "IdleSound",
        "AlertSound",
        "PrescheduleThink",
        "GibMonster",
        "GetSchedule",
        "GetScheduleOfType",
        "TraceAttack",
        "TakeDamage",
        "TakeHealth",
        "Killed",
    ],
    "talk_monster": [
        "AlertSound",
    ],
    "flying_monster": [
        "Move",
        "Stop",
    ],
    "weapon": [
        "Spawn",
        "Precache",
        "KeyValue",
        "GetItemInfo",
        "Deploy",
        "Holster",
        "CanDeploy",
        "CanHolster",
        "PrimaryAttack",
        "SecondaryAttack",
        "Reload",
        "WeaponIdle",
        "ItemPostFrame",
        "AddToPlayer",
        "UseDecrement",
        "Think",
    ],
    "item": [
        "Spawn",
        "Precache",
        "KeyValue",
        "MyTouch",
        "Think",
    ],
    "ammo": [
        "Spawn",
        "Precache",
        "KeyValue",
        "AddAmmo",
        "Think",
    ],
    "grenade": [
        "Spawn",
        "Precache",
        "Think",
    ],
}


def _emit_method(name: str, cpp_base: str) -> List[str]:
    if name in ("Spawn", "Precache", "SetYawSpeed", "CheckAmmo", "DeathSound", "PainSound",
                "IdleSound", "AlertSound", "PrescheduleThink", "GibMonster"):
        return [
            f"    void {name}() override {{",
            f"        if (!m_adapter.InvokeVoidFast(hl::scripting::EntityVirtualSlot::{name})) {{",
            f"            {cpp_base}::{name}();",
            "        }",
            "    }",
        ]
    if name == "Stop":
        return [
            "    void Stop() override {",
            "        if (!m_adapter.InvokeVoidFast(hl::scripting::EntityVirtualSlot::Stop)) {",
            f"            {cpp_base}::Stop();",
            "        }",
            "    }",
        ]
    if name == "Move":
        return [
            "    void Move(float flInterval = 0.1f) override {",
            "        if (!m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::Move,",
            "                [flInterval](asIScriptContext& ctx) { ctx.SetArgFloat(0, flInterval); },",
            "                [](asIScriptContext&) {})) {",
            f"            {cpp_base}::Move(flInterval);",
            "        }",
            "    }",
        ]
    if name == "KeyValue":
        return [
            "    void KeyValue(KeyValueData* pkvd) override {",
            "        if (pkvd == nullptr) {",
            "            return;",
            "        }",
            '        std::string k = pkvd->szKeyName != nullptr ? pkvd->szKeyName : "";',
            '        std::string v = pkvd->szValue != nullptr ? pkvd->szValue : "";',
            "        bool handled = false;",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::KeyValue,",
            "            [&k, &v](asIScriptContext& ctx) {",
            "                ctx.SetArgObject(0, &k);",
            "                ctx.SetArgObject(1, &v);",
            "            },",
            "            [&handled](asIScriptContext& ctx) { handled = ctx.GetReturnByte() != 0; });",
            "        if (ok && handled) {",
            "            pkvd->fHandled = TRUE;",
            "        } else {",
            f"            {cpp_base}::KeyValue(pkvd);",
            "        }",
            "    }",
        ]
    if name == "Think":
        return [
            "    void Think() override {",
            "        if (m_pfnThink != nullptr) {",
            f"            {cpp_base}::Think();",
            "            return;",
            "        }",
            "        if (!m_adapter.InvokeVoidFast(hl::scripting::EntityVirtualSlot::Think)) {",
            f"            {cpp_base}::Think();",
            "        }",
            "    }",
        ]
    if name == "Use":
        return [
            "    void Use(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::Use, fn) == nullptr) {",
            f"            {cpp_base}::Use(pActivator, pCaller, useType, value);",
            "            return;",
            "        }",
            "        asIScriptObject* act = ScriptedAdapterState::WrapEntity(pActivator);",
            "        asIScriptObject* call = ScriptedAdapterState::WrapEntity(pCaller);",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::Use,",
            "            [act, call, useType, value](asIScriptContext& ctx) {",
            "                ctx.SetArgObject(0, act);",
            "                ctx.SetArgObject(1, call);",
            "                ctx.SetArgDWord(2, static_cast<asDWORD>(useType));",
            "                ctx.SetArgFloat(3, value);",
            "            },",
            "            [](asIScriptContext&) {});",
            "        if (act != nullptr) {",
            "            act->Release();",
            "        }",
            "        if (call != nullptr) {",
            "            call->Release();",
            "        }",
            "        if (!ok) {",
            f"            {cpp_base}::Use(pActivator, pCaller, useType, value);",
            "        }",
            "    }",
        ]
    if name in ("Touch", "Blocked"):
        return [
            f"    void {name}(CBaseEntity* pOther) override {{",
            "        asIScriptFunction* fn = nullptr;",
            f"        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::{name}, fn) == nullptr) {{",
            f"            {cpp_base}::{name}(pOther);",
            "            return;",
            "        }",
            "        asIScriptObject* other = ScriptedAdapterState::WrapEntity(pOther);",
            "        const bool ok = m_adapter.InvokeSlot(",
            f"            hl::scripting::EntityVirtualSlot::{name},",
            "            [other](asIScriptContext& ctx) { ctx.SetArgObject(0, other); },",
            "            [](asIScriptContext&) {});",
            "        if (other != nullptr) {",
            "            other->Release();",
            "        }",
            "        if (!ok) {",
            f"            {cpp_base}::{name}(pOther);",
            "        }",
            "    }",
        ]
    if name in ("ObjectCaps", "Classify", "ISoundMask"):
        return [
            f"    int {name}() override {{",
            "        asIScriptFunction* fn = nullptr;",
            f"        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::{name}, fn) == nullptr) {{",
            f"            return {cpp_base}::{name}();",
            "        }",
            "        int out = 0;",
            "        if (m_adapter.InvokeSlot(",
            f"                hl::scripting::EntityVirtualSlot::{name}, [](asIScriptContext&) {{}},",
            "                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); })) {",
            "            return out;",
            "        }",
            f"        return {cpp_base}::{name}();",
            "    }",
        ]
    if name == "IsAlive":
        return [
            "    BOOL IsAlive() override {",
            f"        return {cpp_base}::IsAlive();",
            "    }",
        ]
    if name == "TakeHealth":
        return [
            "    int TakeHealth(float flHealth, int bitsDamageType) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::TakeHealth, fn) == nullptr) {",
            f"            return {cpp_base}::TakeHealth(flHealth, bitsDamageType);",
            "        }",
            "        int out = 0;",
            "        if (m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::TakeHealth,",
            "                [flHealth, bitsDamageType](asIScriptContext& ctx) {",
            "                    ctx.SetArgFloat(0, flHealth);",
            "                    ctx.SetArgDWord(1, static_cast<asDWORD>(bitsDamageType));",
            "                },",
            "                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); })) {",
            "            return out;",
            "        }",
            f"        return {cpp_base}::TakeHealth(flHealth, bitsDamageType);",
            "    }",
        ]
    if name == "TakeDamage":
        return [
            "    int TakeDamage(entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::TakeDamage, fn) == nullptr) {",
            f"            return {cpp_base}::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);",
            "        }",
            "        auto* infObj = ScriptedAdapterState::AcquireEntVars(pevInflictor);",
            "        auto* atkObj = ScriptedAdapterState::AcquireEntVars(pevAttacker);",
            "        int rc = 0;",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::TakeDamage,",
            "            [infObj, atkObj, flDamage, bitsDamageType](asIScriptContext& ctx) {",
            "                ctx.SetArgObject(0, infObj);",
            "                ctx.SetArgObject(1, atkObj);",
            "                ctx.SetArgFloat(2, flDamage);",
            "                ctx.SetArgDWord(3, static_cast<asDWORD>(bitsDamageType));",
            "            },",
            "            [&rc](asIScriptContext& ctx) { rc = static_cast<int>(ctx.GetReturnDWord()); });",
            "        g_runtime.GetDispatchRegistry().RecycleEntVars(infObj);",
            "        g_runtime.GetDispatchRegistry().RecycleEntVars(atkObj);",
            f"        return ok ? rc : {cpp_base}::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);",
            "    }",
        ]
    if name == "Killed":
        return [
            "    void Killed(entvars_t* pevAttacker, int iGib) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::Killed, fn) == nullptr) {",
            f"            {cpp_base}::Killed(pevAttacker, iGib);",
            "            return;",
            "        }",
            "        auto* atkObj = ScriptedAdapterState::AcquireEntVars(pevAttacker);",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::Killed,",
            "            [atkObj, iGib](asIScriptContext& ctx) {",
            "                ctx.SetArgObject(0, atkObj);",
            "                ctx.SetArgDWord(1, static_cast<asDWORD>(iGib));",
            "            },",
            "            [](asIScriptContext&) {});",
            "        g_runtime.GetDispatchRegistry().RecycleEntVars(atkObj);",
            "        if (!ok) {",
            f"            {cpp_base}::Killed(pevAttacker, iGib);",
            "        }",
            "    }",
        ]
    if name == "TraceAttack":
        return [
            "    void TraceAttack(entvars_t* pevAttacker, float flDamage, Vector vecDir, TraceResult* ptr,",
            "                     int bitsDamageType) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (ptr == nullptr ||",
            "            m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::TraceAttack, fn) == nullptr) {",
            f"            {cpp_base}::TraceAttack(pevAttacker, flDamage, vecDir, ptr, bitsDamageType);",
            "            return;",
            "        }",
            "        auto* atkObj = ScriptedAdapterState::AcquireEntVars(pevAttacker);",
            "        hl::scripting::Vec3Value dir{vecDir.x, vecDir.y, vecDir.z};",
            "        hl::scripting::ScriptTraceResult tr;",
            "        tr.fAllSolid = ptr->fAllSolid != 0;",
            "        tr.fStartSolid = ptr->fStartSolid != 0;",
            "        tr.fInOpen = ptr->fInOpen != 0;",
            "        tr.fInWater = ptr->fInWater != 0;",
            "        tr.flFraction = ptr->flFraction;",
            "        tr.vecEndPos = {ptr->vecEndPos.x, ptr->vecEndPos.y, ptr->vecEndPos.z};",
            "        tr.vecPlaneNormal = {ptr->vecPlaneNormal.x, ptr->vecPlaneNormal.y, ptr->vecPlaneNormal.z};",
            "        tr.pHit = (ptr->pHit != nullptr && !ptr->pHit->free && g_engfuncs.pfnIndexOfEdict != nullptr)",
            "                      ? g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(ptr->pHit))",
            "                      : hl::scripting::EntityHandle::Invalid();",
            "        tr.iHitgroup = ptr->iHitgroup;",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::TraceAttack,",
            "            [atkObj, flDamage, &dir, &tr, bitsDamageType](asIScriptContext& ctx) {",
            "                ctx.SetArgObject(0, atkObj);",
            "                ctx.SetArgFloat(1, flDamage);",
            "                ctx.SetArgObject(2, &dir);",
            "                ctx.SetArgObject(3, &tr);",
            "                ctx.SetArgDWord(4, static_cast<asDWORD>(bitsDamageType));",
            "            },",
            "            [](asIScriptContext&) {});",
            "        g_runtime.GetDispatchRegistry().RecycleEntVars(atkObj);",
            "        if (!ok) {",
            f"            {cpp_base}::TraceAttack(pevAttacker, flDamage, vecDir, ptr, bitsDamageType);",
            "        }",
            "    }",
        ]
    if name == "IRelationship":
        return [
            "    int IRelationship(CBaseEntity* pTarget) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (pTarget == nullptr || pTarget->pev == nullptr ||",
            "            m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::IRelationship, fn) == nullptr) {",
            f"            return {cpp_base}::IRelationship(pTarget);",
            "        }",
            "        edict_t* te = ENT(pTarget->pev);",
            "        hl::scripting::EntityHandle th = (te != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)",
            "                                             ? g_runtime.MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(te))",
            "                                             : hl::scripting::EntityHandle::Invalid();",
            "        int out = 0;",
            "        if (m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::IRelationship,",
            "                [&th](asIScriptContext& ctx) { ctx.SetArgObject(0, &th); },",
            "                [&out](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); })) {",
            "            return out;",
            "        }",
            f"        return {cpp_base}::IRelationship(pTarget);",
            "    }",
        ]
    if name == "GetGunPosition":
        return [
            "    Vector GetGunPosition() override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::GetGunPosition, fn) == nullptr) {",
            f"            return {cpp_base}::GetGunPosition();",
            "        }",
            "        hl::scripting::Vec3Value out{};",
            "        if (m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::GetGunPosition, [](asIScriptContext&) {},",
            "                [&out](asIScriptContext& ctx) {",
            "                    if (auto* p = static_cast<hl::scripting::Vec3Value*>(ctx.GetReturnObject())) {",
            "                        out = *p;",
            "                    }",
            "                })) {",
            "            return Vector(out.x, out.y, out.z);",
            "        }",
            f"        return {cpp_base}::GetGunPosition();",
            "    }",
        ]
    if name == "HandleAnimEvent":
        return [
            "    void HandleAnimEvent(MonsterEvent_t* pEvent) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (pEvent == nullptr ||",
            "            m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::HandleAnimEvent, fn) == nullptr) {",
            f"            {cpp_base}::HandleAnimEvent(pEvent);",
            "            return;",
            "        }",
            '        hl::scripting::ScriptMonsterEvent ev{pEvent->event, pEvent->options != nullptr ? pEvent->options : ""};',
            "        if (!m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::HandleAnimEvent,",
            "                [&ev](asIScriptContext& ctx) { ctx.SetArgObject(0, &ev); }, [](asIScriptContext&) {})) {",
            f"            {cpp_base}::HandleAnimEvent(pEvent);",
            "        }",
            "    }",
        ]
    if name == "FCanCheckAttacks":
        return [
            "    BOOL FCanCheckAttacks() override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::FCanCheckAttacks, fn) == nullptr) {",
            f"            return {cpp_base}::FCanCheckAttacks();",
            "        }",
            "        bool out = false;",
            "        if (m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::FCanCheckAttacks, [](asIScriptContext&) {},",
            "                [&out](asIScriptContext& ctx) { out = ctx.GetReturnByte() != 0; })) {",
            "            return out ? TRUE : FALSE;",
            "        }",
            f"        return {cpp_base}::FCanCheckAttacks();",
            "    }",
        ]
    if name in ("CheckMeleeAttack1", "CheckRangeAttack1", "CheckRangeAttack2"):
        return [
            f"    BOOL {name}(float flDot, float flDist) override {{",
            "        asIScriptFunction* fn = nullptr;",
            f"        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::{name}, fn) == nullptr) {{",
            f"            return {cpp_base}::{name}(flDot, flDist);",
            "        }",
            "        bool out = false;",
            "        if (m_adapter.InvokeSlot(",
            f"                hl::scripting::EntityVirtualSlot::{name},",
            "                [flDot, flDist](asIScriptContext& ctx) {",
            "                    ctx.SetArgFloat(0, flDot);",
            "                    ctx.SetArgFloat(1, flDist);",
            "                },",
            "                [&out](asIScriptContext& ctx) { out = ctx.GetReturnByte() != 0; })) {",
            "            return out ? TRUE : FALSE;",
            "        }",
            f"        return {cpp_base}::{name}(flDot, flDist);",
            "    }",
        ]
    if name == "SetActivity":
        return [
            "    void SetActivity(Activity NewActivity) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::SetActivity, fn) == nullptr) {",
            f"            {cpp_base}::SetActivity(NewActivity);",
            "            return;",
            "        }",
            "        const int act = static_cast<int>(NewActivity);",
            "        if (!m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::SetActivity,",
            "                [act](asIScriptContext& ctx) { ctx.SetArgDWord(0, static_cast<asDWORD>(act)); },",
            "                [](asIScriptContext&) {})) {",
            f"            {cpp_base}::SetActivity(NewActivity);",
            "        }",
            "    }",
        ]
    if name in ("StartTask", "RunTask"):
        return [
            f"    void {name}(Task_t* pTask) override {{",
            "        asIScriptFunction* fn = nullptr;",
            f"        if (pTask == nullptr || m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::{name}, fn) == nullptr) {{",
            f"            {cpp_base}::{name}(pTask);",
            "            return;",
            "        }",
            "        hl::scripting::TaskValue t{pTask->iTask, pTask->flData};",
            "        if (!m_adapter.InvokeSlot(",
            f"                hl::scripting::EntityVirtualSlot::{name},",
            "                [&t](asIScriptContext& ctx) { ctx.SetArgObject(0, &t); }, [](asIScriptContext&) {})) {",
            f"            {cpp_base}::{name}(pTask);",
            "        }",
            "    }",
        ]
    if name == "GetSchedule":
        return [
            "    Schedule_t* GetSchedule() override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::GetSchedule, fn) == nullptr) {",
            f"            return {cpp_base}::GetSchedule();",
            "        }",
            "        int id = -1;",
            "        if (!m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::GetSchedule, [](asIScriptContext&) {},",
            "                [&id](asIScriptContext& ctx) { id = static_cast<int>(ctx.GetReturnDWord()); }) ||",
            "            id < 0) {",
            f"            return {cpp_base}::GetSchedule();",
            "        }",
            "        return ResolveScriptOrStockSchedule(this, id);",
            "    }",
        ]
    if name == "GetScheduleOfType":
        return [
            "    Schedule_t* GetScheduleOfType(int Type) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::GetScheduleOfType, fn) == nullptr) {",
            f"            return {cpp_base}::GetScheduleOfType(Type);",
            "        }",
            "        int id = -1;",
            "        if (!m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::GetScheduleOfType,",
            "                [Type](asIScriptContext& ctx) { ctx.SetArgDWord(0, static_cast<asDWORD>(Type)); },",
            "                [&id](asIScriptContext& ctx) { id = static_cast<int>(ctx.GetReturnDWord()); }) ||",
            "            id < 0) {",
            f"            return {cpp_base}::GetScheduleOfType(Type);",
            "        }",
            "        return ResolveScriptOrStockSchedule(this, id);",
            "    }",
        ]
    if name == "GetItemInfo":
        return [
            "    int GetItemInfo(ItemInfo* p) override {",
            "        if (p == nullptr) {",
            "            return 0;",
            "        }",
            "        hl::scripting::ScriptItemInfo info;",
            "        bool filled = false;",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::GetItemInfo,",
            "            [&info](asIScriptContext& ctx) { ctx.SetArgObject(0, &info); },",
            "            [&filled](asIScriptContext& ctx) { filled = ctx.GetReturnByte() != 0; });",
            "        if (!ok || !filled) {",
            f"            return {cpp_base}::GetItemInfo(p);",
            "        }",
            '        std::snprintf(m_itemName, sizeof(m_itemName), "%s", info.pszName.c_str());',
            '        std::snprintf(m_itemAmmo1, sizeof(m_itemAmmo1), "%s", info.pszAmmo1.c_str());',
            '        std::snprintf(m_itemAmmo2, sizeof(m_itemAmmo2), "%s", info.pszAmmo2.c_str());',
            "        p->pszName = m_itemName[0] != '\\0' ? m_itemName : nullptr;",
            "        p->pszAmmo1 = m_itemAmmo1[0] != '\\0' ? m_itemAmmo1 : nullptr;",
            "        p->iMaxAmmo1 = info.iMaxAmmo1;",
            "        p->pszAmmo2 = m_itemAmmo2[0] != '\\0' ? m_itemAmmo2 : nullptr;",
            "        p->iMaxAmmo2 = info.iMaxAmmo2;",
            "        p->iMaxClip = info.iMaxClip;",
            "        p->iSlot = info.iSlot;",
            "        p->iPosition = info.iPosition;",
            "        p->iId = info.iId;",
            "        p->iWeight = info.iWeight;",
            "        p->iFlags = info.iFlags;",
            "        return 1;",
            "    }",
        ]
    if name == "Deploy":
        return [
            "    BOOL Deploy() override {",
            "        ClearPendingFallThink();",
            "        bool ret = false;",
            "        if (!m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::Deploy, [](asIScriptContext&) {},",
            "                [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; })) {",
            f"            return {cpp_base}::Deploy();",
            "        }",
            "        return ret ? TRUE : FALSE;",
            "    }",
        ]
    if name == "PrimaryAttack":
        return [
            "    void PrimaryAttack() override {",
            "        ClearPendingFallThink();",
            "        if (!m_adapter.InvokeVoidFast(hl::scripting::EntityVirtualSlot::PrimaryAttack)) {",
            f"            {cpp_base}::PrimaryAttack();",
            "        }",
            "    }",
        ]
    if name in ("SecondaryAttack", "Reload", "WeaponIdle", "ItemPostFrame"):
        return [
            f"    void {name}() override {{",
            f"        if (!m_adapter.InvokeVoidFast(hl::scripting::EntityVirtualSlot::{name})) {{",
            f"            {cpp_base}::{name}();",
            "        }",
            "    }",
        ]
    if name == "Holster":
        return [
            "    void Holster(int skiplocal = 0) override {",
            "        if (!m_adapter.InvokeSlot(",
            "                hl::scripting::EntityVirtualSlot::Holster,",
            "                [skiplocal](asIScriptContext& ctx) { ctx.SetArgDWord(0, static_cast<asDWORD>(skiplocal)); },",
            "                [](asIScriptContext&) {})) {",
            f"            {cpp_base}::Holster(skiplocal);",
            "        }",
            "    }",
        ]
    if name in ("CanDeploy", "CanHolster", "UseDecrement"):
        return [
            f"    BOOL {name}() override {{",
            "        bool ret = false;",
            "        if (!m_adapter.InvokeSlot(",
            f"                hl::scripting::EntityVirtualSlot::{name}, [](asIScriptContext&) {{}},",
            "                [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; })) {",
            f"            return {cpp_base}::{name}();",
            "        }",
            "        return ret ? TRUE : FALSE;",
            "    }",
        ]
    if name == "AddToPlayer":
        return [
            "    int AddToPlayer(CBasePlayer* pPlayer) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::AddToPlayer, fn) == nullptr) {",
            f"            return {cpp_base}::AddToPlayer(pPlayer);",
            "        }",
            "        asIScriptObject* playerProxy = ScriptedAdapterState::WrapPlayer(pPlayer);",
            "        if (playerProxy == nullptr) {",
            f"            return {cpp_base}::AddToPlayer(pPlayer);",
            "        }",
            "        bool ret = false;",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::AddToPlayer,",
            "            [playerProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, playerProxy); },",
            "            [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; });",
            "        playerProxy->Release();",
            f"        return ok ? (ret ? TRUE : FALSE) : {cpp_base}::AddToPlayer(pPlayer);",
            "    }",
        ]
    if name == "MyTouch":
        return [
            "    BOOL MyTouch(CBasePlayer* pPlayer) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::MyTouch, fn) == nullptr) {",
            f"            return {cpp_base}::MyTouch(pPlayer);",
            "        }",
            "        asIScriptObject* playerProxy = ScriptedAdapterState::WrapPlayer(pPlayer);",
            "        if (playerProxy == nullptr) {",
            f"            return {cpp_base}::MyTouch(pPlayer);",
            "        }",
            "        bool ret = false;",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::MyTouch,",
            "            [playerProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, playerProxy); },",
            "            [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; });",
            "        playerProxy->Release();",
            f"        return ok ? (ret ? TRUE : FALSE) : {cpp_base}::MyTouch(pPlayer);",
            "    }",
        ]
    if name == "AddAmmo":
        return [
            "    BOOL AddAmmo(CBaseEntity* pOther) override {",
            "        asIScriptFunction* fn = nullptr;",
            "        if (m_adapter.ResolveCallable(hl::scripting::EntityVirtualSlot::AddAmmo, fn) == nullptr) {",
            f"            return {cpp_base}::AddAmmo(pOther);",
            "        }",
            "        asIScriptObject* entProxy = ScriptedAdapterState::WrapEntity(pOther);",
            "        if (entProxy == nullptr) {",
            f"            return {cpp_base}::AddAmmo(pOther);",
            "        }",
            "        bool ret = false;",
            "        const bool ok = m_adapter.InvokeSlot(",
            "            hl::scripting::EntityVirtualSlot::AddAmmo,",
            "            [entProxy](asIScriptContext& ctx) { ctx.SetArgObject(0, entProxy); },",
            "            [&ret](asIScriptContext& ctx) { ret = ctx.GetReturnByte() != 0; });",
            "        entProxy->Release();",
            f"        return ok ? (ret ? TRUE : FALSE) : {cpp_base}::AddAmmo(pOther);",
            "    }",
        ]
    raise ValueError(f"Unknown adapter virtual method: {name}")


def emit_adapters_header(types_config: Dict) -> str:
    denylist: List[str] = list(types_config.get("replacement_denylist", ["player", "worldspawn", "bodyque"]))
    adapters: List[Dict] = list(types_config.get("scripted_adapters", []))

    lines: List[str] = [
        "#pragma once",
        "",
        "static constexpr const char* kGeneratedReplacementDenylist[] = {",
    ]
    for item in denylist:
        lines.append(f'    "{item}",')
    lines.extend(["};", ""])

    for spec in adapters:
        adapter_name = spec["adapter_name"]
        cpp_base = spec["cpp_base"]
        groups = list(spec.get("groups", []))
        methods: List[str] = []
        seen = set()
        for g in groups:
            if g not in _GROUP_METHODS:
                raise ValueError(f"Unknown adapter method group '{g}' on {adapter_name}")
            for m in _GROUP_METHODS[g]:
                if m not in seen:
                    seen.add(m)
                    methods.append(m)

        lines.append(f"class {adapter_name} : public {cpp_base} {{")
        lines.append("public:")
        lines.append("    ScriptedAdapterState m_adapter{&pev};")
        if "weapon" in groups:
            lines.append("    char m_itemName[64] = {};")
            lines.append("    char m_itemAmmo1[64] = {};")
            lines.append("    char m_itemAmmo2[64] = {};")
            lines.append("    void ClearPendingFallThink() noexcept {")
            lines.append("        if (m_pPlayer != nullptr &&")
            lines.append(
                "            m_pfnThink == static_cast<void (CBaseEntity::*)()>(&CBasePlayerItem::FallThink)) {"
            )
            lines.append("            SetThink(nullptr);")
            lines.append("        }")
            lines.append("    }")
        for m in methods:
            lines.extend(_emit_method(m, cpp_base))
        lines.extend(["};", ""])

    lines.extend(
        [
            "template <typename AdapterT>",
            "static int SpawnScriptedAdapter(hl::scripting::ScriptRuntime* rt, const char* mapClassname, entvars_s* pev,",
            "                                const hl::scripting::EntityHandle& handle) {",
            "    AdapterT* ent = new (pev) AdapterT;",
            "    if (ent == nullptr) {",
            "        return 0;",
            "    }",
            "    ent->pev = pev;",
            '    std::snprintf(ent->m_adapter.mapClassname, sizeof(ent->m_adapter.mapClassname), "%s", mapClassname);',
            "    ent->m_adapter.scriptHandle = handle;",
            "    asIScriptObject* obj = rt->CreateReplacedEntityInstance(ent->m_adapter.mapClassname, handle);",
            "    if (obj != nullptr) {",
            "        obj->Release();",
            "    }",
            "    return 1;",
            "}",
            "",
            "static int TrySpawnScriptedEntityTrampoline(const char* mapClassname, entvars_s* pev, void* userData) {",
            "    auto* rt = static_cast<hl::scripting::ScriptRuntime*>(userData);",
            "    if (rt == nullptr || mapClassname == nullptr || pev == nullptr || !rt->IsInitialized() ||",
            "        !rt->GetEntityReplacements().HasReplacements()) {",
            "        return 0;",
            "    }",
            "    if (std::strlen(mapClassname) >= sizeof(ScriptedAdapterState::mapClassname)) {",
            "        return 0;",
            "    }",
            "    if (rt->GetEntityReplacements().IsDenylisted(mapClassname)) {",
            "        return 0;",
            "    }",
            "    const auto* entry = rt->GetEntityReplacements().Find(mapClassname);",
            "    if (entry == nullptr) {",
            "        return 0;",
            "    }",
            "    edict_t* entEdict = ENT(pev);",
            "    if (entEdict == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr || GET_PRIVATE(entEdict) != nullptr) {",
            "        return 0;",
            "    }",
            "    const hl::scripting::EntityHandle handle = rt->MakeEntityHandle(g_engfuncs.pfnIndexOfEdict(entEdict));",
        ]
    )

    for spec in adapters[:-1]:
        lines.append(f'    if (DerivesFromScriptType(entry->scriptType, "{spec["script_base"]}")) {{')
        lines.append(f'        return SpawnScriptedAdapter<{spec["adapter_name"]}>(rt, mapClassname, pev, handle);')
        lines.append("    }")
    if adapters:
        lines.append(f'    return SpawnScriptedAdapter<{adapters[-1]["adapter_name"]}>(rt, mapClassname, pev, handle);')
    else:
        lines.append("    return 0;")
    lines.extend(["}", ""])
    return "\n".join(lines)
