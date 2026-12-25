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

int RegEvEdictRo(asIScriptEngine& engine, const char* name, EntityHandle (*getter)(const ScriptEntVars*),
                 std::string& err) {
    std::string gdecl = std::string("EHANDLE get_") + name + "() const property";
    return CheckRc(engine.RegisterObjectMethod("entvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
                   gdecl.c_str(), err);
}

int EvGetController(const ScriptEntVars* self, int index) {
    return self->GetByte(EntVarsFieldId::Controller, index);
}
void EvSetController(ScriptEntVars* self, int index, int value) {
    self->SetByte(EntVarsFieldId::Controller, index, value);
}
int EvGetBlending(const ScriptEntVars* self, int index) {
    return self->GetByte(EntVarsFieldId::Blending, index);
}
void EvSetBlending(ScriptEntVars* self, int index, int value) {
    self->SetByte(EntVarsFieldId::Blending, index, value);
}

template <GlobalVarsFieldId F> float GvGetF(const ScriptGlobalVars* self) {
    return self->GetGlobalFloat(F);
}
template <GlobalVarsFieldId F> int GvGetI(const ScriptGlobalVars* self) {
    return self->GetGlobalInt(F);
}
template <GlobalVarsFieldId F> std::string GvGetS(const ScriptGlobalVars* self) {
    return self->GetGlobalString(F);
}
template <GlobalVarsFieldId F> Vec3Value GvGetV(const ScriptGlobalVars* self) {
    return self->GetGlobalVec(F);
}
template <GlobalVarsFieldId F> EntityHandle GvGetE(const ScriptGlobalVars* self) {
    return self->GetGlobalEdict(F);
}

int RegGvFloat(asIScriptEngine& engine, const char* name, float (*getter)(const ScriptGlobalVars*), std::string& err) {
    std::string gdecl = std::string("float get_") + name + "() const property";
    return CheckRc(
        engine.RegisterObjectMethod("globalvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
        gdecl.c_str(), err);
}
int RegGvInt(asIScriptEngine& engine, const char* name, int (*getter)(const ScriptGlobalVars*), std::string& err) {
    std::string gdecl = std::string("int get_") + name + "() const property";
    return CheckRc(
        engine.RegisterObjectMethod("globalvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
        gdecl.c_str(), err);
}
int RegGvString(asIScriptEngine& engine, const char* name, std::string (*getter)(const ScriptGlobalVars*),
                std::string& err) {
    std::string gdecl = std::string("string get_") + name + "() const property";
    return CheckRc(
        engine.RegisterObjectMethod("globalvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
        gdecl.c_str(), err);
}
int RegGvVec(asIScriptEngine& engine, const char* name, Vec3Value (*getter)(const ScriptGlobalVars*),
             std::string& err) {
    std::string gdecl = std::string("Vector get_") + name + "() const property";
    return CheckRc(
        engine.RegisterObjectMethod("globalvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
        gdecl.c_str(), err);
}
int RegGvEdict(asIScriptEngine& engine, const char* name, EntityHandle (*getter)(const ScriptGlobalVars*),
               std::string& err) {
    std::string gdecl = std::string("EHANDLE get_") + name + "() const property";
    return CheckRc(
        engine.RegisterObjectMethod("globalvars_t", gdecl.c_str(), asFUNCTION(getter), asCALL_CDECL_OBJFIRST),
        gdecl.c_str(), err);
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
    out.refCountOffset = offsetof(ScriptEntVars, m_refCount);
}

void ScriptEntVars::AddRef() noexcept {
    ++m_refCount;
}

void ScriptEntVars::Release() noexcept {
    if (--m_refCount == 0) {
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

int ScriptEntVars::GetByte(EntVarsFieldId field, int index) const noexcept {
    const int idx = Resolve();
    return idx >= 0 ? m_runtime->GetHost().GetEntVarsByte(idx, field, index) : 0;
}

void ScriptEntVars::SetByte(EntVarsFieldId field, int index, int value) noexcept {
    if (m_runtime == nullptr || m_runtime->GetContextPool().IsCurrentModuleLoading()) {
        return;
    }
    const int idx = Resolve();
    if (idx >= 0) {
        m_runtime->GetHost().SetEntVarsByte(idx, field, index, value);
    }
}

void ScriptGlobalVars::Attach(ScriptRuntime* runtime) noexcept {
    m_runtime = runtime;
}

float ScriptGlobalVars::GetGlobalFloat(GlobalVarsFieldId field) const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalVarsFloat(field) : 0.0f;
}

int ScriptGlobalVars::GetGlobalInt(GlobalVarsFieldId field) const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalVarsInt(field) : 0;
}

std::string ScriptGlobalVars::GetGlobalString(GlobalVarsFieldId field) const {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalVarsString(field) : "";
}

Vec3Value ScriptGlobalVars::GetGlobalVec(GlobalVarsFieldId field) const noexcept {
    return m_runtime != nullptr ? m_runtime->GetHost().GetGlobalVarsVec(field) : Vec3Value{};
}

EntityHandle ScriptGlobalVars::GetGlobalEdict(GlobalVarsFieldId field) const noexcept {
    if (m_runtime == nullptr) {
        return EntityHandle::Invalid();
    }
    const int target = m_runtime->GetHost().GetGlobalVarsEdict(field);
    return target >= 0 ? m_runtime->MakeEntityHandle(target) : EntityHandle::Invalid();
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

#define HL_ENTVARS_STR(enumName, fieldName)                                                                            \
    if ((rc = RegEvString(engine, #fieldName, &EvGetS<EntVarsFieldId::enumName>, &EvSetS<EntVarsFieldId::enumName>,    \
                          outError)) < 0)                                                                              \
        return rc;
#define HL_ENTVARS_VEC(enumName, fieldName)                                                                            \
    if ((rc = RegEvVec(engine, #fieldName, &EvGetV<EntVarsFieldId::enumName>, &EvSetV<EntVarsFieldId::enumName>,       \
                       outError)) < 0)                                                                                 \
        return rc;
#define HL_ENTVARS_FLOAT(enumName, fieldName)                                                                          \
    if ((rc = RegEvFloat(engine, #fieldName, &EvGetF<EntVarsFieldId::enumName>, &EvSetF<EntVarsFieldId::enumName>,     \
                         outError)) < 0)                                                                               \
        return rc;
#define HL_ENTVARS_INT(enumName, fieldName)                                                                            \
    if ((rc = RegEvInt(engine, #fieldName, &EvGetI<EntVarsFieldId::enumName>, &EvSetI<EntVarsFieldId::enumName>,       \
                       outError)) < 0)                                                                                 \
        return rc;
#define HL_ENTVARS_EDICT(enumName, fieldName)                                                                          \
    if ((rc = RegEvEdict(engine, #fieldName, &EvGetE<EntVarsFieldId::enumName>, &EvSetE<EntVarsFieldId::enumName>,     \
                         outError)) < 0)                                                                               \
        return rc;
#define HL_ENTVARS_EDICT_RO(enumName, fieldName)                                                                       \
    if ((rc = RegEvEdictRo(engine, #fieldName, &EvGetE<EntVarsFieldId::enumName>, outError)) < 0)                      \
        return rc;
#include "scripting/hl1/hl1_progdefs_fields.def"

    rc = CheckRc(engine.RegisterObjectMethod("entvars_t", "int GetController(int) const", asFUNCTION(EvGetController),
                                             asCALL_CDECL_OBJFIRST),
                 "entvars_t::GetController", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("entvars_t", "void SetController(int, int)", asFUNCTION(EvSetController),
                                             asCALL_CDECL_OBJFIRST),
                 "entvars_t::SetController", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("entvars_t", "int GetBlending(int) const", asFUNCTION(EvGetBlending),
                                             asCALL_CDECL_OBJFIRST),
                 "entvars_t::GetBlending", outError);
    if (rc < 0)
        return rc;
    rc = CheckRc(engine.RegisterObjectMethod("entvars_t", "void SetBlending(int, int)", asFUNCTION(EvSetBlending),
                                             asCALL_CDECL_OBJFIRST),
                 "entvars_t::SetBlending", outError);
    if (rc < 0)
        return rc;

    rc =
        CheckRc(engine.RegisterObjectType("globalvars_t", 0, asOBJ_REF | asOBJ_NOCOUNT), "type globalvars_t", outError);
    if (rc < 0)
        return rc;

#define HL_GLOBALVARS_FLOAT(enumName, fieldName)                                                                       \
    if ((rc = RegGvFloat(engine, #fieldName, &GvGetF<GlobalVarsFieldId::enumName>, outError)) < 0)                     \
        return rc;
#define HL_GLOBALVARS_INT(enumName, fieldName)                                                                         \
    if ((rc = RegGvInt(engine, #fieldName, &GvGetI<GlobalVarsFieldId::enumName>, outError)) < 0)                       \
        return rc;
#define HL_GLOBALVARS_VEC(enumName, fieldName)                                                                         \
    if ((rc = RegGvVec(engine, #fieldName, &GvGetV<GlobalVarsFieldId::enumName>, outError)) < 0)                       \
        return rc;
#define HL_GLOBALVARS_STR(enumName, fieldName)                                                                         \
    if ((rc = RegGvString(engine, #fieldName, &GvGetS<GlobalVarsFieldId::enumName>, outError)) < 0)                    \
        return rc;
#define HL_GLOBALVARS_EDICT(enumName, fieldName)                                                                       \
    if ((rc = RegGvEdict(engine, #fieldName, &GvGetE<GlobalVarsFieldId::enumName>, outError)) < 0)                     \
        return rc;
#include "scripting/hl1/hl1_progdefs_fields.def"

    ScriptGlobalVars* gvars = runtime.GetGlobalVars();
    rc = CheckRc(engine.RegisterGlobalProperty("globalvars_t gpGlobals", gvars), "global gpGlobals", outError);
    if (rc < 0)
        return rc;

    rc = CheckRc(engine.RegisterObjectType("skilldata_t", 0, asOBJ_REF | asOBJ_NOCOUNT), "type skilldata_t", outError);
    if (rc < 0)
        return rc;
#define HL_SKILL_INT(field, defaultVal)                                                                                \
    rc = CheckRc(engine.RegisterObjectProperty("skilldata_t", "int " #field, asOFFSET(ScriptSkillData, field)),        \
                 "skilldata_t::" #field, outError);                                                                    \
    if (rc < 0)                                                                                                        \
        return rc;
#define HL_SKILL_FLOAT(field, defaultVal)                                                                              \
    rc = CheckRc(engine.RegisterObjectProperty("skilldata_t", "float " #field, asOFFSET(ScriptSkillData, field)),      \
                 "skilldata_t::" #field, outError);                                                                    \
    if (rc < 0)                                                                                                        \
        return rc;
#include "scripting/hl1/hl1_skill_fields.def"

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
