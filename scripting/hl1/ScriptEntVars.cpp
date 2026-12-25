#include "scripting/hl1/ScriptEntVars.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <new>
#include <type_traits>

#include "scripting/hl1/ScriptRuntime.h"
#include "scripting/hl1/ScriptSkillData.h"

namespace hl::scripting {

namespace {

static_assert(std::is_trivially_copyable_v<Vec3Value>, "Vec3Value must be trivially copyable");
static_assert(std::is_trivially_copyable_v<EntityHandle>, "EntityHandle must be trivially copyable");

int CheckRc(int rc, const char* context, std::string& outError) {
    if (rc < 0) {
        outError = std::string(context) + " failed with code " + std::to_string(rc);
    }
    return rc;
}

void ConstructVecDefault(Vec3Value* self) {
    new (self) Vec3Value{};
}

void ConstructVecXYZ(float x, float y, float z, Vec3Value* self) {
    new (self) Vec3Value{x, y, z};
}

Vec3Value VecAdd(const Vec3Value* a, const Vec3Value& b) {
    return Vec3Value{a->x + b.x, a->y + b.y, a->z + b.z};
}

Vec3Value VecSub(const Vec3Value* a, const Vec3Value& b) {
    return Vec3Value{a->x - b.x, a->y - b.y, a->z - b.z};
}

Vec3Value VecMul(const Vec3Value* a, float s) {
    return Vec3Value{a->x * s, a->y * s, a->z * s};
}

Vec3Value VecMulR(const Vec3Value* a, float s) {
    return Vec3Value{a->x * s, a->y * s, a->z * s};
}

Vec3Value VecNeg(const Vec3Value* a) {
    return Vec3Value{-a->x, -a->y, -a->z};
}

bool VecEquals(const Vec3Value* a, const Vec3Value& b) {
    return a->x == b.x && a->y == b.y && a->z == b.z;
}

float VecLength(const Vec3Value* a) {
    return std::sqrt(a->x * a->x + a->y * a->y + a->z * a->z);
}

float VecLength2D(const Vec3Value* a) {
    return std::sqrt(a->x * a->x + a->y * a->y);
}

float VecDot(const Vec3Value* a, const Vec3Value& b) {
    return a->x * b.x + a->y * b.y + a->z * b.z;
}

Vec3Value VecNormalize(const Vec3Value* a) {
    const float len = VecLength(a);
    if (len <= 0.0f) {
        return Vec3Value{};
    }
    const float inv = 1.0f / len;
    return Vec3Value{a->x * inv, a->y * inv, a->z * inv};
}

void ConstructEHandleDefault(void* self) {
    const EntityHandle empty{};
    std::memcpy(self, &empty, sizeof(empty));
}

bool EHandleEquals(const void* self, const void* other) {
    EntityHandle a{};
    EntityHandle b{};
    std::memcpy(&a, self, sizeof(a));
    std::memcpy(&b, other, sizeof(b));
    return a == b;
}

bool EHandleIsEmpty(const void* self) {
    EntityHandle a{};
    std::memcpy(&a, self, sizeof(a));
    return a.IsEmpty();
}

std::uint64_t EHandleGetMapEpoch(const void* self) {
    EntityHandle a{};
    std::memcpy(&a, self, sizeof(a));
    return a.GetMapEpoch();
}

template <EntVarsFieldId F> float EvGetF(const ScriptEntVars* self) {
    return self->GetFloat(F);
}
template <EntVarsFieldId F> void EvSetF(ScriptEntVars* self, float v) {
    self->SetFloat(F, v);
}
template <EntVarsFieldId F> int EvGetI(const ScriptEntVars* self) {
    return self->GetInt(F);
}
template <EntVarsFieldId F> void EvSetI(ScriptEntVars* self, int v) {
    self->SetInt(F, v);
}
template <EntVarsFieldId F> std::string EvGetS(const ScriptEntVars* self) {
    return self->GetString(F);
}
template <EntVarsFieldId F> void EvSetS(ScriptEntVars* self, const std::string& v) {
    self->SetString(F, v);
}
template <EntVarsFieldId F> Vec3Value EvGetV(const ScriptEntVars* self) {
    return self->GetVec(F);
}
template <EntVarsFieldId F> void EvSetV(ScriptEntVars* self, const Vec3Value& v) {
    self->SetVec(F, v);
}
template <EntVarsFieldId F> EntityHandle EvGetE(const ScriptEntVars* self) {
    return self->GetEdict(F);
}
template <EntVarsFieldId F> void EvSetE(ScriptEntVars* self, const void* raw) {
    EntityHandle v{};
    if (raw != nullptr) {
        std::memcpy(&v, raw, sizeof(v));
    }
    self->SetEdict(F, v);
}

int RegEvFloat(asIScriptEngine& engine, const char* name, float (*getter)(const ScriptEntVars*),
               void (*setter)(ScriptEntVars*, float), std::string& err) {
    std::string gdecl = std::string("float get_") + name + "() const property";
    std::string sdecl = std::string("void set_") + name + "(float) property";
    int rc = CheckRc(engine.RegisterObjectMethod("entvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
                     gdecl.c_str(), err);
    if (rc < 0)
        return rc;
    return CheckRc(engine.RegisterObjectMethod("entvars_t", sdecl.c_str(), asFUNCTION(setter), asCALL_CDECL_OBJFIRST),
                   sdecl.c_str(), err);
}

int RegEvInt(asIScriptEngine& engine, const char* name, int (*getter)(const ScriptEntVars*),
             void (*setter)(ScriptEntVars*, int), std::string& err) {
    std::string gdecl = std::string("int get_") + name + "() const property";
    std::string sdecl = std::string("void set_") + name + "(int) property";
    int rc = CheckRc(engine.RegisterObjectMethod("entvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
                     gdecl.c_str(), err);
    if (rc < 0)
        return rc;
    return CheckRc(engine.RegisterObjectMethod("entvars_t", sdecl.c_str(), asFUNCTION(setter), asCALL_CDECL_OBJFIRST),
                   sdecl.c_str(), err);
}

int RegEvString(asIScriptEngine& engine, const char* name, std::string (*getter)(const ScriptEntVars*),
                void (*setter)(ScriptEntVars*, const std::string&), std::string& err) {
    std::string gdecl = std::string("string get_") + name + "() const property";
    std::string sdecl = std::string("void set_") + name + "(const string &in) property";
    int rc = CheckRc(engine.RegisterObjectMethod("entvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
                     gdecl.c_str(), err);
    if (rc < 0)
        return rc;
    return CheckRc(engine.RegisterObjectMethod("entvars_t", sdecl.c_str(), asFUNCTION(setter), asCALL_CDECL_OBJFIRST),
                   sdecl.c_str(), err);
}

int RegEvVec(asIScriptEngine& engine, const char* name, Vec3Value (*getter)(const ScriptEntVars*),
             void (*setter)(ScriptEntVars*, const Vec3Value&), std::string& err) {
    std::string gdecl = std::string("Vector get_") + name + "() const property";
    std::string sdecl = std::string("void set_") + name + "(const Vector &in) property";
    int rc = CheckRc(engine.RegisterObjectMethod("entvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
                     gdecl.c_str(), err);
    if (rc < 0)
        return rc;
    return CheckRc(engine.RegisterObjectMethod("entvars_t", sdecl.c_str(), asFUNCTION(setter), asCALL_CDECL_OBJFIRST),
                   sdecl.c_str(), err);
}

int RegEvEdict(asIScriptEngine& engine, const char* name, EntityHandle (*getter)(const ScriptEntVars*),
               void (*setter)(ScriptEntVars*, const void*), std::string& err) {
    std::string gdecl = std::string("EHANDLE get_") + name + "() const property";
    std::string sdecl = std::string("void set_") + name + "(const EHANDLE &in) property";
    int rc = CheckRc(engine.RegisterObjectMethod("entvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
                     gdecl.c_str(), err);
    if (rc < 0)
        return rc;
    return CheckRc(engine.RegisterObjectMethod("entvars_t", sdecl.c_str(), asFUNCTION(setter), asCALL_CDECL_OBJFIRST),
                   sdecl.c_str(), err);
}

} // namespace

ScriptEntVars::ScriptEntVars(ScriptRuntime* runtime, EntityHandle handle) noexcept
    : m_runtime(runtime), m_handle(handle) {
    RefreshRawBinding();
}

void ScriptEntVars::RefreshRawBinding() noexcept {
    m_rawEntVars = nullptr;
    m_liveEpochPtr = nullptr;
    m_cachedEpoch = 0;
    m_liveFreePtr = nullptr;
    m_liveSerialPtr = nullptr;
    m_cachedSerial = 0;
    m_isLoadingPtr = nullptr;
    if (m_runtime == nullptr || m_handle.IsEmpty()) {
        return;
    }
    RawEntVarsBinding bind;
    if (m_runtime->GetHost().GetRawEntVarsBinding(m_handle.edictIndex, bind) && bind.rawPtr != nullptr &&
        bind.liveFreePtr != nullptr && bind.liveSerialPtr != nullptr) {
        m_rawEntVars = bind.rawPtr;
        m_liveEpochPtr = m_runtime->GetMapEpochPtr();
        m_cachedEpoch = m_handle.GetMapEpoch();
        m_liveFreePtr = bind.liveFreePtr;
        m_liveSerialPtr = bind.liveSerialPtr;
        m_cachedSerial = bind.cachedSerial;
        m_isLoadingPtr = m_runtime->GetContextPool().GetLoadingBytePtr();
    }
}

void ScriptEntVars::FillIntrinsicLayout(EntVarsLayoutDesc& out) noexcept {
    out.rawPtrOffset = offsetof(ScriptEntVars, m_rawEntVars);
    out.liveEpochPtrOffset = offsetof(ScriptEntVars, m_liveEpochPtr);
    out.cachedEpochOffset = offsetof(ScriptEntVars, m_cachedEpoch);
    out.liveFreePtrOffset = offsetof(ScriptEntVars, m_liveFreePtr);
    out.liveSerialPtrOffset = offsetof(ScriptEntVars, m_liveSerialPtr);
    out.cachedSerialOffset = offsetof(ScriptEntVars, m_cachedSerial);
    out.isLoadingPtrOffset = offsetof(ScriptEntVars, m_isLoadingPtr);
}

void ScriptEntVars::AddRef() noexcept {
    m_refCount.fetch_add(1, std::memory_order_relaxed);
}

void ScriptEntVars::Release() noexcept {
    if (m_refCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        delete this;
    }
}

int ScriptEntVars::Resolve() const noexcept {
    if (m_runtime == nullptr) {
        return -1;
    }
    return m_runtime->ResolveEntityHandle(m_handle);
}

bool ScriptEntVars::IsValid() const noexcept {
    return Resolve() >= 0;
}

EntityHandle ScriptEntVars::GetHandle() const noexcept {
    return IsValid() ? m_handle : EntityHandle::Invalid();
}

float ScriptEntVars::GetFloat(EntVarsFieldId field) const noexcept {
    if (m_runtime == nullptr) {
        return 0.0f;
    }
    if (const auto* fast = m_runtime->GetFastEntVarsOps()) {
        if (m_runtime->IsHandleFastMetaValid(m_handle) && fast->getFloat != nullptr) {
            return fast->getFloat(fast->ctx, m_handle.edictIndex, m_handle.serialNumber, field);
        }
        return 0.0f;
    }
    const int idx = Resolve();
    return idx >= 0 ? m_runtime->GetHost().GetEntVarsFloat(idx, field) : 0.0f;
}

void ScriptEntVars::SetFloat(EntVarsFieldId field, float value) noexcept {
    if (m_runtime == nullptr || m_runtime->GetContextPool().IsCurrentModuleLoading()) {
        return;
    }
    if (const auto* fast = m_runtime->GetFastEntVarsOps()) {
        if (m_runtime->IsHandleFastMetaValid(m_handle) && fast->setFloat != nullptr) {
            fast->setFloat(fast->ctx, m_handle.edictIndex, m_handle.serialNumber, field, value);
        }
        return;
    }
    const int idx = Resolve();
    if (idx >= 0) {
        m_runtime->GetHost().SetEntVarsFloat(idx, field, value);
    }
}

int ScriptEntVars::GetInt(EntVarsFieldId field) const noexcept {
    if (m_runtime == nullptr) {
        return 0;
    }
    if (const auto* fast = m_runtime->GetFastEntVarsOps()) {
        if (m_runtime->IsHandleFastMetaValid(m_handle) && fast->getInt != nullptr) {
            return fast->getInt(fast->ctx, m_handle.edictIndex, m_handle.serialNumber, field);
        }
        return 0;
    }
    const int idx = Resolve();
    return idx >= 0 ? m_runtime->GetHost().GetEntVarsInt(idx, field) : 0;
}

void ScriptEntVars::SetInt(EntVarsFieldId field, int value) noexcept {
    if (m_runtime == nullptr || m_runtime->GetContextPool().IsCurrentModuleLoading()) {
        return;
    }
    if (const auto* fast = m_runtime->GetFastEntVarsOps()) {
        if (m_runtime->IsHandleFastMetaValid(m_handle) && fast->setInt != nullptr) {
            fast->setInt(fast->ctx, m_handle.edictIndex, m_handle.serialNumber, field, value);
        }
        return;
    }
    const int idx = Resolve();
    if (idx >= 0) {
        m_runtime->GetHost().SetEntVarsInt(idx, field, value);
    }
}

std::string ScriptEntVars::GetString(EntVarsFieldId field) const {
    const int idx = Resolve();
    return idx >= 0 ? m_runtime->GetHost().GetEntVarsString(idx, field) : "";
}

void ScriptEntVars::SetString(EntVarsFieldId field, const std::string& value) {
    if (m_runtime == nullptr || m_runtime->GetContextPool().IsCurrentModuleLoading()) {
        return;
    }
    const int idx = Resolve();
    if (idx >= 0) {
        m_runtime->GetHost().SetEntVarsString(idx, field, value);
    }
}

Vec3Value ScriptEntVars::GetVec(EntVarsFieldId field) const noexcept {
    if (m_runtime == nullptr) {
        return Vec3Value{};
    }
    if (const auto* fast = m_runtime->GetFastEntVarsOps()) {
        if (m_runtime->IsHandleFastMetaValid(m_handle) && fast->getVec != nullptr) {
            return fast->getVec(fast->ctx, m_handle.edictIndex, m_handle.serialNumber, field);
        }
        return Vec3Value{};
    }
    const int idx = Resolve();
    return idx >= 0 ? m_runtime->GetHost().GetEntVarsVec(idx, field) : Vec3Value{};
}

void ScriptEntVars::SetVec(EntVarsFieldId field, const Vec3Value& value) noexcept {
    if (m_runtime == nullptr || m_runtime->GetContextPool().IsCurrentModuleLoading()) {
        return;
    }
    if (const auto* fast = m_runtime->GetFastEntVarsOps()) {
        if (m_runtime->IsHandleFastMetaValid(m_handle) && fast->setVec != nullptr) {
            fast->setVec(fast->ctx, m_handle.edictIndex, m_handle.serialNumber, field, value);
        }
        return;
    }
    const int idx = Resolve();
    if (idx >= 0) {
        m_runtime->GetHost().SetEntVarsVec(idx, field, value);
    }
}

EntityHandle ScriptEntVars::GetEdict(EntVarsFieldId field) const noexcept {
    const int idx = Resolve();
    if (idx < 0) {
        return EntityHandle::Invalid();
    }
    const int target = m_runtime->GetHost().GetEntVarsEdict(idx, field);
    return target >= 0 ? m_runtime->MakeEntityHandle(target) : EntityHandle::Invalid();
}

void ScriptEntVars::SetEdict(EntVarsFieldId field, const EntityHandle& value) noexcept {
    if (m_runtime == nullptr || m_runtime->GetContextPool().IsCurrentModuleLoading()) {
        return;
    }
    const int idx = Resolve();
    if (idx < 0) {
        return;
    }
    const int target = value.IsEmpty() ? -1 : m_runtime->ResolveEntityHandle(value);
    if (value.IsEmpty() || target >= 0) {
        m_runtime->GetHost().SetEntVarsEdict(idx, field, target);
    }
}

void ScriptGlobalVars::Attach(ScriptRuntime* runtime) noexcept {
    m_runtime = runtime;
}

float ScriptGlobalVars::GetTime() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetTime() : 0.0f;
}

float ScriptGlobalVars::GetFrametime() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalFrametime() : 0.0f;
}

std::string ScriptGlobalVars::GetMapName() const {
    return m_runtime != nullptr ? m_runtime->GetHost().GetMapName() : "";
}

int ScriptGlobalVars::GetMaxClients() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalMaxClients() : 0;
}

int ScriptGlobalVars::GetMaxEntities() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetMaxEntities() : 0;
}

float ScriptGlobalVars::GetDeathmatch() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalDeathmatch() : 0.0f;
}

float ScriptGlobalVars::GetCoop() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalCoop() : 0.0f;
}

