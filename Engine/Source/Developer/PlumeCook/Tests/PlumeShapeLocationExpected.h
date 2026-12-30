#pragma once

#include "PlumeConeExpected.h"
#include "PlumeShapeExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeCurveLut.h>
#include <Plume/PlumeCurveLutBake.h>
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
inline constexpr usize SlVector2Lanes = 2;

// 시험 엔진 값이다: Engine.ExecutionCount(Uniform Count binding — 행 수와 같아 Uniform 기본 경우가
// 두 극점과 적도를 지난다)와 Emitter.RandomSeed(Override 거짓 seed G).
inline constexpr int32 SlExecutionCount = static_cast<int32>(BenchRows);
// G는 Box 함수 기대값(BoxRandom)의 묶음 seed와 같아야 한다.
inline constexpr int32 SlEmitterSeed = BoxEmitterSeed;
// 앞 모듈이 쓴 Particles.Position(Shape Origin 기본값 — 생성 단계 StackContext.Position)이다.
inline constexpr VmVec3 SlDefaultOrigin{{12.5f, -40.0f, 7.25f}};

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
    VmVec3 origin = SlDefaultOrigin;
};

struct SlExpected {
    VmVec3 vector;
    VmVec3 position;
    // Particles.Position이다(Apply면 ShapePosition, Output이거나 MaskSpawnGroup이 다른 그룹이면 앞
    // 값 — f4).
    VmVec3 particle;
    VmVec3 normal;
    VmVec3 tangent;
    VmVec3 bitangent;
    // Output.ShapeLocation.IsEndcapTop·IsEndcapBottom이다(Cylinder 겉면 뚜껑 — 다른 모양은 거짓).
    bool endcapTop = false;
    bool endcapBottom = false;
};

// 모양 값이다: 모양 값을 Shape*로 옮기는 MapSet(Sphere _17·Cylinder _32·Box/Plane _53·Torus _47·
// Ring/Disc _45·Cone _15)이 쓴 벡터·법선·접선과 Cylinder 뚜껑 출력. 공통 변환과 모양별 마지막
// MapSet이 이 값에서 시작한다.
struct SlRaw {
    VmVec3 vector;
    VmVec3 normal;
    VmVec3 tangent;
    bool endcapTop = false;
    bool endcapBottom = false;
};

// fmod: |b| > ε이면 a − b × trunc(a ÷ b), 아니면 0(VM Fmod).
inline float SlFmod(float a, float b) noexcept {
    if (!(VmGuardEpsilon < ShapeAbs(b))) {
        return 0.0f;
    }

    const float quotient = static_cast<float>(static_cast<int64>(a / b));
    return a - b * quotient;
}

// Direct V Position 경계다(Sphere·Cylinder 같은 식): |V| ≥ 1이고 정수면 1, 아니면 fmod(|V|, 1).
inline float SlDirectV(float v) noexcept {
    const float magnitude = ShapeAbs(v);
    const float fraction = SlFmod(magnitude, 1.0f);
    return magnitude >= 1.0f && fraction == 0.0f ? 1.0f : fraction;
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

// 모듈 seed 난수의 seed 셋 기준이다(Fixed 거짓 — 06.12.20-UpdateForceModules.ko.md "seed 경로"):
// s1 = particle(Particles.UniqueID), s2 = callIdBase + 읽기 차례 n, s3 = group, 호출 번호 =
// counterBase + 모듈 안 차례. counterBase는 같은 단계 앞 모듈이 쓴 seed 난수 호출 수다(n도 같이
// 늘어난다 — seed 난수 호출은 모두 CallID를 읽는다).
struct SlSeedBase {
    int32 particle = 0;
    int32 callIdBase = 0;
    int32 group = 0;
    int32 counterBase = 0;
};

// 생성 단계 단독 호출의 seed 셋 기준이다: s1 = 행(첫 생성 UniqueID), CallID 기준은 입자 생성,
// s3 = Override ? Seed : G.
inline SlSeedBase SlSpawnSeedBase(bool overrideSeed, int32 seed, usize row) noexcept {
    SlSeedBase base;
    base.particle = static_cast<int32>(row);
    base.callIdBase =
        RandomCallId(plume_compiler_test::SystemEmitterA, PlumeScriptRole::ParticleSpawn, 0);
    base.group = overrideSeed ? seed : SlEmitterSeed;
    return base;
}

// Sphere 벡터(MapSet_1·_2·_4)다. row는 행(Engine.ExecIndex — Uniform 입자 번호 기본값)이고,
// seeds는 무작위 분포의 seed 셋 기준이다.
inline VmVec3 SlSphereVectorOf(const SlSphereCase& test, usize row, const SlSeedBase& seeds,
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
        // cos θ = 2V′ − 1(V′는 SlDirectV).
        const float cosTheta = SlDirectV(test.vPosition) * SlTwo - 1.0f;
        const float sinTheta = VmSqrt(1.0f - cosTheta * cosTheta);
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
    cone.seed = seeds.group;
    cone.fixedSeed = false;
    cone.perParticle = true;
    cone.particle = seeds.particle;
    cone.callIdBase = seeds.callIdBase;
    cone.group = seeds.group;
    return ConeExpectedOf(cone, seeds.counterBase, probes).vector;
}

// 공통 사슬(Offset 0 → Rotation None → 더하기 0 → Shape Origin + V → Apply)과
// Sphere·Cylinder·Cone의 마지막 MapSet_50(종법선 = cross(N, T))이다. 마지막 MapSet은 모양마다
// 다르다(StaticSwitch_35 — Box/Plane _54는 SlBoxPlaneCommonOf, Torus _46은 cross(N, T), Ring/Disc
// _39는 cross(T, N)).
inline SlExpected SlCommonOf(const VmVec3& vector, const VmVec3& normal, const VmVec3& tangent,
                             const VmVec3& origin) noexcept {
    SlExpected out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.vector.v[axis] = vector.v[axis] + 0.0f;
    }

    out.position = VmAdd(origin, out.vector);
    out.particle = out.position;
    out.normal = normal;
    out.tangent = tangent;
    out.bitangent = VmCross(normal, tangent);
    return out;
}

