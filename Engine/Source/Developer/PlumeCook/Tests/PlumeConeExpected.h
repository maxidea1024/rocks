#pragma once

#include "PlumeFunctionBench.h"

#include <Platform/Memory.h>

// Calculate Random Point In Cone Sphere Intersection 기대값이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.16-AddVelocity.ko.md "PU4f2c2 함수 넷" 식, 그래프 차례 —
// sin·cos·acos·pow와 부품 함수는 probe bit, seed 난수는 기준 구현). 원뿔 시험과 Add Velocity 시험이
// 같이 쓴다.
namespace rocks::plume_cook_test {

// PlumeAngleInput 값이다.
inline constexpr int32 ConeDegrees = 0;
inline constexpr int32 ConeNormalized = 1;
inline constexpr int32 ConeRadians = 2;
inline constexpr int32 ConeAngleUnits = 3;
// 그래프 리터럴이다(반각 0.5, 세제곱근 지수 0.333333).
inline constexpr float ConeHalf = 0.5f;
inline constexpr float ConeCubeRootExponent = 0.333333f;
// Direction And Length Safe 문턱 1e−5의 bit다(Find Quat Between 1.0 앞 — PUD99).
inline constexpr uint32 ConeThresholdBits = 0x3727C5ACu;
inline constexpr VmVec3 ConeUnitX{{1.0f, 0.0f, 0.0f}};
inline constexpr VmVec3 ConeUnitY{{0.0f, 1.0f, 0.0f}};
inline constexpr VmVec3 ConeUnitZ{{0.0f, 0.0f, 1.0f}};
// seed 난수 호출 번호다(번역은 출력부터 입력 핀 차례로 낮춘다 — Cone Vector ← Point = Radius ×
// Direction이라 반지름 호출이 먼저, 그다음 θ의 cos 호출, φ 호출).
// 호출 번호는 스크립트 전체 수열이라(PUD60) 한 시스템의 앞 경우가 Enable Random Position 참이면
// 그 경우의 호출 셋만큼 밀린다(거짓이면 static 분기라 호출이 없다).
inline constexpr int32 ConeCounterRadius = 1;
inline constexpr int32 ConeCounterCos = 2;
inline constexpr int32 ConeCounterPhi = 3;
inline constexpr int32 ConeRandomCalls = 3;

// 함수 호출 한 경우다(UE 기본값: Angle 14, Scale 10, Cone Distribution 1, Radial Angle 360,
// Seed 0, Cone Axis (0, 0, 1), InnerAngle 0, Angle Input Degrees, static bool 거짓).
struct ConeCase {
    float angle = 14.0f;
    float scale = 10.0f;
    float distribution = 1.0f;
    float radial = 360.0f;
    int32 seed = 0;
    VmVec3 axis = ConeUnitZ;
    float inner = 0.0f;
    int32 angleInput = ConeDegrees;
    bool rotation = false;
    bool endcaps = false;
    bool random = false;
    // 거짓이면 호출 노드에 Enable Random Position 값을 저장하지 않는다(피호출 Input 기본값 — UE
    // StaticSwitchDefaultValue 1이라 random은 참이어야 기대값이 맞다).
    bool randomStored = true;
    // 참이면 Override Seed·Fixed Random Seed 참과 이미터 결정성(무작위 값이 Seed와 호출 번호로
    // 정해진다 — golden), 거짓이면 Simulation Defaults(VM 난수 — 성질 시험).
    bool fixedSeed = true;
    // 기대값의 seed 셋이다(06.12.15절 r(X)). 거짓이면 s1 = seed, s2 = s3 = 0(Fixed 참 — Override
    // 거짓이면 부르는 쪽이 seed에 G를 넣는다). 참이면 Fixed 거짓 결정성: s1 = particle(U), s2 =
    // callIdBase + 읽기 차례 n(호출 번호 − 1 — 모든 호출이 seed 난수), s3 = group(Override ? Seed :
    // G).
    bool perParticle = false;
    int32 particle = 0;
    int32 callIdBase = 0;
    int32 group = 0;
};

struct ConeExpected {
    VmVec3 vector;
    VmVec3 normal;
    VmVec3 tangent;
};

// 결정성 모드 seed 난수다(seed 셋은 ConeCase 칸). counterBase는 같은 시스템 앞 경우들이 쓴 호출
// 번호 수다.
inline float ConeRandom(const ConeCase& test, int32 counterBase, int32 counter, float min,
                        float max) noexcept {
    RandomSeeds seeds;
    seeds.counter = counterBase + counter;
    if (test.perParticle) {
        seeds.s1 = test.particle;
        seeds.s2 = test.callIdBase + seeds.counter - 1;
        seeds.s3 = test.group;
    } else {
        seeds.s1 = test.seed;
    }

    return RandomExpectedFloat(seeds, min, max);
}

// 06.12.16절 식을 그래프 차례대로 계산한다(probe는 FunctionProbes).
inline ConeExpected ConeExpectedOf(const ConeCase& test, int32 counterBase,
                                   FunctionProbes& probes) noexcept {
    const float clamped = VmMax(test.distribution, 0.0f);

    // θ: Enable Random Position ? acos(r₁) : acos(a), r₁ ∈ [cos a, cos(2π(1 − n))].
    const float half = probes.AngleConvert(test.angle * ConeHalf, test.angleInput, ConeRadians);
    const float cosHalf = probes.CosineRadians(half);
    const float inner = probes.AngleConvert(test.inner * ConeHalf, ConeDegrees, ConeNormalized);
    const float cosInner = probes.CosinePeriodOne(1.0f - inner);
    const float pickCos =
        test.random ? ConeRandom(test, counterBase, ConeCounterCos, cosHalf, cosInner) : half;
    const float theta = probes.ArcCosineRadians(pickCos);
    const float cosTheta = probes.CosineRadians(theta);
    const float sinTheta = probes.SineRadians(theta);

    // φ: Enable Random Position ? r₂ ∈ [0, ρ] : ρ, ρ = clamp(Radial Angle(라디안), 0, 2π).
    const float radial = probes.AngleConvert(test.radial, test.angleInput, ConeRadians);
    const float rho = VmClamp(radial, 0.0f, VmTwoPi);
    const float phi = test.random ? ConeRandom(test, counterBase, ConeCounterPhi, 0.0f, rho) : rho;
    const float cosPhi = probes.CosineRadians(phi);
    const float sinPhi = probes.SineRadians(phi);

    // v = cos θ · Z + sin θ · (cos φ · X + sin φ · Y), 평평한 끝이면 v ÷ dot(Z, v).
    const VmVec3 around = VmAdd(VmScale(cosPhi, ConeUnitX), VmScale(sinPhi, ConeUnitY));
    const VmVec3 direction = VmAdd(VmScale(cosTheta, ConeUnitZ), VmScale(sinTheta, around));
    VmVec3 picked = direction;
    if (test.endcaps) {
        const float endcap = VmDot(ConeUnitZ.v, direction.v, VmVector3);
        for (usize axis = 0; axis < VmVector3; ++axis) {
            picked.v[axis] = VmDiv(direction.v[axis], endcap);
        }
    }

    // s: Enable Random Position ? (d = 1 ? d : pow(r₀, 0.333333)) : d, r₀ ∈ [d, 1].
    float radius = clamped;
    if (test.random) {
        const float randomRadius = ConeRandom(test, counterBase, ConeCounterRadius, clamped, 1.0f);
        radius = clamped == 1.0f ? clamped : probes.Pow(randomRadius, ConeCubeRootExponent);
    }

    VmVec3 point = VmScale(radius, picked);
    VmVec3 axisPick = ConeUnitZ;
    if (test.rotation) {
        // Find Quat Between 1.0은 두 입력을 Direction And Length Safe(Fallback X)로 바꾼다.
        const float threshold = platform::BitCast<float>(ConeThresholdBits);
        VmVec3 from;
        VmVec3 to;
        float length = 0.0f;
        bool below = false;
        probes.SafeDirection(ConeUnitZ, ConeUnitX, threshold, from, length, below);
        probes.SafeDirection(test.axis, ConeUnitX, threshold, to, length, below);
        point = probes.RotateVector(point, probes.QuatBetween(from, to));
        axisPick = test.axis;
    }

    ConeExpected out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.vector.v[axis] = point.v[axis] * test.scale;
    }

    out.normal = VmNormalize(point);
    out.tangent = VmCross(VmCross(out.normal, axisPick), out.normal);
    return out;
}

} // namespace rocks::plume_cook_test
