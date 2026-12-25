#include "scripting/core/ScriptMathBindings.h"

#include <cmath>
#include <cstddef>
#include <new>
#include <type_traits>

#include "scripting/core/MathTypes.h"
#include "scripting/jit/JitConfig.h"

namespace hl::scripting {

namespace math_bindings_detail {

static_assert(std::is_trivially_copyable_v<Vec3Value>, "Vec3Value must be trivially copyable");

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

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

float MathDotProduct(const Vec3Value& a, const Vec3Value& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float MathSqrt(float x) noexcept {
    return x <= 0.0f ? 0.0f : std::sqrt(x);
}

float MathSin(float x) noexcept {
    return std::sin(x);
}

float MathCos(float x) noexcept {
    return std::cos(x);
}

float MathFabs(float x) noexcept {
    return std::fabs(x);
}

float MathAtan2(float y, float x) noexcept {
    return std::atan2(y, x);
}

float MathFloor(float x) noexcept {
    return std::floor(x);
}

float MathCeil(float x) noexcept {
    return std::ceil(x);
}

float MathClamp(float v, float lo, float hi) noexcept {
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

void MathAngleVectors(const Vec3Value& angles, Vec3Value& outForward, Vec3Value& outRight, Vec3Value& outUp) noexcept {
    const float pitch = angles.x * kDegToRad;
    const float yaw = angles.y * kDegToRad;
    const float roll = angles.z * kDegToRad;

    const float sp = std::sin(pitch);
    const float cp = std::cos(pitch);
    const float sy = std::sin(yaw);
    const float cy = std::cos(yaw);
    const float sr = std::sin(roll);
    const float cr = std::cos(roll);

    outForward = {cp * cy, cp * sy, -sp};
    outRight = {-1.0f * sr * sp * cy + -1.0f * cr * -sy, -1.0f * sr * sp * sy + -1.0f * cr * cy, -1.0f * sr * cp};
    outUp = {cr * sp * cy + -sr * -sy, cr * sp * sy + -sr * cy, cr * cp};
}

} // namespace math_bindings_detail
using namespace math_bindings_detail;

int RegisterVectorType(asIScriptEngine& engine, std::string& outError) {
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
    return CheckRc(engine.RegisterObjectMethod("Vector", "Vector Normalize() const", asFUNCTION(VecNormalize),
                                               asCALL_CDECL_OBJFIRST),
                   "Vector::Normalize", outError);
}

int RegisterMathHelpers(asIScriptEngine& engine, std::string& outError) {
    static const float s_pi = kPi;
    int rc = CheckRc(engine.RegisterGlobalProperty("const float M_PI", const_cast<float*>(&s_pi)), "M_PI", outError);
    if (rc < 0)
        return rc;
    auto reg = [&](const char* decl, asSFuncPtr fn, const char* label) {
        rc = CheckRc(engine.RegisterGlobalFunction(decl, fn, asCALL_CDECL), label, outError);
        return rc >= 0;
    };
    if (!reg("void AngleVectors(const Vector &in, Vector &out, Vector &out, Vector &out)", asFUNCTION(MathAngleVectors),
             "AngleVectors") ||
        !reg("float DotProduct(const Vector &in, const Vector &in)", asFUNCTION(MathDotProduct), "DotProduct") ||
        !reg("float sqrt(float)", asFUNCTION(MathSqrt), "sqrt") ||
        !reg("float sin(float)", asFUNCTION(MathSin), "sin") || !reg("float cos(float)", asFUNCTION(MathCos), "cos") ||
        !reg("float fabs(float)", asFUNCTION(MathFabs), "fabs") ||
        !reg("float atan2(float, float)", asFUNCTION(MathAtan2), "atan2") ||
        !reg("float sqrtf(float)", asFUNCTION(MathSqrt), "sqrtf") ||
        !reg("float sinf(float)", asFUNCTION(MathSin), "sinf") ||
        !reg("float cosf(float)", asFUNCTION(MathCos), "cosf") ||
        !reg("float fabsf(float)", asFUNCTION(MathFabs), "fabsf") ||
        !reg("float atan2f(float, float)", asFUNCTION(MathAtan2), "atan2f") ||
        !reg("float floor(float)", asFUNCTION(MathFloor), "floor") ||
        !reg("float ceil(float)", asFUNCTION(MathCeil), "ceil") ||
        !reg("float clamp(float, float, float)", asFUNCTION(MathClamp), "clamp")) {
        return rc;
    }
    return asSUCCESS;
}

int RegisterVectorAndMath(asIScriptEngine& engine, std::string& outError) {
    const int rc = RegisterVectorType(engine, outError);
    if (rc < 0)
        return rc;
    return RegisterMathHelpers(engine, outError);
}

void FillVec3JitDescriptors(jit::Vec3IntrinsicConfig& outVec3, std::vector<jit::PodCtorEntry>& outPodCtors) {
    outVec3.typeName = "Vector";
    outVec3.sizeBytes = static_cast<std::uint32_t>(sizeof(Vec3Value));
    outVec3.xOffset = offsetof(Vec3Value, x);
    outVec3.yOffset = offsetof(Vec3Value, y);
    outVec3.zOffset = offsetof(Vec3Value, z);

    outPodCtors.push_back({"Vector", jit::PodCtorKind::ZeroInit, static_cast<std::uint32_t>(sizeof(Vec3Value)), 0});
    outPodCtors.push_back({"Vector", jit::PodCtorKind::Vec3XYZ, static_cast<std::uint32_t>(sizeof(Vec3Value)), 0});
}

void FillMathJitDescriptors(std::vector<jit::MathIntrinsicEntry>& outMath) {
    auto toPtr = [](auto fn) noexcept -> asPWORD { return static_cast<asPWORD>(reinterpret_cast<std::uintptr_t>(fn)); };
    using MK = jit::MathIntrinsicKind;
    outMath.push_back({"sqrt", toPtr(&MathSqrt), MK::SqrtClampZeroF32});
    outMath.push_back({"sqrtf", toPtr(&MathSqrt), MK::SqrtClampZeroF32});
    outMath.push_back({"fabs", toPtr(&MathFabs), MK::FabsF32});
    outMath.push_back({"fabsf", toPtr(&MathFabs), MK::FabsF32});
    outMath.push_back({"sin", toPtr(&MathSin), MK::SinF32});
    outMath.push_back({"sinf", toPtr(&MathSin), MK::SinF32});
    outMath.push_back({"cos", toPtr(&MathCos), MK::CosF32});
    outMath.push_back({"cosf", toPtr(&MathCos), MK::CosF32});
    outMath.push_back({"atan2", toPtr(&MathAtan2), MK::Atan2F32});
    outMath.push_back({"atan2f", toPtr(&MathAtan2), MK::Atan2F32});
    outMath.push_back({"floor", toPtr(&MathFloor), MK::FloorF32});
    outMath.push_back({"ceil", toPtr(&MathCeil), MK::CeilF32});
}

} // namespace hl::scripting