inline SlRaw SlSphereRawOf(const SlSphereCase& test, usize row, const SlSeedBase& seeds,
                           FunctionProbes& probes) noexcept {
    SlRaw raw;
    raw.vector = SlSphereVectorOf(test, row, seeds, probes);
    SlSphereFrame(raw.vector, raw.normal, raw.tangent);
    return raw;
}

inline SlRaw SlSphereRawOf(const SlSphereCase& test, usize row, FunctionProbes& probes) noexcept {
    return SlSphereRawOf(test, row, SlSpawnSeedBase(test.overrideSeed, test.randomSeed, row),
                         probes);
}

// Sphere 모듈 출력이다(seed 셋 기준 seeds — 사슬·갱신 단계 경우).
inline SlExpected SlSphereOf(const SlSphereCase& test, usize row, const SlSeedBase& seeds,
                             FunctionProbes& probes) noexcept {
    const SlRaw raw = SlSphereRawOf(test, row, seeds, probes);
    return SlCommonOf(raw.vector, raw.normal, raw.tangent, test.origin);
}

inline SlExpected SlSphereOf(const SlSphereCase& test, usize row, FunctionProbes& probes) noexcept {
    return SlSphereOf(test, row, SlSpawnSeedBase(test.overrideSeed, test.randomSeed, row), probes);
}

// 모듈 안 seed 난수의 입자 seed 셋이다(Fixed 거짓·Spawn Only — 06.12.15절 r(X)): s1 = 행(첫 생성
// UniqueID), s2 = Translator.CallID(읽기 차례 n = 호출 번호 − 1 — 모듈의 seed 난수 호출은 모두
// CallID를 읽는다), s3 = Override ? Seed : G.
inline RandomSeeds SlParticleSeeds(bool overrideSeed, int32 seed, usize row,
                                   int32 counter) noexcept {
    RandomSeeds seeds;
    seeds.s1 = static_cast<int32>(row);
    seeds.s2 = RandomCallId(plume_compiler_test::SystemEmitterA, PlumeScriptRole::ParticleSpawn,
                            static_cast<uint32>(counter - 1));
    seeds.s3 = overrideSeed ? seed : SlEmitterSeed;
    seeds.counter = counter;
    return seeds;
}

// Fixed Random Seed까지 보는 seed 셋이다: 참이면 s1 = Override ? Seed : G, s2 = s3 = 0(호출
// 번호만 다르다 — 행이 모두 같다), 거짓이면 SlParticleSeeds.
inline RandomSeeds SlSeeds(bool fixedSeed, bool overrideSeed, int32 seed, usize row,
                           int32 counter) noexcept {
    if (!fixedSeed) {
        return SlParticleSeeds(overrideSeed, seed, row, counter);
    }

    RandomSeeds seeds;
    seeds.s1 = overrideSeed ? seed : SlEmitterSeed;
    seeds.counter = counter;
    return seeds;
}

// ---- Box / Plane ----

inline constexpr int32 SlShapeBoxPlane = 2;
// PlumeBoxPlaneMode·PlumeExpansionMode 값이다.
inline constexpr int32 SlBoxMode = 0;
inline constexpr int32 SlPlaneMode = 1;
inline constexpr int32 SlExpansionInside = 0;
inline constexpr int32 SlExpansionCentered = 1;
inline constexpr int32 SlExpansionOutside = 2;
inline constexpr float SlHalf = 0.5f;
// Plane Calculate Random Range의 seed 호출 번호다(모듈 안 첫 seed 난수 — Translator.CallID 0).
inline constexpr int32 SlPlaneCounter = 1;

// Box/Plane 경우의 모듈 입력이다(변환된 그래프 기본값 — 6.12.19절 변수 테이블).
struct SlBoxCase {
    int32 mode = SlBoxMode;
    bool surfaceOnly = false;
    bool overrideSeed = false;
    int32 randomSeed = 0;
    VmVec3 boxSize{{100.0f, 100.0f, 100.0f}};
    VmVec3 boxMidpoint{{0.5f, 0.5f, 0.5f}};
    float bandThickness = 0.0f;
    int32 expansionMode = SlExpansionInside;
    // 생성 그래프는 이 입력의 If 결과를 쓰지 않는다(값 차이 없음 — 시험이 단언한다). UE 기본값 참.
    bool normalizeBand = true;
    // 모듈 static Evaluation Type(이 모양 호출엔 전파되지 않는다 — 핀 저장 값 0, 시험이 단언한다).
    int32 evaluationType = 0;
    float planeSize[2] = {100.0f, 100.0f};
    float planeMidpoint[2] = {0.5f, 0.5f};
    VmVec3 origin = SlDefaultOrigin;
};

// Box 함수에 넘기는 크기와 두께다: Size = Madd(Band, Expansion Mode, Box Size), Thickness =
// Clamp(Band, 0, max(Size) × 0.5).
inline BoxCase SlBoxFunctionCase(const SlBoxCase& test) noexcept {
    BoxCase box;
    const float expansion = static_cast<float>(test.expansionMode);
    for (usize axis = 0; axis < VmVector3; ++axis) {
        box.size.v[axis] = ShapeMadd(test.bandThickness, expansion, test.boxSize.v[axis]);
    }

    const float largest = VmMax(VmMax(box.size.v[0], box.size.v[1]), box.size.v[2]);
    box.thickness = VmClamp(test.bandThickness, 0.0f, largest * SlHalf);
    box.seed = test.randomSeed;
    box.midpoint = test.boxMidpoint;
    box.surface = test.surfaceOnly;
    box.fixedSeed = false;
    box.everyFrame = false;
    box.overrideSeed = test.overrideSeed;
    return box;
}

