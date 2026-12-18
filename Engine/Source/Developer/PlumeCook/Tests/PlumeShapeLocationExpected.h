#pragma once

#include "PlumeConeExpected.h"
#include "PlumeShapeExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeLibraryEnums.h>

// Shape Location 모듈 golden 기대값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f2 나눔과 host 모델"). 함수 기대값(PlumeShapeExpected·
// PlumeConeExpected)을 UE 그래프 연산 차례로 묶는다 — sin·cos·acos는 probe bit, seed 난수는 기준
// 구현, 나머지는 VM 규칙(7.12절). 공통 변환은 Scale·Offset·Rotation None, Scale / Rotate / Offset,
// Default, Apply로 고정한다(변환 값은 f4).
namespace rocks::plume_cook_test {

inline constexpr StringView SlModuleCallName = "ShapeLocation";

// UE ENiagara_LocationShapes·ENiagaraSphereDistributionMode·ENiagara_ScaleMode·ENiagara_OffsetMode·
// ENiagara_RotationMode 값이다.
inline constexpr int32 SlShapeSphere = 0;
inline constexpr int32 SlSphereRandom = 0;
inline constexpr int32 SlSphereDirect = 1;
inline constexpr int32 SlSphereUniform = 2;
inline constexpr int32 SlScaleNone = 1;
inline constexpr int32 SlOffsetNone = 1;
inline constexpr int32 SlRotationNone = 5;

// 그래프 리터럴이다: 반지름 하한 1e−5, 황금비 1.618033, Direct V 경계 1.
inline constexpr float SlRadiusFloor = 0.00001f;
inline constexpr float SlGoldenRatio = 1.618033f;
inline constexpr float SlTwo = 2.0f;

// 시험 엔진 값이다: Engine.ExecutionCount(Uniform Count binding — 행 수와 같아 Uniform 기본 경우가
// 두 극점과 적도를 지난다)와 Emitter.RandomSeed(Override 거짓 seed G).
inline constexpr int32 SlExecutionCount = static_cast<int32>(BenchRows);
inline constexpr int32 SlEmitterSeed = 0x2A7;

// Sphere 경우의 모듈 입력이다(UE 기본값 — 다르면 별칭 이름 ShapeLocation.<입력>으로 쓴다).
struct SlSphereCase {
    int32 distribution = SlSphereRandom;
    // 반구 각 static(Cone Sphere 교차 002의 Angle Input으로 이름 바꿔 전파 — PUD113).
    int32 hemisphereAngleType = ConeNormalized;
    // Fixed Random Seed는 거짓 고정이다(입자 seed — 06.12.15절 r(X)).
    bool overrideSeed = false;
    int32 randomSeed = 0;
    float sphereRadius = 100.0f;
    // 거짓이면 Uniform Count는 binding(Engine.ExecutionCount)이다.
    bool overrideCount = false;
    int32 uniformCount = 0;
    float uniformDistribution = 1.0f;
    float endpointOffset = 0.0f;
    float spiralAmount = 1.0f;
    // 거짓이면 Uniform Particle Index는 Custom 기본값(Engine.ExecIndex)이다.
    bool overrideIndex = false;
    int32 particleIndex = 0;
    float uPosition = 0.0f;
    float vPosition = 0.5f;
    float radiusPosition = 1.0f;
    float hemisphere[2] = {1.0f, 1.0f};
    float surfaceDistribution = 0.0f;
    // 앞 모듈이 쓴 Particles.Position(Shape Origin 기본값 — 생성 단계 StackContext.Position)이다.
    VmVec3 origin{{12.5f, -40.0f, 7.25f}};
};

struct SlExpected {
    VmVec3 vector;
    VmVec3 position;
    VmVec3 normal;
    VmVec3 tangent;
    VmVec3 bitangent;
};

// fmod: |b| > ε이면 a − b × trunc(a ÷ b), 아니면 0(VM Fmod).
inline float SlFmod(float a, float b) noexcept {
    if (!(VmGuardEpsilon < ShapeAbs(b))) {
        return 0.0f;
    }

    const float quotient = static_cast<float>(static_cast<int64>(a / b));
    return a - b * quotient;
}

// sqrt: a > ε이면 √a, 아니면 0(VM Sqrt).
inline float SlSqrt(float value) noexcept {
    return VmGuardEpsilon < value ? platform::PlatformMath::Sqrt(value) : 0.0f;
}

inline VmVec3 SlScale(const VmVec3& value, float scalar) noexcept {
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.v[axis] = value.v[axis] * scalar;
    }