float ScriptGlobalVars::GetTeamplay() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalTeamplay() : 0.0f;
}

Vec3Value ScriptGlobalVars::GetVForward() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalVForward() : Vec3Value{};
}

Vec3Value ScriptGlobalVars::GetVRight() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalVRight() : Vec3Value{};
}

Vec3Value ScriptGlobalVars::GetVUp() const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalVUp() : Vec3Value{};
}

int RegisterGoldSrcTypes(asIScriptEngine& engine, ScriptRuntime& runtime, std::string& outError) {
    int rc = CheckRc(engine.RegisterObjectType("Vector", sizeof(Vec3Value),
                                               asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS | asOBJ_APP_CLASS_ALLFLOATS),
                     "type Vector", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("Vector", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructVecDefault), asCALL_CDECL_OBJLAST),
                 "Vector()", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("Vector", asBEHAVE_CONSTRUCT, "void f(float x, float y, float z)",
                                                asFUNCTION(ConstructVecXYZ), asCALL_CDECL_OBJLAST),
                 "Vector(x,y,z)", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("Vector", "float x", asOFFSET(Vec3Value, x)), "Vector::x", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("Vector", "float y", asOFFSET(Vec3Value, y)), "Vector::y", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("Vector", "float z", asOFFSET(Vec3Value, z)), "Vector::z", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("Vector", "Vector opAdd(const Vector &in) const", asFUNCTION(VecAdd),
                                             asCALL_CDECL_OBJFIRST),
                 "Vector::opAdd", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("Vector", "Vector opSub(const Vector &in) const", asFUNCTION(VecSub),
                                             asCALL_CDECL_OBJFIRST),
                 "Vector::opSub", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterObjectMethod("Vector", "Vector opMul(float) const", asFUNCTION(VecMul), asCALL_CDECL_OBJFIRST),
        "Vector::opMul", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("Vector", "Vector opMul_r(float) const", asFUNCTION(VecMulR),
                                             asCALL_CDECL_OBJFIRST),
                 "Vector::opMul_r", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterObjectMethod("Vector", "Vector opNeg() const", asFUNCTION(VecNeg), asCALL_CDECL_OBJFIRST),
        "Vector::opNeg", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("Vector", "bool opEquals(const Vector &in) const", asFUNCTION(VecEquals),
                                             asCALL_CDECL_OBJFIRST),
                 "Vector::opEquals", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterObjectMethod("Vector", "float Length() const", asFUNCTION(VecLength), asCALL_CDECL_OBJFIRST),
        "Vector::Length", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(
        engine.RegisterObjectMethod("Vector", "float Length2D() const", asFUNCTION(VecLength2D), asCALL_CDECL_OBJFIRST),
        "Vector::Length2D", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("Vector", "float DotProduct(const Vector &in) const", asFUNCTION(VecDot),
                                             asCALL_CDECL_OBJFIRST),
                 "Vector::DotProduct", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("Vector", "Vector Normalize() const", asFUNCTION(VecNormalize),
                                             asCALL_CDECL_OBJFIRST),
                 "Vector::Normalize", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterObjectType("EHANDLE", sizeof(EntityHandle),
                                           asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS | asOBJ_APP_CLASS_ALLINTS),
                 "type EHANDLE", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("EHANDLE", asBEHAVE_CONSTRUCT, "void f()",
                                                asFUNCTION(ConstructEHandleDefault), asCALL_CDECL_OBJLAST),
                 "EHANDLE()", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("EHANDLE", "int edictIndex", asOFFSET(EntityHandle, edictIndex)),
                 "EHANDLE::edictIndex", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectProperty("EHANDLE", "int serialNumber", asOFFSET(EntityHandle, serialNumber)),
                 "EHANDLE::serialNumber", outError);
    if (rc < 0)
        return rc;
    rc =
        CheckRc(engine.RegisterObjectProperty("EHANDLE", "uint slotGeneration", asOFFSET(EntityHandle, slotGeneration)),
                "EHANDLE::slotGeneration", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("EHANDLE", "uint64 get_mapEpoch() const property",
                                             asFUNCTION(EHandleGetMapEpoch), asCALL_CDECL_OBJFIRST),
                 "EHANDLE::mapEpoch", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("EHANDLE", "bool IsEmpty() const", asFUNCTION(EHandleIsEmpty),
                                             asCALL_CDECL_OBJFIRST),
                 "EHANDLE::IsEmpty", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("EHANDLE", "bool opEquals(const EHANDLE &in) const",
                                             asFUNCTION(EHandleEquals), asCALL_CDECL_OBJFIRST),
                 "EHANDLE::opEquals", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterObjectType("entvars_t", 0, asOBJ_REF), "type entvars_t", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("entvars_t", asBEHAVE_ADDREF, "void f()",
                                                asMETHOD(ScriptEntVars, AddRef), asCALL_THISCALL),
                 "entvars_t::AddRef", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectBehaviour("entvars_t", asBEHAVE_RELEASE, "void f()",
                                                asMETHOD(ScriptEntVars, Release), asCALL_THISCALL),
                 "entvars_t::Release", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("entvars_t", "bool IsValid() const", asMETHOD(ScriptEntVars, IsValid),
                                             asCALL_THISCALL),
                 "entvars_t::IsValid", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("entvars_t", "EHANDLE GetHandle() const",
                                             asMETHOD(ScriptEntVars, GetHandle), asCALL_THISCALL),
                 "entvars_t::GetHandle", outError);
    if (rc < 0)
        return rc;

#define HL_EV_STR(name, id)                                                                                            \
    if ((rc = RegEvString(engine, name, &EvGetS<EntVarsFieldId::id>, &EvSetS<EntVarsFieldId::id>, outError)) < 0)      \
        return rc;
#define HL_EV_VEC(name, id)                                                                                            \
    if ((rc = RegEvVec(engine, name, &EvGetV<EntVarsFieldId::id>, &EvSetV<EntVarsFieldId::id>, outError)) < 0)         \
        return rc;
#define HL_EV_FLT(name, id)                                                                                            \
    if ((rc = RegEvFloat(engine, name, &EvGetF<EntVarsFieldId::id>, &EvSetF<EntVarsFieldId::id>, outError)) < 0)       \
        return rc;
#define HL_EV_INT(name, id)                                                                                            \
    if ((rc = RegEvInt(engine, name, &EvGetI<EntVarsFieldId::id>, &EvSetI<EntVarsFieldId::id>, outError)) < 0)         \
        return rc;
#define HL_EV_ENT(name, id)                                                                                            \
    if ((rc = RegEvEdict(engine, name, &EvGetE<EntVarsFieldId::id>, &EvSetE<EntVarsFieldId::id>, outError)) < 0)       \
        return rc;

    HL_EV_STR("classname", Classname)
    HL_EV_STR("globalname", Globalname)
    HL_EV_STR("targetname", Targetname)
    HL_EV_STR("target", Target)
    HL_EV_STR("netname", Netname)
    HL_EV_STR("message", Message)
    HL_EV_STR("model", Model)
    HL_EV_STR("noise", Noise)
    HL_EV_STR("noise1", Noise1)
    HL_EV_STR("noise2", Noise2)
    HL_EV_STR("noise3", Noise3)

    HL_EV_VEC("origin", Origin)
    HL_EV_VEC("oldorigin", OldOrigin)
    HL_EV_VEC("velocity", Velocity)
    HL_EV_VEC("basevelocity", BaseVelocity)
    HL_EV_VEC("movedir", MoveDir)
    HL_EV_VEC("angles", Angles)
    HL_EV_VEC("avelocity", AVelocity)
    HL_EV_VEC("punchangle", PunchAngle)
    HL_EV_VEC("v_angle", VAngle)
    HL_EV_VEC("absmin", AbsMin)
    HL_EV_VEC("absmax", AbsMax)
    HL_EV_VEC("mins", Mins)
    HL_EV_VEC("maxs", Maxs)
    HL_EV_VEC("size", Size)
    HL_EV_VEC("view_ofs", ViewOfs)
    HL_EV_VEC("rendercolor", RenderColor)
    HL_EV_VEC("vuser1", VUser1)
    HL_EV_VEC("vuser2", VUser2)
    HL_EV_VEC("vuser3", VUser3)
    HL_EV_VEC("vuser4", VUser4)

    HL_EV_FLT("health", Health)
    HL_EV_FLT("max_health", MaxHealth)
    HL_EV_FLT("armorvalue", ArmorValue)
    HL_EV_FLT("armortype", ArmorType)
    HL_EV_FLT("takedamage", TakeDamage)
    HL_EV_FLT("frags", Frags)
    HL_EV_FLT("dmg", Dmg)
    HL_EV_FLT("dmg_take", DmgTake)
    HL_EV_FLT("dmg_save", DmgSave)
    HL_EV_FLT("dmgtime", DmgTime)
    HL_EV_FLT("speed", Speed)
    HL_EV_FLT("maxspeed", MaxSpeed)
    HL_EV_FLT("yaw_speed", YawSpeed)
    HL_EV_FLT("gravity", Gravity)
    HL_EV_FLT("friction", Friction)
    HL_EV_FLT("nextthink", NextThink)
    HL_EV_FLT("ltime", LTime)
    HL_EV_FLT("frame", Frame)
    HL_EV_FLT("framerate", FrameRate)
    HL_EV_FLT("animtime", AnimTime)
    HL_EV_FLT("scale", Scale)
    HL_EV_FLT("renderamt", RenderAmt)
    HL_EV_FLT("air_finished", AirFinished)
    HL_EV_FLT("pain_finished", PainFinished)
    HL_EV_FLT("radsuit_finished", RadsuitFinished)
    HL_EV_FLT("fov", Fov)
    HL_EV_FLT("flFallVelocity", FallVelocity)
    HL_EV_FLT("fuser1", FUser1)
    HL_EV_FLT("fuser2", FUser2)
    HL_EV_FLT("fuser3", FUser3)
    HL_EV_FLT("fuser4", FUser4)

    HL_EV_INT("deadflag", DeadFlag)
    HL_EV_INT("effects", Effects)
    HL_EV_INT("skin", Skin)
    HL_EV_INT("body", Body)
    HL_EV_INT("sequence", Sequence)
    HL_EV_INT("gaitsequence", GaitSequence)
    HL_EV_INT("solid", Solid)
    HL_EV_INT("movetype", MoveType)
    HL_EV_INT("flags", Flags)
    HL_EV_INT("spawnflags", SpawnFlags)
    HL_EV_INT("waterlevel", WaterLevel)
    HL_EV_INT("watertype", WaterType)
    HL_EV_INT("rendermode", RenderMode)
    HL_EV_INT("renderfx", RenderFx)
    HL_EV_INT("modelindex", ModelIndex)
    HL_EV_INT("viewmodel", ViewModel)
    HL_EV_INT("weaponmodel", WeaponModel)
    HL_EV_INT("weapons", Weapons)
    HL_EV_INT("button", Button)
    HL_EV_INT("oldbuttons", OldButtons)
    HL_EV_INT("impulse", Impulse)
    HL_EV_INT("colormap", ColorMap)
    HL_EV_INT("team", Team)
    HL_EV_INT("light_level", LightLevel)
    HL_EV_INT("fixangle", FixAngle)
    HL_EV_INT("playerclass", PlayerClass)
    HL_EV_INT("weaponanim", WeaponAnim)
    HL_EV_INT("pushmsec", PushMsec)
    HL_EV_INT("bInDuck", BInDuck)
    HL_EV_INT("groupinfo", GroupInfo)
    HL_EV_INT("iuser1", IUser1)
    HL_EV_INT("iuser2", IUser2)
    HL_EV_INT("iuser3", IUser3)
    HL_EV_INT("iuser4", IUser4)

    HL_EV_ENT("owner", Owner)
    HL_EV_ENT("enemy", Enemy)
    HL_EV_ENT("aiment", AimEnt)
    HL_EV_ENT("groundentity", GroundEntity)
    HL_EV_ENT("chain", Chain)
    HL_EV_ENT("dmg_inflictor", DmgInflictor)
    HL_EV_ENT("euser1", EUser1)
    HL_EV_ENT("euser2", EUser2)
    HL_EV_ENT("euser3", EUser3)
    HL_EV_ENT("euser4", EUser4)

#undef HL_EV_STR
#undef HL_EV_VEC
#undef HL_EV_FLT
#undef HL_EV_INT
#undef HL_EV_ENT

    rc =
        CheckRc(engine.RegisterObjectType("globalvars_t", 0, asOBJ_REF | asOBJ_NOCOUNT), "type globalvars_t", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "float get_time() const property",
                                             asMETHOD(ScriptGlobalVars, GetTime), asCALL_THISCALL),
                 "globalvars_t::time", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "float get_frametime() const property",
                                             asMETHOD(ScriptGlobalVars, GetFrametime), asCALL_THISCALL),
                 "globalvars_t::frametime", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "string get_mapname() const property",
                                             asMETHOD(ScriptGlobalVars, GetMapName), asCALL_THISCALL),
                 "globalvars_t::mapname", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "int get_maxClients() const property",
                                             asMETHOD(ScriptGlobalVars, GetMaxClients), asCALL_THISCALL),
                 "globalvars_t::maxClients", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "int get_maxEntities() const property",
                                             asMETHOD(ScriptGlobalVars, GetMaxEntities), asCALL_THISCALL),
                 "globalvars_t::maxEntities", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "float get_deathmatch() const property",
                                             asMETHOD(ScriptGlobalVars, GetDeathmatch), asCALL_THISCALL),
                 "globalvars_t::deathmatch", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "float get_coop() const property",
                                             asMETHOD(ScriptGlobalVars, GetCoop), asCALL_THISCALL),
                 "globalvars_t::coop", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "float get_teamplay() const property",
                                             asMETHOD(ScriptGlobalVars, GetTeamplay), asCALL_THISCALL),
                 "globalvars_t::teamplay", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "Vector get_v_forward() const property",
                                             asMETHOD(ScriptGlobalVars, GetVForward), asCALL_THISCALL),
                 "globalvars_t::v_forward", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "Vector get_v_right() const property",
                                             asMETHOD(ScriptGlobalVars, GetVRight), asCALL_THISCALL),
                 "globalvars_t::v_right", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("globalvars_t", "Vector get_v_up() const property",
                                             asMETHOD(ScriptGlobalVars, GetVUp), asCALL_THISCALL),
                 "globalvars_t::v_up", outError);
    if (rc < 0)
        return rc;

    ScriptGlobalVars* gvars = runtime.GetGlobalVars();
    rc = CheckRc(engine.RegisterGlobalProperty("globalvars_t gpGlobals", gvars), "global gpGlobals", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterObjectType("skilldata_t", 0, asOBJ_REF | asOBJ_NOCOUNT), "type skilldata_t", outError);
    if (rc < 0)
        return rc;
