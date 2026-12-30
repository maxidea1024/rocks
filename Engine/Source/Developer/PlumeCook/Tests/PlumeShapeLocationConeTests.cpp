#include "PlumeShapeLocationBench.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4f2f2d Shape Location Cone 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f2 나눔과 host 모델" f2d): Spherical Cone(Cone Sphere
// 교차 004 — 축 X·회전 켬, 결과를 (z, y, x)로)과 Spherical Wedge(seed 난수 셋 — 방위각·극각·표면
// 분포)를 출력 여섯으로 행마다 비교하고 실행 출력의 분포 성질을 본다.
namespace rocks::plume_cook_test {

namespace {

// 경계 허용 오차 비율이다(길이에 곱한다).
constexpr float SlConeTolerance = 0.0001f;
// 각 비교 허용 오차다(cos 값).
constexpr float SlConeCosineSlack = 0.0001f;
// 도 → 라디안이다.
constexpr float SlDegreesToRadians = VmPi / 180.0f;

void SlConeInputs(BenchChain& chain, const SlConeCase& test) noexcept {
    const SlConeCase base;
    SlWriteOrigin(chain, test.origin);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Random Seed", "int", test.randomSeed,
                           base.randomSeed);
    SlWrite(chain, "ShapeLocation.Cone Angle", "float", &test.coneAngle, &base.coneAngle, 1);
    SlWrite(chain, "ShapeLocation.Cone Length", "float", &test.coneLength, &base.coneLength, 1);
    SlWrite(chain, "ShapeLocation.Cone Surface Distribution", "float", &test.surfaceDistribution,
            &base.surfaceDistribution, 1);
    SlWrite(chain, "ShapeLocation.Cone Radial Angle", "float", &test.radialAngle, &base.radialAngle,
            1);
    SlWrite(chain, "ShapeLocation.Cone Inner Angle", "float", &test.innerAngle, &base.innerAngle,
            1);
    SlWrite(chain, "ShapeLocation.Wedge Horizontal Angle", "float", &test.wedgeHorizontal,
            &base.wedgeHorizontal, 1);
    SlWrite(chain, "ShapeLocation.Wedge Vertical Angle", "float", &test.wedgeVertical,
            &base.wedgeVertical, 1);
}

void SlConeBuild(BenchFunctionEmitter& function, const SlConeCase& test) noexcept {
    SlConeInputs(function.spawn, test);
    const Guid call = SlShapeCall(function, SlShapeCone, test.overrideSeed);
    function.SetInt(call, "Cone Mode", test.mode);
    function.SetInt(call, "Cone Angle Type", test.angleType);
    function.SetBool(call, "Flatten Endcaps", test.flattenEndcaps);
    if (test.evaluationType != 0) {
        function.SetInt(call, "Evaluation Type", test.evaluationType);
    }

    SlFinishCall(function, call);
}

// Cone Angle Type 값 angle의 반각(라디안)이다.
float SlConeHalfRadians(float angle, int32 angleType) noexcept {
    const float half = angle * ConeHalf;
    if (angleType == ConeNormalized) {
        return half * VmTwoPi;
    }

    return angleType == ConeRadians ? half : half * SlDegreesToRadians;
}

// 분포 성질이다(기대값 식과 따로): |V| ≤ |길이|(Flatten Endcaps면 방향을 cos θ로 나누므로 |길이| ÷
// cos(반각) — 반각 < 90°일 때만 성립해 그 밖에서는 길이 검사를 건너뛴다). Spherical Cone(양수
// 길이)은 +Z와 이루는 각이 [안쪽 각 ÷ 2, 원뿔 각 ÷ 2] 안이다. 안쪽 각은 Cone Angle Type과 무관하게
// 늘 도 단위다(Cone 함수 그래프 그대로 — 반각만 Angle Input을 따른다).
// Wedge(각 < 180)는 x ≥ 0이고, 표면 분포 1이면 |V| = 길이다. 법선은 |V|² > ε면 단위 길이다.
void SlConeProperties(const SlConeCase& test, const VmVec3& vector, const VmVec3& normal) noexcept {
    const float length = ShapeAbs(test.coneLength);
    const float outer = SlConeHalfRadians(test.coneAngle, test.angleType);
    const bool cone = test.mode == SlSphericalCone;
    const bool flattened = cone && test.flattenEndcaps;
    const float outerCosine = platform::PlatformMath::Cos(outer);
    const float bound = flattened ? VmDiv(length, outerCosine) : length;
    const float tolerance = VmMax(bound, 1.0f) * SlConeTolerance;
    const float distance = SlLength(vector);
    if (!flattened || SlConeCosineSlack < outerCosine) {
        CHECK(distance <= bound + tolerance);
    }

    const bool positive = test.coneLength > 0.0f && tolerance < distance;
    if (cone && positive) {
        const float cosine = vector.v[2] / distance;
        const float inner = test.innerAngle * ConeHalf * SlDegreesToRadians;
        CHECK(cosine >= platform::PlatformMath::Cos(outer) - SlConeCosineSlack);
        CHECK(cosine <= platform::PlatformMath::Cos(inner) + SlConeCosineSlack);
    }

    if (test.mode == SlSphericalWedge && positive) {
        if (test.wedgeHorizontal < 180.0f && test.wedgeVertical < 180.0f) {
            CHECK(vector.v[0] >= 0.0f);
        }

        if (test.surfaceDistribution == 1.0f) {
            CHECK(distance >= length - tolerance);
        }
    }

    if (VmGuardEpsilon < VmDot(normal.v, normal.v, VmVector3)) {
        const float unit = SlLength(normal);
        CHECK(unit <= SlRadiusSlack);
        CHECK(unit >= 1.0f / SlRadiusSlack);
    }
}

void SlConeCheck(const SlConeCase& test, VmVec3* vectors = nullptr) noexcept {
    SlCheck([&](BenchFunctionEmitter& function) { SlConeBuild(function, test); },
            [&](usize row, FunctionProbes& probes) { return SlConeOf(test, row, probes); },
            [&](BenchExecution&, usize, const VmVec3& vector, const VmVec3& normal, const VmVec3&) {
                SlConeProperties(test, vector, normal);
            },
            vectors);
}

SlConeCase SlWedgeCase() noexcept {
    SlConeCase test;
    test.mode = SlSphericalWedge;
    return test;
}

// seed: Override 거짓이면 Random Seed 값은 쓰지 않고(G와 같다), Override 참이면 그 seed로 바뀐다.
void SlConeSeedCheck(SlConeCase test) noexcept {
    VmVec3 emitter[BenchRows];
    SlConeCheck(test, emitter);
    CHECK(SlRowsDistinct(emitter));
    test.randomSeed = 77;
    VmVec3 ignored[BenchRows];
    SlConeCheck(test, ignored);
    CHECK(SlRunsSame(emitter, ignored));
    test.overrideSeed = true;
    VmVec3 overridden[BenchRows];
    SlConeCheck(test, overridden);
    CHECK(SlRunsDiffer(emitter, overridden));
}

} // namespace