// Plane: (Madd(Size, −Midpoint, r), 0), r = Calculate Random Range(0, Size) — 입자 seed 셋(s1 = 행,
// s2 = Translator.CallID 0, s3 = Override ? Seed : G). 법선 Z, 접선 X.
inline void SlPlaneOf(const SlBoxCase& test, usize row, VmVec3& vector, VmVec3& normal,
                      VmVec3& tangent) noexcept {
    const RandomSeeds seeds =
        SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlPlaneCounter);
    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, SlVector2Lanes, lanes);
    for (usize axis = 0; axis < SlVector2Lanes; ++axis) {
        const float range = test.planeSize[axis] - 0.0f;
        const float random = 0.0f + lanes[axis] * range;
        vector.v[axis] = ShapeMadd(test.planeSize[axis], -test.planeMidpoint[axis], random);
    }

    vector.v[2] = 0.0f;
    normal = ShapeAxisZ;
    tangent = ShapeAxisX;
}

// Box/Plane의 마지막 MapSet_54다: 접선 = cross(T, N)(Op_151 — A 접선, B 법선), 종법선 = 모양 접선
// T. −cross(N, T)는 0 성분 부호가 달라 쓰지 않는다.
inline SlExpected SlBoxPlaneCommonOf(const VmVec3& vector, const VmVec3& normal,
                                     const VmVec3& tangent, const VmVec3& origin) noexcept {
    SlExpected out = SlCommonOf(vector, normal, tangent, origin);
    out.tangent = VmCross(tangent, normal);
    out.bitangent = tangent;
    return out;
}

inline SlRaw SlBoxRawOf(const SlBoxCase& test, usize row) noexcept {
    SlRaw raw;
    if (test.mode == SlPlaneMode) {
        SlPlaneOf(test, row, raw.vector, raw.normal, raw.tangent);
        return raw;
    }

    const BoxExpected box = BoxExpectedOf(SlBoxFunctionCase(test), 0, row);
    raw.vector = box.output;
    raw.normal = box.normal;
    raw.tangent = box.tangent;
    return raw;
}

inline SlExpected SlBoxOf(const SlBoxCase& test, usize row) noexcept {
    const SlRaw raw = SlBoxRawOf(test, row);
    return SlBoxPlaneCommonOf(raw.vector, raw.normal, raw.tangent, test.origin);
}

// ---- Cylinder ----

inline constexpr int32 SlShapeCylinder = 1;
// PlumeCylinderMode 값이다.
inline constexpr int32 SlCylinderRandom = 0;
inline constexpr int32 SlCylinderDirect = 1;
// MapSet_36 seed 난수 넷의 호출 번호다(맵 쓰기 차례 — vec3 Range, Float(0, 1), Bool, Float(0, 2)).
inline constexpr int32 SlCylinderVectorCounter = 1;
inline constexpr int32 SlCylinderFloatCounter = 2;
inline constexpr int32 SlCylinderBoolCounter = 3;
inline constexpr int32 SlCylinderEndcapCounter = 4;
inline constexpr float SlEndcapRandomMax = 2.0f;
// 반원이면 넓이에 곱하는 값이다.
inline constexpr float SlHemicircleFactor = 0.5f;
// Direction And Length Safe 문턱 1e−5의 bit다(UE 핀 값 0.000010).
inline constexpr uint32 SlSafeThresholdBits = 0x3727C5ACu;
// Lathe 미분 표본 간격 0.01의 bit(UE 핀 값 — Op Add B)와 미분 배율(Op Mul B 20)이다.
inline constexpr uint32 SlLatheDeltaBits = 0x3C23D70Au;
// Lathe Profile(CurvePort) LUT의 성분 수와 그 성분이다.
inline constexpr uint32 SlLatheComponents = 1;
inline constexpr uint32 SlLatheComponent = 0;
inline constexpr float SlLatheDerivativeScale = 20.0f;

// Cylinder 경우의 모듈 입력이다(변환된 그래프 기본값 — 6.12.19절 static·변수 테이블).
struct SlCylinderCase {
    int32 distribution = SlCylinderRandom;
    bool surfaceOnly = false;
    bool useEndcaps = true;
    bool hemicircleX = false;
    bool hemicircleY = false;
    bool internalCap = true;
    bool overrideSeed = false;
    int32 randomSeed = 0;
    float radius = 100.0f;
    float height = 100.0f;
    float heightMidpoint = 0.5f;
    float bandThickness = 0.0f;
    // 0이면 쓰지 않아 binding(Emitter.Age — 시험 값 0)을 읽는다.
    float uPosition = 0.0f;
    float vPosition = 0.5f;
    // 모듈 static Evaluation Type(이 모양 호출엔 전파되지 않는다 — 핀 저장 값 0, 시험이 단언한다).
    int32 evaluationType = 0;
    VmVec3 origin = SlDefaultOrigin;
    // Enable Lathe Profile이면 Lathe Profile 기본값 LUT(성분 하나 — PU8e3b)다. null이면 끈다.
    const PlumeCurveLut* lathe = nullptr;
};

// 성분마다 a − b다(상수 벡터 빼기 — VM은 0을 빼도 연산한다).
inline VmVec3 SlSub(const VmVec3& a, const VmVec3& b) noexcept {
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.v[axis] = a.v[axis] - b.v[axis];
    }

    return out;
}

// 성분마다 a × b다.
inline VmVec3 SlMul(const VmVec3& a, const VmVec3& b) noexcept {
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.v[axis] = a.v[axis] * b.v[axis];
    }

    return out;
}

inline constexpr VmVec3 SlHalfZ{{0.0f, 0.0f, 0.5f}};
inline constexpr VmVec3 SlMaskZ{{0.0f, 0.0f, 1.0f}};
inline constexpr VmVec3 SlMaskXY{{1.0f, 1.0f, 0.0f}};