#define HL_SD_INT(field)                                                                                               \
    rc = CheckRc(engine.RegisterObjectProperty("skilldata_t", "int " #field, asOFFSET(ScriptSkillData, field)),        \
                 "skilldata_t::" #field, outError);                                                                    \
    if (rc < 0)                                                                                                        \
        return rc;
#define HL_SD_FLT(field)                                                                                               \
    rc = CheckRc(engine.RegisterObjectProperty("skilldata_t", "float " #field, asOFFSET(ScriptSkillData, field)),      \
                 "skilldata_t::" #field, outError);                                                                    \
    if (rc < 0)                                                                                                        \
        return rc;
    HL_SD_INT(iSkillLevel)
    HL_SD_FLT(agruntHealth)
    HL_SD_FLT(agruntDmgPunch)
    HL_SD_FLT(apacheHealth)
    HL_SD_FLT(barneyHealth)
    HL_SD_FLT(bigmommaHealthFactor)
    HL_SD_FLT(bigmommaDmgSlash)
    HL_SD_FLT(bigmommaDmgBlast)
    HL_SD_FLT(bigmommaRadiusBlast)
    HL_SD_FLT(bullsquidHealth)
    HL_SD_FLT(bullsquidDmgBite)
    HL_SD_FLT(bullsquidDmgWhip)
    HL_SD_FLT(bullsquidDmgSpit)
    HL_SD_FLT(gargantuaHealth)
    HL_SD_FLT(gargantuaDmgSlash)
    HL_SD_FLT(gargantuaDmgFire)
    HL_SD_FLT(gargantuaDmgStomp)
    HL_SD_FLT(hassassinHealth)
    HL_SD_FLT(headcrabHealth)
    HL_SD_FLT(headcrabDmgBite)
    HL_SD_FLT(hgruntHealth)
    HL_SD_FLT(hgruntDmgKick)
    HL_SD_FLT(hgruntShotgunPellets)
    HL_SD_FLT(hgruntGrenadeSpeed)
    HL_SD_FLT(houndeyeHealth)
    HL_SD_FLT(houndeyeDmgBlast)
    HL_SD_FLT(slaveHealth)
    HL_SD_FLT(slaveDmgClaw)
    HL_SD_FLT(slaveDmgClawrake)
    HL_SD_FLT(slaveDmgZap)
    HL_SD_FLT(ichthyosaurHealth)
    HL_SD_FLT(ichthyosaurDmgShake)
    HL_SD_FLT(leechHealth)
    HL_SD_FLT(leechDmgBite)
    HL_SD_FLT(controllerHealth)
    HL_SD_FLT(controllerDmgZap)
    HL_SD_FLT(controllerSpeedBall)
    HL_SD_FLT(controllerDmgBall)
    HL_SD_FLT(nihilanthHealth)
    HL_SD_FLT(nihilanthZap)
    HL_SD_FLT(scientistHealth)
    HL_SD_FLT(snarkHealth)
    HL_SD_FLT(snarkDmgBite)
    HL_SD_FLT(snarkDmgPop)
    HL_SD_FLT(zombieHealth)
    HL_SD_FLT(zombieDmgOneSlash)
    HL_SD_FLT(zombieDmgBothSlash)
    HL_SD_FLT(turretHealth)
    HL_SD_FLT(miniturretHealth)
    HL_SD_FLT(sentryHealth)
    HL_SD_FLT(plrDmgCrowbar)
    HL_SD_FLT(plrDmg9MM)
    HL_SD_FLT(plrDmg357)
    HL_SD_FLT(plrDmgMP5)
    HL_SD_FLT(plrDmgM203Grenade)
    HL_SD_FLT(plrDmgBuckshot)
    HL_SD_FLT(plrDmgCrossbowClient)
    HL_SD_FLT(plrDmgCrossbowMonster)
    HL_SD_FLT(plrDmgRPG)
    HL_SD_FLT(plrDmgGauss)
    HL_SD_FLT(plrDmgEgonNarrow)
    HL_SD_FLT(plrDmgEgonWide)
    HL_SD_FLT(plrDmgHornet)
    HL_SD_FLT(plrDmgHandGrenade)
    HL_SD_FLT(plrDmgSatchel)
    HL_SD_FLT(plrDmgTripmine)
    HL_SD_FLT(monDmg9MM)
    HL_SD_FLT(monDmgMP5)
    HL_SD_FLT(monDmg12MM)
    HL_SD_FLT(monDmgHornet)
    HL_SD_FLT(suitchargerCapacity)
    HL_SD_FLT(batteryCapacity)
    HL_SD_FLT(healthchargerCapacity)
    HL_SD_FLT(healthkitCapacity)
    HL_SD_FLT(scientistHeal)
    HL_SD_FLT(monHead)
    HL_SD_FLT(monChest)
    HL_SD_FLT(monStomach)
    HL_SD_FLT(monLeg)
    HL_SD_FLT(monArm)
    HL_SD_FLT(plrHead)
    HL_SD_FLT(plrChest)
    HL_SD_FLT(plrStomach)
    HL_SD_FLT(plrLeg)
    HL_SD_FLT(plrArm)
#undef HL_SD_INT
#undef HL_SD_FLT

    static ScriptSkillData s_fallbackSkillData;
    ScriptSkillData* skillPtr = runtime.GetHost().GetSkillDataPtr();
    if (skillPtr == nullptr) {
        skillPtr = &s_fallbackSkillData;
    }
    rc = CheckRc(engine.RegisterGlobalProperty("skilldata_t gSkillData", skillPtr), "global gSkillData", outError);
    if (rc < 0)
        return rc;

    return asSUCCESS;
}

} // namespace hl::scripting