    return out;
}

// Sphere 법선·접선(MapSet_0): N = normalize(V), T = cross(cross(N, S), N), S = dot(|N|, Z) = 1 ?
// X : Z.
inline void SlSphereFrame(const VmVec3& vector, VmVec3& normal, VmVec3& tangent) noexcept {
    normal = VmNormalize(vector);
    VmVec3 magnitude;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        magnitude.v[axis] = ShapeAbs(normal.v[axis]);
    }

    const float along = VmDot(magnitude.v, ShapeAxisZ.v, VmVector3);
    const VmVec3& side = along == 1.0f ? ShapeAxisX : ShapeAxisZ;
    tangent = VmCross(VmCross(normal, side), normal);
}

// Sphere 벡터(MapSet_1·_2·_4)다. row는 행(Engine.ExecIndex — 입자 seed)이다.
inline VmVec3 SlSphereVectorOf(const SlSphereCase& test, usize row,
                               FunctionProbes& probes) noexcept {
    const float radius = VmMax(ShapeAbs(test.sphereRadius), SlRadiusFloor);
    if (test.distribution == SlSphereUniform) {
        const int32 index = test.overrideIndex ? test.particleIndex : static_cast<int32>(row);
        const int32 count = test.overrideCount ? test.uniformCount : SlExecutionCount;
        const float shifted = static_cast<float>(index) + test.endpointOffset;
        const float spread = VmClamp(test.uniformDistribution, 0.0f, 1.0f) * SlTwo;
        const float numerator = shifted * spread;
        const float ends = test.endpointOffset * SlTwo + 1.0f;
        const float denominator = static_cast<float>(count) - ends;
        const float azimuth = probes.ArcCosineRadians(1.0f - VmDiv(numerator, denominator));
        const float turns = static_cast<float>(index) * VmTwoPi;
        const float polar = VmDiv(test.spiralAmount * turns, SlGoldenRatio);
        ShapeSphericalCase spherical;
        spherical.azimuth = azimuth;
        spherical.polar = polar;
        spherical.radians = true;
        spherical.polarForm = true;
        return SlScale(ShapeSphericalOf(spherical, probes), radius);
    }

    if (test.distribution == SlSphereDirect) {
        // V는 |V| ≥ 1이고 정수면 1, 아니면 fmod(|V|, 1)이고 cos θ = 2V − 1이다.
        const float magnitude = ShapeAbs(test.vPosition);
        const float fraction = SlFmod(magnitude, 1.0f);
        const float picked = magnitude >= 1.0f && fraction == 0.0f ? 1.0f : fraction;
        const float cosTheta = picked * SlTwo - 1.0f;
        const float sinTheta = SlSqrt(1.0f - cosTheta * cosTheta);
        const VmVec3 direction{{probes.CosinePeriodOne(test.uPosition) * sinTheta,
                                probes.SinePeriodOne(test.uPosition) * sinTheta, cosTheta}};
        return SlScale(SlScale(direction, test.radiusPosition), radius);
    }

    ConeCase cone;
    cone.angle = test.hemisphere[1];
    cone.scale = radius;
    cone.distribution = test.surfaceDistribution;
    cone.radial = test.hemisphere[0];
    cone.axis = ConeUnitZ;
    cone.inner = 0.0f;
    cone.angleInput = test.hemisphereAngleType;
    cone.rotation = false;
    cone.endcaps = false;
    cone.random = true;
    const int32 seed = test.overrideSeed ? test.randomSeed : SlEmitterSeed;
    cone.seed = seed;
    cone.fixedSeed = false;
    cone.perParticle = true;
    cone.particle = static_cast<int32>(row);
    cone.callIdBase =
        RandomCallId(plume_compiler_test::SystemEmitterA, PlumeScriptRole::ParticleSpawn, 0);
    cone.group = seed;
    return ConeExpectedOf(cone, 0, probes).vector;
}