// Spherical Cone 기본값(각 30, 길이 50, 분포 0 — 부피, 둘레 360)과 행마다 다른 점.
TEST(PlumeCook_ShapeLocationConeSpherical) {
    SlConeCase test;
    VmVec3 vectors[BenchRows];
    SlConeCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Spherical Cone 입력: 각 90, 길이 120, 분포 0.5, 둘레 180, 안쪽 각 20, Override Seed.
TEST(PlumeCook_ShapeLocationConeInputs) {
    SlConeCase test;
    test.coneAngle = 90.0f;
    test.coneLength = 120.0f;
    test.surfaceDistribution = 0.5f;
    test.radialAngle = 180.0f;
    test.innerAngle = 20.0f;
    test.overrideSeed = true;
    test.randomSeed = 9;
    SlConeCheck(test);
}

// 겉면(분포 1)과 음수 길이.
TEST(PlumeCook_ShapeLocationConeSurface) {
    SlConeCase test;
    test.surfaceDistribution = 1.0f;
    SlConeCheck(test);
    test.coneLength = -30.0f;
    SlConeCheck(test);
}

// Cone Angle Type(Angle Input으로 이름 바꿔 전파): Normalized 0.1·Radians 1.2 — 도와 결과가 다르다.
TEST(PlumeCook_ShapeLocationConeAngleTypes) {
    SlConeCase test;
    VmVec3 degrees[BenchRows];
    SlConeCheck(test, degrees);
    test.angleType = ConeNormalized;
    test.coneAngle = 0.1f;
    VmVec3 normalized[BenchRows];
    SlConeCheck(test, normalized);
    test.angleType = ConeRadians;
    test.coneAngle = 1.2f;
    VmVec3 radians[BenchRows];
    SlConeCheck(test, radians);
    CHECK(SlRunsDiffer(degrees, normalized));
    CHECK(SlRunsDiffer(normalized, radians));
    // 안쪽 각은 Angle Input과 무관하게 도 단위다(성질이 20°로 읽는다).
    test.innerAngle = 20.0f;
    VmVec3 inner[BenchRows];
    SlConeCheck(test, inner);
    CHECK(SlRunsDiffer(radians, inner));
}

// Flatten Endcaps(Enable Flattened Endcaps로 이름 바꿔 전파): 부피·겉면, 끈 경우와 결과가 다르다.
TEST(PlumeCook_ShapeLocationConeFlattenEndcaps) {
    for (const float distribution : {0.0f, 1.0f}) {
        SlConeCase test;
        test.surfaceDistribution = distribution;
        test.coneAngle = 60.0f;
        VmVec3 rounded[BenchRows];
        SlConeCheck(test, rounded);
        test.flattenEndcaps = true;
        VmVec3 flat[BenchRows];
        SlConeCheck(test, flat);
        CHECK(SlRunsDiffer(rounded, flat));
    }
}

// Spherical Cone seed.
TEST(PlumeCook_ShapeLocationConeSeeds) {
    SlConeSeedCheck(SlConeCase());
}

// Spherical Wedge 기본값(가로·세로 45, 길이 50, 분포 0)과 행마다 다른 점.
TEST(PlumeCook_ShapeLocationConeWedge) {
    VmVec3 vectors[BenchRows];
    SlConeCheck(SlWedgeCase(), vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Wedge 입력: 가로 90, 세로 30, 길이 80, 분포 0.25, Override Seed. Spherical Cone 입력은 쓰지
// 않는다(각·둘레·안쪽 각·Angle Type·Flatten이 달라도 같다).
TEST(PlumeCook_ShapeLocationConeWedgeInputs) {
    SlConeCase test = SlWedgeCase();
    test.wedgeHorizontal = 90.0f;
    test.wedgeVertical = 30.0f;
    test.coneLength = 80.0f;
    test.surfaceDistribution = 0.25f;
    test.overrideSeed = true;
    test.randomSeed = 5;
    VmVec3 plain[BenchRows];
    SlConeCheck(test, plain);
    test.coneAngle = 75.0f;
    test.radialAngle = 90.0f;
    test.innerAngle = 10.0f;
    test.angleType = ConeRadians;
    test.flattenEndcaps = true;
    VmVec3 coneInputs[BenchRows];
    SlConeCheck(test, coneInputs);
    CHECK(SlRunsSame(plain, coneInputs));
}

// Wedge 겉면(분포 1 — 반지름 배율이 분포 값 그대로)과 각 Clamp(0 → 0.0001, 500 → 360).
TEST(PlumeCook_ShapeLocationConeWedgeSurfaceClamp) {
    SlConeCase test = SlWedgeCase();
    test.surfaceDistribution = 1.0f;
    SlConeCheck(test);
    test.surfaceDistribution = 0.0f;
    test.wedgeHorizontal = 0.0f;
    test.wedgeVertical = 500.0f;
    SlConeCheck(test);
}

// Wedge seed.
TEST(PlumeCook_ShapeLocationConeWedgeSeeds) {
    SlConeSeedCheck(SlWedgeCase());
}

// 모듈 static Evaluation Type(Every Frame 1)은 Cone 004·Wedge 007/008/009 호출에 전파되지 않는다
// (호출 핀 저장 값 0 — 전파되면 s2가 TickCount라 값이 갈린다).
TEST(PlumeCook_ShapeLocationConeEvaluationTypeUnused) {
    for (const SlConeCase& base : {SlConeCase(), SlWedgeCase()}) {
        SlConeCase test = base;
        VmVec3 spawnOnly[BenchRows];
        SlConeCheck(test, spawnOnly);
        test.evaluationType = 1;
        VmVec3 everyFrame[BenchRows];
        SlConeCheck(test, everyFrame);
        CHECK(SlRunsSame(spawnOnly, everyFrame));
    }
}

} // namespace rocks::plume_cook_test