// Random 분포(MapSet_36·40·6/20·11/23·8·26·28)의 정규 원통 벡터(높이 중심점 빼기 전)·법선·접선·뚜껑
// 표지다.
inline void SlCylinderRandomOf(const SlCylinderCase& test, usize row, FunctionProbes& probes,
                               VmVec3& unit, VmVec3& normal, VmVec3& tangent,
                               SlExpected& out) noexcept {
    // MapSet_36: seed 난수 넷(맵 쓰기 차례).
    const RandomSeeds vectorSeeds =
        SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlCylinderVectorCounter);
    float lanes[RandomLanes] = {};
    RandomReference(vectorSeeds.s1, vectorSeeds.s2, vectorSeeds.s3, vectorSeeds.counter, VmVector3,
                    lanes);
    VmVec3 random01;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        random01.v[axis] = 0.0f + lanes[axis] * (1.0f - 0.0f);
    }

    const float float01 = RandomExpectedFloat(
        SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlCylinderFloatCounter), 0.0f,
        1.0f);
    const bool flag = RandomExpectedInteger(SlParticleSeeds(test.overrideSeed, test.randomSeed, row,
                                                            SlCylinderBoolCounter),
                                            0, 1) > 0;
    const float float02 = RandomExpectedFloat(
        SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlCylinderEndcapCounter), 0.0f,
        SlEndcapRandomMax);

    // MapSet_40: 옆면·뚜껑 넓이(Scale None — 배율 1)와 비율.
    const float radius = VmMax(test.radius, 0.0f);
    const float height = VmMax(test.height, 0.0f);
    const float scaledX = radius * 1.0f;
    const float scaledY = radius * 1.0f;
    const float scaledZ = height * 1.0f;
    const float hemiX = test.hemicircleX ? SlHemicircleFactor : 1.0f;
    const float hemiY = test.hemicircleY ? SlHemicircleFactor : 1.0f;
    const float hemi = hemiX * hemiY;
    const float lateral = VmPi * (scaledX + scaledY) * scaledZ * hemi;
    const float endcap = VmTwoPi * scaledX * scaledY * hemi;
    const bool lateralLarger = lateral >= endcap;

    // MapSet_20(겉면)·_6(부피): 뚜껑 고르기.
    bool isEndcap = false;
    bool isEndcapTop = false;
    if (test.surfaceOnly) {
        const bool picked =
            lateralLarger ? VmDiv(endcap, lateral) > float02 : VmDiv(lateral, endcap) < float02;
        isEndcap = test.useEndcaps && picked;
        isEndcapTop = test.useEndcaps && picked && flag;
    }

    // MapSet_11(부피)·_23(겉면): 극좌표와 높이.
    VmVec3 n;
    if (test.surfaceOnly) {
        const float polarRadius = test.useEndcaps && isEndcap ? VmSqrt(random01.v[0]) : 1.0f;
        const ShapePolarExpected polar = ShapePolarOf(random01.v[1], polarRadius, 1.0f, probes);
        float z = random01.v[2];
        if (test.useEndcaps && isEndcap) {
            z = isEndcapTop ? VmFloor(random01.v[2]) : VmCeil(random01.v[2]);
        }

        n = VmVec3{{polar.x, polar.y, z}};
    } else {
        const ShapePolarExpected polar =
            ShapePolarOf(random01.v[1], VmSqrt(random01.v[0]), 1.0f, probes);
        n = VmVec3{{polar.x, polar.y, random01.v[2]}};
    }

    // MapSet_8: 반원(겉면이고 내부 cap이면 음수 쪽을 뚜껑·내부 면으로 접는다).
    const bool negativeX = n.v[0] < 0.0f;
    const bool negativeY = n.v[1] < 0.0f;
    VmVec3 folded = n;
    if (test.surfaceOnly && test.internalCap) {
        const float endcapX = isEndcap ? ShapeAbs(n.v[0]) : 0.0f;
        folded.v[0] = test.hemicircleX ? (negativeX ? endcapX : n.v[0]) : n.v[0];
        const float sideY = test.hemicircleX ? (negativeX ? ShapeAbs(n.v[1]) : 0.0f) : 0.0f;
        const float endcapY = isEndcap ? ShapeAbs(n.v[1]) : sideY;
        folded.v[1] = test.hemicircleY ? (negativeY ? endcapY : n.v[1]) : n.v[1];
    } else {
        folded.v[0] = test.hemicircleX ? ShapeAbs(n.v[0]) : n.v[0];
        folded.v[1] = test.hemicircleY ? ShapeAbs(n.v[1]) : n.v[1];
    }

    // Lathe(반원 뒤·띠 두께 앞 MapSet — Enable Lathe Profile): s₁ = SampleCurve(Lathe Profile, z),
    // s₂ = SampleCurve(Lathe Profile, z + 0.01), 벡터 = (s₁, s₁, 1) × 벡터, 미분 = Surface Only ?
    // (0, 0, (s₁ − s₂) × 20) : 0이다.
    VmVec3 derivative{};
    if (test.lathe != nullptr) {
        const float z = folded.v[2];
        const float delta = platform::BitCast<float>(SlLatheDeltaBits);
        const float first =
            PlumeSampleCurveLut(*test.lathe, SlLatheComponents, SlLatheComponent, z);
        const float second =
            PlumeSampleCurveLut(*test.lathe, SlLatheComponents, SlLatheComponent, z + delta);
        folded = SlMul(VmVec3{{first, first, 1.0f}}, folded);
        if (test.surfaceOnly) {
            derivative = VmVec3{{0.0f, 0.0f, (first - second) * SlLatheDerivativeScale}};
        }
    }

    // MapSet_26: 겉면 띠 두께(가운데 축으로 1 − Remap(r, 0, 1, 0, saturate(Band))만큼 당김).
    unit = folded;
    if (test.surfaceOnly) {
        const float band = VmClamp(test.bandThickness, 0.0f, 1.0f);
        const float shrink = 1.0f - ShapeRemapOf(float01, 0.0f, 1.0f, 0.0f, band, true);
        const VmVec3 centered = SlSub(folded, SlHalfZ);
        for (usize axis = 0; axis < VmVector3; ++axis) {
            unit.v[axis] = centered.v[axis] * shrink + SlHalfZ.v[axis];
        }
    }

    // MapSet_28: 법선·접선(Lathe면 옆면 법선에 미분을 더한다 — Enable Lathe Profile switch).
    const VmVec3 centered = SlSub(unit, SlHalfZ);
    const VmVec3 alongZ = SlMul(centered, SlMaskZ);
    const VmVec3 radial = SlMul(centered, SlMaskXY);
    const VmVec3 sideNormal = test.lathe != nullptr ? VmAdd(radial, derivative) : radial;
    const VmVec3 surfaceNormal = isEndcap ? alongZ : sideNormal;
    normal = VmNormalize(test.surfaceOnly ? surfaceNormal : centered);
    const VmVec3 side = VmNormalize(isEndcap ? radial : unit);
    tangent = VmCross(normal, VmCross(side, normal));
    out.endcapTop = isEndcapTop;
    out.endcapBottom = isEndcap && !isEndcapTop;
}