// 공통 사슬(Offset 0 → Rotation None → 더하기 0 → Shape Origin + V → Apply)과 MapSet_50(종법선 =
// cross(N, T))이다.
inline SlExpected SlCommonOf(const VmVec3& vector, const VmVec3& normal, const VmVec3& tangent,
                             const VmVec3& origin) noexcept {
    SlExpected out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.vector.v[axis] = vector.v[axis] + 0.0f;
    }

    out.position = VmAdd(origin, out.vector);
    out.normal = normal;
    out.tangent = tangent;
    out.bitangent = VmCross(normal, tangent);
    return out;
}

inline SlExpected SlSphereOf(const SlSphereCase& test, usize row, FunctionProbes& probes) noexcept {
    const VmVec3 vector = SlSphereVectorOf(test, row, probes);
    VmVec3 normal;
    VmVec3 tangent;
    SlSphereFrame(vector, normal, tangent);
    return SlCommonOf(vector, normal, tangent, test.origin);
}

// Shape Location 호출 노드다(static 핀 서른셋 — 값을 저장하지 않은 핀은 UE
// StaticSwitchDefaultValue).
inline Guid SlModuleCall(BenchFunctionEmitter& function) noexcept {
    return function.Call(
        SlModuleCallName, PlumeEngineScriptShapeLocationId,
        {{"Source", "parameterMap"},
         {"Cone Angle Type", PlumeAngleInputTypeName, true},
         {"Rotation Angle Type", PlumeAngleInputTypeName, true},
         {"Offset Mode", PlumeOffsetModeTypeName, true},
         {"Rotation Mode", PlumeRotationModeTypeName, true},
         {"Flatten Endcaps", "bool", true},
         {"Cone Mode", PlumeConeModeTypeName, true},
         {"Transform Order", PlumeTransformOrderTypeName, true},
         {"Hemisphere Angle Type", PlumeAngleInputTypeName, true},
         {"Torus Mode", PlumeShapeTorusModeTypeName, true},
         {"Ring / Disc Distribution Mode", PlumeSphereDistributionModeTypeName, true},
         {"Box / Plane Mode", PlumeBoxPlaneModeTypeName, true},
         {"Transform Method", PlumeTransformTypeTypeName, true},
         {"Ring / Disc Mode", PlumeRingDiscModeTypeName, true},
         {"Apply To Particle Position", PlumeAttributeSamplingApplyOutputTypeName, true},
         {"Hemicircle X", "bool", true},
         {"Hemicircle Y", "bool", true},
         {"Hemicircle Internal Cap", "bool", true},
         {"Cylinder Distribution", PlumeCylinderModeTypeName, true},
         {"Additional Quaternion Rotation", "bool", true},
         {"MaskSpawnGroup", "bool", true},
         {"Evaluation Type", PlumeRandomnessEvaluationTypeName, true},
         {"Fixed Random Seed", "bool", true},
         {"Override Seed", "bool", true},
         {"Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Use Endcaps In Surface Only Mode", "bool", true},
         {"Enable Torus Knot Radius", "bool", true},
         {"Torus Distribution Mode", PlumeTorusDistributionModeTypeName, true},
         {"Surface Only", "bool", true},
         {"Shape Primitive", PlumeLocationShapesTypeName, true},
         {"Enable Lathe Profile", "bool", true},
         {"Sphere Distribution", PlumeSphereDistributionModeTypeName, true},
         {"UseOwnerScale", "bool", true},
         {"Scale Mode", PlumeScaleModeTypeName, true}},
        {{"Dest", "parameterMap"}});
}

// f2 공통 static(변환 None·Apply·MaskSpawnGroup 거짓)을 저장한다.
inline void SlFixedTransform(BenchFunctionEmitter& function, Guid call) noexcept {
    function.SetInt(call, "Scale Mode", SlScaleNone);
    function.SetInt(call, "Offset Mode", SlOffsetNone);
    function.SetInt(call, "Rotation Mode", SlRotationNone);
    function.SetInt(call, "Transform Order", 0);
    function.SetInt(call, "Transform Method", 0);
    function.SetInt(call, "Apply To Particle Position", 0);
    function.SetBool(call, "MaskSpawnGroup", false);
}

} // namespace rocks::plume_cook_test