// Direct 분포(MapSet_41): (Polar(U, 1, 1), V′), 법선 = Safe(벡터 × (1, 1, 0)), 접선 = Safe((dX, dY,
// 0)) — Fallback Z, 문턱 1e−5.
inline void SlCylinderDirectOf(const SlCylinderCase& test, FunctionProbes& probes, VmVec3& unit,
                               VmVec3& normal, VmVec3& tangent) noexcept {
    const ShapePolarExpected polar = ShapePolarOf(test.uPosition, 1.0f, 1.0f, probes);
    unit = VmVec3{{polar.x, polar.y, SlDirectV(test.vPosition)}};
    const float threshold = platform::BitCast<float>(SlSafeThresholdBits);
    float length = 0.0f;
    bool below = false;
    probes.SafeDirection(SlMul(unit, SlMaskXY), ShapeAxisZ, threshold, normal, length, below);
    probes.SafeDirection(VmVec3{{polar.dx, polar.dy, 0.0f}}, ShapeAxisZ, threshold, tangent, length,
                         below);
}

// MapSet_14(높이 중심점 빼기)·_25((R, R, H) × 벡터)와 공통 사슬이다.
inline SlRaw SlCylinderRawOf(const SlCylinderCase& test, usize row,
                             FunctionProbes& probes) noexcept {
    SlExpected flags;
    VmVec3 unit;
    SlRaw raw;
    if (test.distribution == SlCylinderDirect) {
        SlCylinderDirectOf(test, probes, unit, raw.normal, raw.tangent);
    } else {
        SlCylinderRandomOf(test, row, probes, unit, raw.normal, raw.tangent, flags);
    }

    const VmVec3 shifted = SlSub(unit, VmVec3{{0.0f, 0.0f, test.heightMidpoint}});
    raw.vector = SlMul(VmVec3{{test.radius, test.radius, test.height}}, shifted);
    raw.endcapTop = flags.endcapTop;
    raw.endcapBottom = flags.endcapBottom;
    return raw;
}

inline SlExpected SlCylinderOf(const SlCylinderCase& test, usize row,
                               FunctionProbes& probes) noexcept {
    const SlRaw raw = SlCylinderRawOf(test, row, probes);
    SlExpected common = SlCommonOf(raw.vector, raw.normal, raw.tangent, test.origin);
    common.endcapTop = raw.endcapTop;
    common.endcapBottom = raw.endcapBottom;
    return common;
}

// ---- Cone ----

inline constexpr int32 SlShapeCone = 5;
// PlumeConeMode 값이다.
inline constexpr int32 SlSphericalCone = 0;
inline constexpr int32 SlSphericalWedge = 1;
// Wedge 각 Clamp 범위와 나누는 값(도 → 주기 1의 반 — 360 × 2)이다(UE 핀 값).
inline constexpr float SlWedgeMinAngle = 0.0001f;
inline constexpr float SlWedgeMaxAngle = 360.0f;
inline constexpr float SlWedgeDivisor = 720.0f;
// Wedge seed 난수 셋의 호출 번호다(방위각·극각·표면 분포 — 핀 차례).
inline constexpr int32 SlWedgeAzimuthCounter = 1;
inline constexpr int32 SlWedgePolarCounter = 2;
inline constexpr int32 SlWedgeDistributionCounter = 3;

// Cone 경우의 모듈 입력이다(변환된 그래프 기본값 — 6.12.19절 static·변수 테이블).
struct SlConeCase {
    int32 mode = SlSphericalCone;
    // Cone Angle Type(Cone Sphere 교차 004의 Angle Input으로 이름 바꿔 전파).
    int32 angleType = ConeDegrees;
    // Flatten Endcaps(Enable Flattened Endcaps로 이름 바꿔 전파).
    bool flattenEndcaps = false;
    bool overrideSeed = false;
    int32 randomSeed = 0;
    float coneAngle = 30.0f;
    float coneLength = 50.0f;
    float surfaceDistribution = 0.0f;
    float radialAngle = 360.0f;
    float innerAngle = 0.0f;
    float wedgeHorizontal = 45.0f;
    float wedgeVertical = 45.0f;
    // 모듈 static Evaluation Type(이 모양 호출엔 전파되지 않는다 — 핀 저장 값 0, 시험이 단언한다).
    int32 evaluationType = 0;
    VmVec3 origin = SlDefaultOrigin;
};

// (x, y, z) → (z, y, x)다(MapSet_59 Convert — 축 X 원뿔을 Z 축 결과로 옮김).
inline VmVec3 SlSwapXZ(const VmVec3& value) noexcept {
    return VmVec3{{value.v[2], value.v[1], value.v[0]}};
}

// Spherical Cone(MapSet_59): Cone Sphere 교차 004(축 X, 회전 켬, Random 켬)를 (z, y, x)로 옮긴다.
inline void SlSphericalConeOf(const SlConeCase& test, usize row, FunctionProbes& probes,
                              VmVec3& vector, VmVec3& normal, VmVec3& tangent) noexcept {
    ConeCase cone;
    cone.angle = test.coneAngle;
    cone.scale = test.coneLength;
    cone.distribution = test.surfaceDistribution;
    cone.radial = test.radialAngle;
    cone.axis = ConeUnitX;
    cone.inner = test.innerAngle;
    cone.angleInput = test.angleType;
    cone.rotation = true;
    cone.endcaps = test.flattenEndcaps;
    cone.random = true;
    const int32 seed = test.overrideSeed ? test.randomSeed : SlEmitterSeed;
    cone.seed = seed;
    cone.fixedSeed = false;
    cone.perParticle = true;
    cone.particle = static_cast<int32>(row);
    cone.callIdBase =
        RandomCallId(plume_compiler_test::SystemEmitterA, PlumeScriptRole::ParticleSpawn, 0);
    cone.group = seed;
    const ConeExpected point = ConeExpectedOf(cone, 0, probes);
    vector = SlSwapXZ(point.vector);
    normal = SlSwapXZ(point.normal);
    tangent = SlSwapXZ(point.tangent);
}

// Wedge 각 하나의 범위 끝(Clamp(각, 0.0001, 360) ÷ 720)이다.
inline float SlWedgeHalf(float angle) noexcept {
    return VmDiv(VmClamp(angle, SlWedgeMinAngle, SlWedgeMaxAngle), SlWedgeDivisor);
}

// Spherical Wedge(MapSet_51): Spherical To Cartesian(방위각 r₁ ∈ ±h, 극각 r₂ ∈ ±v — 주기 1) × 길이
// × (분포 = 1 ? 분포 : √r₃), r₃ ∈ [분포, 1]. 법선 = normalize(V), 접선 = (N × X) × N.
inline void SlSphericalWedgeOf(const SlConeCase& test, usize row, FunctionProbes& probes,
                               VmVec3& vector, VmVec3& normal, VmVec3& tangent) noexcept {
    const float horizontal = SlWedgeHalf(test.wedgeHorizontal);
    const float vertical = SlWedgeHalf(test.wedgeVertical);
    ShapeSphericalCase spherical;
    spherical.azimuth = RandomExpectedFloat(
        SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlWedgeAzimuthCounter),
        -horizontal, horizontal);
    spherical.polar = RandomExpectedFloat(
        SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlWedgePolarCounter), -vertical,
        vertical);
    spherical.radians = false;
    spherical.polarForm = false;
    const VmVec3 direction = ShapeSphericalOf(spherical, probes);
    const float distribution = test.surfaceDistribution;
    const float random = RandomExpectedFloat(
        SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlWedgeDistributionCounter),
        distribution, 1.0f);
    const float radius = distribution == 1.0f ? distribution : VmSqrt(random);
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float scaled = direction.v[axis] * test.coneLength;
        vector.v[axis] = scaled * radius;
    }

    normal = VmNormalize(vector);
    tangent = VmCross(VmCross(normal, ShapeAxisX), normal);
}

inline SlRaw SlConeRawOf(const SlConeCase& test, usize row, FunctionProbes& probes) noexcept {
    SlRaw raw;
    if (test.mode == SlSphericalWedge) {
        SlSphericalWedgeOf(test, row, probes, raw.vector, raw.normal, raw.tangent);
    } else {
        SlSphericalConeOf(test, row, probes, raw.vector, raw.normal, raw.tangent);
    }

    return raw;
}

inline SlExpected SlConeOf(const SlConeCase& test, usize row, FunctionProbes& probes) noexcept {
    const SlRaw raw = SlConeRawOf(test, row, probes);
    return SlCommonOf(raw.vector, raw.normal, raw.tangent, test.origin);
}

// ---- Ring / Disc ----

inline constexpr int32 SlShapeRingDisc = 4;
// PlumeSphereDistributionMode(Ring / Disc Distribution Mode)·PlumeRingDiscMode 값이다.
inline constexpr int32 SlRingRandom = 0;
inline constexpr int32 SlRingDirect = 1;
inline constexpr int32 SlRingUniform = 2;
inline constexpr int32 SlRingCircle = 0;
inline constexpr int32 SlRingHexagon = 1;
// Ring seed 난수의 호출 번호다(반지름·U·Hexagon 구역 — 낮추는 차례).
inline constexpr int32 SlRingRadiusCounter = 1;
inline constexpr int32 SlRingUCounter = 2;
inline constexpr int32 SlRingSectorCounter = 3;
// 그래프 리터럴이다: Clamp 상한 999, Hexagon 구역 수 6·변 중심 x 0.86603·반 변 0.5, Uniform 각
// 배수 1.618034·NEI 하한 0.000001.
inline constexpr float SlClampMax = 999.0f;
inline constexpr float SlHexagonSectors = 6.0f;
inline constexpr float SlHexagonApothem = 0.86603f;
inline constexpr float SlHexagonHalfSide = 0.5f;
inline constexpr float SlRingGoldenRatio = 1.618034f;
inline constexpr float SlUniformRadiusFloor = 0.000001f;
// PlumeRandomnessEvaluation Every Frame 값이다.
inline constexpr int32 SlEveryFrame = 1;

// Ring/Disc 경우의 모듈 입력이다(변환된 그래프 기본값 — 6.12.19절).
struct SlRingCase {
    int32 mode = SlRingCircle;
    int32 distribution = SlRingRandom;
    bool overrideSeed = false;
    int32 randomSeed = 0;
    float ringRadius = 100.0f;
    float discCoverage = 0.0f;
    float uDistribution = 0.0f;
    float radiusPosition = 1.0f;
    // 0이면 쓰지 않아 binding(Emitter.Age — 시험 값 0)을 읽는다.
    float uPosition = 0.0f;
    // 거짓이면 Uniform Count는 binding(Engine.ExecutionCount)이다.
    bool overrideCount = false;
    int32 uniformCount = 0;
    // 거짓이면 Uniform Particle Index는 Custom 기본값(Engine.ExecIndex)이다.
    bool overrideIndex = false;
    int32 particleIndex = 0;
    float spiralAmount = 1.0f;
    float spiralFalloff = 1.0f;
    // 모듈 static Evaluation Type(Hexagon 구역 호출만 받는다 — 변환 원본 간선).
    int32 evaluationType = 0;
    VmVec3 origin = SlDefaultOrigin;
};

// Every Frame이면 s2 = Engine.System.TickCount(시험 값 BoxTickCount)다. Calculate Random Range는
// 사용 단계를 보지 않는다(06.12.15절).
inline RandomSeeds SlEvaluatedSeeds(bool overrideSeed, int32 seed, usize row, int32 counter,
                                    int32 evaluationType) noexcept {
    RandomSeeds seeds = SlParticleSeeds(overrideSeed, seed, row, counter);
    if (evaluationType == SlEveryFrame) {
        seeds.s2 = BoxTickCount;
    }

    return seeds;
}

// frac: a − floor(a)(VM Frac).
inline float SlFrac(float value) noexcept {
    return value - VmFloor(value);
}

// sign: 양수 1, 음수 −1, 그 밖 0(VM Sign).
inline float SlSign(float value) noexcept {
    if (0.0f < value) {
        return 1.0f;
    }

    return value < 0.0f ? -1.0f : 0.0f;
}

// Uniform(MapSet_48 — NEI 1.0 펼침): θ = float(인덱스) × 1.618034, 반지름 = pow(√max(n, 1e−6),
// Falloff), n = float(행) ÷ float(Uniform Count)(Includes One 거짓, max 보호 없음).
inline void SlRingUniformOf(const SlRingCase& test, usize row, FunctionProbes& probes,
                            VmVec3& vector, VmVec3& tangent) noexcept {
    const int32 index = test.overrideIndex ? test.particleIndex : static_cast<int32>(row);
    const int32 count = test.overrideCount ? test.uniformCount : SlExecutionCount;
    const float theta = static_cast<float>(index) * SlRingGoldenRatio;
    const float normalized = VmDiv(static_cast<float>(row), static_cast<float>(count));
    const float floored = VmMax(normalized, SlUniformRadiusFloor);
    const float radius = probes.Pow(VmSqrt(floored), test.spiralFalloff);
    const ShapePolarExpected polar = ShapePolarOf(theta, radius, test.spiralAmount, probes);
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float unit = axis == 0 ? polar.x : (axis == 1 ? polar.y : 0.0f);
        vector.v[axis] = test.ringRadius * unit;
    }

    tangent = VmNormalize(VmVec3{{polar.dx, polar.dy, 0.0f}});
}

// Hexagon(MapSet_49): a = u × 6, f = Madd(frac(a), 2, −1), p = r × (0.86603, 0) + (r × |f|) ×
// (sign(f) × (0, 0.5)), 구역 s(Random Float(0, 6) — 호출 3, Direct fmod(a, 6))로 RotateVector2D(p,
// floor(s) ÷ 6) × 반지름.
inline VmVec3 SlHexagonOf(const SlRingCase& test, usize row, float radius, float u,
                          FunctionProbes& probes) noexcept {
    const float scaled = u * SlHexagonSectors;
    const float folded = ShapeMadd(SlFrac(scaled), SlTwo, -1.0f);
    const float edge = radius * ShapeAbs(folded);
    const float sign = SlSign(folded);
    const float offset[SlVector2Lanes] = {sign * 0.0f, sign * SlHexagonHalfSide};
    const float corner[SlVector2Lanes] = {radius * SlHexagonApothem, radius * 0.0f};
    float point[SlVector2Lanes];
    for (usize lane = 0; lane < SlVector2Lanes; ++lane) {
        const float along = edge * offset[lane];
        point[lane] = corner[lane] + along;
    }

    float sector = SlFmod(scaled, SlHexagonSectors);
    if (test.distribution == SlRingRandom) {
        sector = RandomExpectedFloat(SlEvaluatedSeeds(test.overrideSeed, test.randomSeed, row,
                                                      SlRingSectorCounter, test.evaluationType),
                                     0.0f, SlHexagonSectors);
    }

    float rotated[SlVector2Lanes];
    ShapeRotate2DOf(point, VmDiv(VmFloor(sector), SlHexagonSectors), probes, rotated);
    return VmVec3{{test.ringRadius * rotated[0], test.ringRadius * rotated[1], 0.0f}};
}

// Ring/Disc 모양 벡터·접선이다(법선은 (0, 0, 1)). Random: r = √Float(Clamp(1 − Coverage, 0, 999),
// 1)(호출 1), u = Float(Clamp(U Distribution, 0, 1), 1)(호출 2). Direct: r·u = 입력.
// Circle(MapSet_3): Polar(u, r × 반지름, 1), Hexagon은 SlHexagonOf, 접선 = normalize(V).
inline void SlRingVectorOf(const SlRingCase& test, usize row, FunctionProbes& probes,
                           VmVec3& vector, VmVec3& tangent) noexcept {
    if (test.distribution == SlRingUniform) {
        SlRingUniformOf(test, row, probes, vector, tangent);
        return;
    }

    float radius = test.radiusPosition;
    float u = test.uPosition;
    if (test.distribution == SlRingRandom) {
        const float low = VmClamp(1.0f - test.discCoverage, 0.0f, SlClampMax);
        radius = VmSqrt(RandomExpectedFloat(
            SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlRingRadiusCounter), low,
            1.0f));
        u = RandomExpectedFloat(
            SlParticleSeeds(test.overrideSeed, test.randomSeed, row, SlRingUCounter),
            VmClamp(test.uDistribution, 0.0f, 1.0f), 1.0f);
    }

    if (test.mode == SlRingHexagon) {
        vector = SlHexagonOf(test, row, radius, u, probes);
    } else {
        const ShapePolarExpected polar = ShapePolarOf(u, radius * test.ringRadius, 1.0f, probes);
        vector = VmVec3{{polar.x, polar.y, 0.0f}};
    }

    tangent = VmNormalize(vector);
}

// 마지막 MapSet_39는 종법선 = cross(T, N)이다(다른 모양과 반대 차례).
inline SlRaw SlRingRawOf(const SlRingCase& test, usize row, FunctionProbes& probes) noexcept {
    SlRaw raw;
    SlRingVectorOf(test, row, probes, raw.vector, raw.tangent);
    raw.normal = ShapeAxisZ;
    return raw;
}

inline SlExpected SlRingOf(const SlRingCase& test, usize row, FunctionProbes& probes) noexcept {
    const SlRaw raw = SlRingRawOf(test, row, probes);
    SlExpected out = SlCommonOf(raw.vector, raw.normal, raw.tangent, test.origin);
    out.bitangent = VmCross(raw.tangent, raw.normal);
    return out;
}

// ---- Torus ----

inline constexpr int32 SlShapeTorus = 3;
// PlumeShapeTorusMode·PlumeTorusDistributionMode 값이다.
inline constexpr int32 SlTorusPlain = 0;
inline constexpr int32 SlTorusKnot = 1;
inline constexpr int32 SlTorusRandom = 0;
inline constexpr int32 SlTorusDirect = 1;
// Torus seed 난수의 호출 번호다(반지름·U·V — 핀 차례).
inline constexpr int32 SlTorusRadiusCounter = 1;
inline constexpr int32 SlTorusUCounter = 2;
inline constexpr int32 SlTorusVCounter = 3;

// Torus 경우의 모듈 입력이다(변환된 그래프 기본값 — 6.12.19절).
struct SlTorusCase {
    int32 mode = SlTorusPlain;
    int32 distribution = SlTorusRandom;
    bool knotRadius = false;
    bool overrideSeed = false;
    int32 randomSeed = 0;
    float handleRadius = 25.0f;
    float largeRadius = 100.0f;
    float surfaceDistribution = 0.0f;
    float uDistribution = 0.0f;
    float vDistribution = 0.0f;
    // 0이면 쓰지 않아 binding(Emitter.Age — 시험 값 0)을 읽는다.
    float uPosition = 0.0f;
    float vPosition = 0.5f;
    int32 helixLoops = 2;
    int32 ringLoops = 5;
    float tubeRadius = 10.0f;
    // 모듈 static Evaluation Type(Torus 호출엔 전파되지 않는다 — 시험이 단언한다).
    int32 evaluationType = 0;
    // 모듈 static Fixed Random Seed(Torus 난수 셋에 같은 이름으로 전파 — f4).
    bool fixedSeed = false;
    VmVec3 origin = SlDefaultOrigin;
};

// Torus: Random r·u·v = Float(Clamp(Surface Distribution, 0, 999), 1)·Float(Clamp(U Distribution,
// 0, 1), 1)·Float(Clamp(V Distribution, 0, 1), 1)(호출 1·2·3), Direct r = 1·U·V Position. Torus는
// Parametric Torus(√r × Handle, Large, u, v), Knot은 Parametric Torus Knot(r × Handle, Large, q, p,
// u)이고 Knot Radius면 관 둘레로 민다(MapSet_21). MapSet_47이 접선 칸에 Torus 종법선을 넣고 마지막
// MapSet_46은 종법선 = cross(N, 그 접선)이다.
inline SlRaw SlTorusRawOf(const SlTorusCase& test, usize row, FunctionProbes& probes) noexcept {
    float radius = 1.0f;
    float u = test.uPosition;
    float v = test.vPosition;
    if (test.distribution == SlTorusRandom) {
        radius = RandomExpectedFloat(
            SlSeeds(test.fixedSeed, test.overrideSeed, test.randomSeed, row, SlTorusRadiusCounter),
            VmClamp(test.surfaceDistribution, 0.0f, SlClampMax), 1.0f);
        u = RandomExpectedFloat(
            SlSeeds(test.fixedSeed, test.overrideSeed, test.randomSeed, row, SlTorusUCounter),
            VmClamp(test.uDistribution, 0.0f, 1.0f), 1.0f);
        v = RandomExpectedFloat(
            SlSeeds(test.fixedSeed, test.overrideSeed, test.randomSeed, row, SlTorusVCounter),
            VmClamp(test.vDistribution, 0.0f, 1.0f), 1.0f);
    }

    ShapeTorusExpected torus;
    if (test.mode == SlTorusPlain) {
        torus = ShapeTorusOf(VmSqrt(radius) * test.handleRadius, test.largeRadius, u, v, probes);
    } else {
        torus = ShapeTorusKnotOf(radius * test.handleRadius, test.largeRadius, test.helixLoops,
                                 test.ringLoops, u, probes);
        if (test.knotRadius) {
            // (x, y) = Polar(v, 관 반지름, 1), a = B × x, b = N × y, V′ = (V + a) + b, N′ =
            // normalize(a + b), B′ = cross(N′, T).
            const ShapePolarExpected polar = ShapePolarOf(v, test.tubeRadius, 1.0f, probes);
            const VmVec3 alongBitangent = SlScale(torus.bitangent, polar.x);
            const VmVec3 alongNormal = SlScale(torus.normal, polar.y);
            torus.vector = VmAdd(VmAdd(torus.vector, alongBitangent), alongNormal);
            torus.normal = VmNormalize(VmAdd(alongBitangent, alongNormal));
            torus.bitangent = VmCross(torus.normal, torus.tangent);
        }
    }

    // MapSet_47은 접선 칸에 Torus 종법선을 넣는다.
    SlRaw raw;
    raw.vector = torus.vector;
    raw.normal = torus.normal;
    raw.tangent = torus.bitangent;
    return raw;
}

inline SlExpected SlTorusOf(const SlTorusCase& test, usize row, FunctionProbes& probes) noexcept {
    const SlRaw raw = SlTorusRawOf(test, row, probes);
    return SlCommonOf(raw.vector, raw.normal, raw.tangent, test.origin);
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
