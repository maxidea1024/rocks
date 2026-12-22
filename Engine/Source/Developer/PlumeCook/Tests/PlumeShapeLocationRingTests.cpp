#include "PlumeShapeLocationBench.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4f2f3a Shape Location Ring/Disc 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f3 Ring/Disc·Torus" f3a): Circle·Hexagon ×
// Random·Direct와 Uniform(NEI 1.0 펼침 길 — Ring / Disc Mode 무관)을 출력 여섯으로 행마다 비교하고
// 실행 출력의 분포 성질을 본다. 마지막 MapSet_39의 종법선은 cross(T, N)이다.
namespace rocks::plume_cook_test {

namespace {

// 경계 허용 오차 비율이다(반지름에 곱한다).
constexpr float SlRingTolerance = 0.0001f;
// Hexagon 점의 중심 거리 하한 비율(변 중심 0.86603)이다.
constexpr float SlHexagonInner = 0.866f;

void SlRingInputs(BenchChain& chain, const SlRingCase& test) noexcept {
    const SlRingCase base;
    SlWriteOrigin(chain, test.origin);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Random Seed", "int", test.randomSeed,
                           base.randomSeed);
    SlWrite(chain, "ShapeLocation.Ring Radius", "float", &test.ringRadius, &base.ringRadius, 1);
    SlWrite(chain, "ShapeLocation.Disc Coverage", "float", &test.discCoverage, &base.discCoverage,
            1);
    SlWrite(chain, "ShapeLocation.U Distribution", "float", &test.uDistribution,
            &base.uDistribution, 1);
    SlWrite(chain, "ShapeLocation.Radius Position", "float", &test.radiusPosition,
            &base.radiusPosition, 1);
    SlWrite(chain, "ShapeLocation.U Position", "float", &test.uPosition, &base.uPosition, 1);
    if (test.overrideCount) {
        chain.Write("ShapeLocation.Uniform Count", "int",
                    plume_compiler_test::IntBytes({test.uniformCount}));
    }

    if (test.overrideIndex) {
        chain.Write("ShapeLocation.Uniform Particle Index", "int",
                    plume_compiler_test::IntBytes({test.particleIndex}));
    }

    SlWrite(chain, "ShapeLocation.Uniform Spiral Amount", "float", &test.spiralAmount,
            &base.spiralAmount, 1);
    SlWrite(chain, "ShapeLocation.Uniform Spiral Falloff", "float", &test.spiralFalloff,
            &base.spiralFalloff, 1);
}

void SlRingBuild(BenchFunctionEmitter& function, const SlRingCase& test) noexcept {
    SlRingInputs(function.spawn, test);
    const Guid call = SlShapeCall(function, SlShapeRingDisc, test.overrideSeed);
    function.SetInt(call, "Ring / Disc Mode", test.mode);
    function.SetInt(call, "Ring / Disc Distribution Mode", test.distribution);
    if (test.evaluationType != 0) {
        function.SetInt(call, "Evaluation Type", test.evaluationType);
    }

    SlFinishCall(function, call);
}

// 분포 성질이다(기대값 식과 따로): z = 0, 법선 (0, 0, 1). Random·Direct는 원점 거리가 r × |반지름|
// 이하이고(Random r ∈ [√(1 − Coverage), 1], Direct r = |Radius Position|) Hexagon은 그 0.866배
// 이상, Circle은 같다. 접선은 Circle·Hexagon이면 V 방향, Uniform이면 V에 수직이다. 행 수 이상
// Count의 Uniform은 거리가 |반지름| 이하다.
void SlRingProperties(const SlRingCase& test, const VmVec3& vector, const VmVec3& normal,
                      const VmVec3& tangent) noexcept {
    CHECK(vector.v[2] == 0.0f);
    CHECK(SlSameVector(normal, ShapeAxisZ));
    const float ring = ShapeAbs(test.ringRadius);
    const float distance = SlLength(vector);
    const float tolerance = VmMax(ring, 1.0f) * SlRingTolerance;
    if (test.distribution != SlRingUniform) {
        float high = ShapeAbs(test.radiusPosition) * ring;
        float low = high;
        if (test.distribution == SlRingRandom) {
            high = ring;
            low = VmSqrt(VmClamp(1.0f - test.discCoverage, 0.0f, 1.0f)) * ring;
        }

        if (test.mode == SlRingHexagon) {
            low *= SlHexagonInner;
        }

        CHECK(distance <= high + tolerance);
        CHECK(distance >= low - tolerance);
    } else if (test.spiralFalloff > 0.0f &&
               (!test.overrideCount || test.uniformCount >= SlExecutionCount)) {
        CHECK(distance <= ring + tolerance);
    }

    if (!(VmGuardEpsilon < VmDot(vector.v, vector.v, VmVector3))) {
        return;
    }

    const float unit = SlLength(tangent);
    CHECK(unit <= SlRadiusSlack);
    CHECK(unit >= 1.0f / SlRadiusSlack);
    const float along = VmDot(tangent.v, vector.v, VmVector3);
    if (test.distribution == SlRingUniform) {
        CHECK(ShapeAbs(along) <= tolerance);
    } else {
        CHECK(along >= distance - tolerance);
    }
}

void SlRingCheck(const SlRingCase& test, VmVec3* vectors = nullptr) noexcept {
    SlCheck([&](BenchFunctionEmitter& function) { SlRingBuild(function, test); },
            [&](usize row, FunctionProbes& probes) { return SlRingOf(test, row, probes); },
            [&](BenchExecution&, usize, const VmVec3& vector, const VmVec3& normal,
                const VmVec3& tangent) { SlRingProperties(test, vector, normal, tangent); },
            vectors);
}

SlRingCase SlHexagonCase() noexcept {
    SlRingCase test;
    test.mode = SlRingHexagon;
    return test;
}

SlRingCase SlUniformRing() noexcept {
    SlRingCase test;
    test.distribution = SlRingUniform;
    return test;
}

// seed: Override 거짓이면 Random Seed 값은 쓰지 않고(G와 같다), Override 참이면 그 seed로 바뀐다.
void SlRingSeedCheck(SlRingCase test) noexcept {
    VmVec3 emitter[BenchRows];
    SlRingCheck(test, emitter);
    CHECK(SlRowsDistinct(emitter));
    test.randomSeed = 77;
    VmVec3 ignored[BenchRows];
    SlRingCheck(test, ignored);
    CHECK(SlRunsSame(emitter, ignored));
    test.overrideSeed = true;
    VmVec3 overridden[BenchRows];
    SlRingCheck(test, overridden);
    CHECK(SlRunsDiffer(emitter, overridden));
}

} // namespace

// Circle Random 기본값(반지름 100, Coverage 0 — r = 1이라 원 둘레): 행마다 다른 점.
TEST(PlumeCook_ShapeLocationRingCircle) {
    SlRingCase test;
    VmVec3 vectors[BenchRows];
    SlRingCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Circle Random 입력: 원판 전체(Coverage 1)·반(0.5), U Distribution 0.25, 반지름 40·음수 −60.
TEST(PlumeCook_ShapeLocationRingCircleInputs) {
    for (const float coverage : {1.0f, 0.5f}) {
        SlRingCase test;
        test.discCoverage = coverage;
        test.uDistribution = 0.25f;
        test.ringRadius = 40.0f;
        SlRingCheck(test);
    }

    SlRingCase negative;
    negative.ringRadius = -60.0f;
    negative.discCoverage = 1.0f;
    SlRingCheck(negative);
}

// Circle Direct: Radius Position·U Position(경계 1.25 — 주기 1)과 기본값(U는 binding Emitter.Age).
TEST(PlumeCook_ShapeLocationRingDirect) {
    SlRingCase test;
    test.distribution = SlRingDirect;
    SlRingCheck(test);
    test.radiusPosition = 0.5f;
    test.uPosition = 0.3f;
    SlRingCheck(test);
    test.uPosition = 1.25f;
    test.ringRadius = -30.0f;
    SlRingCheck(test);
}

// Hexagon Random(구역 Float(0, 6) — 호출 3): 기본값과 원판 전체.
TEST(PlumeCook_ShapeLocationRingHexagon) {
    SlRingCase test = SlHexagonCase();
    VmVec3 vectors[BenchRows];
    SlRingCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
    test.discCoverage = 1.0f;
    test.ringRadius = 55.0f;
    SlRingCheck(test);
}

// Hexagon Direct: 구역 fmod(u × 6, 6) — 구역 경계 안팎·주기 넘음, 음수 반지름.
TEST(PlumeCook_ShapeLocationRingHexagonDirect) {
    for (const float u : {0.1f, 0.55f, 0.999f, 1.4f}) {
        SlRingCase test = SlHexagonCase();
        test.distribution = SlRingDirect;
        test.uPosition = u;
        test.radiusPosition = 0.75f;
        SlRingCheck(test);
    }

    SlRingCase negative = SlHexagonCase();
    negative.distribution = SlRingDirect;
    negative.uPosition = 0.3f;
    negative.ringRadius = -45.0f;
    SlRingCheck(negative);
    // 음수 u(fmod 음수 — 구역 floor −2, frac 경로)와 음수 Radius Position(sign·abs, 0.86603 × r).
    negative.ringRadius = 100.0f;
    negative.uPosition = -0.3f;
    SlRingCheck(negative);
    negative.uPosition = 0.3f;
    negative.radiusPosition = -0.6f;
    SlRingCheck(negative);
}

// 생성 단계 호출 중 모듈 static Evaluation Type은 Hexagon 구역 호출에만 간다(변환 원본 간선):
// Every Frame이면 생성 단계에서도 s2 = TickCount라 Hexagon 값이 바뀌고(구역은 floor 여섯 값이라
// 적어도 한 행 — golden이 s2를 bit로 고정한다), 반지름·U 호출만 쓰는 Circle과 난수 호출이 없는
// Hexagon Direct·Uniform은 같다.
TEST(PlumeCook_ShapeLocationRingEvaluationType) {
    SlRingCase hexagon = SlHexagonCase();
    VmVec3 spawnOnly[BenchRows];
    SlRingCheck(hexagon, spawnOnly);
    hexagon.evaluationType = SlEveryFrame;
    VmVec3 everyFrame[BenchRows];
    SlRingCheck(hexagon, everyFrame);
    CHECK(!SlRunsSame(spawnOnly, everyFrame));

    SlRingCase circle;
    VmVec3 circleSpawnOnly[BenchRows];
    SlRingCheck(circle, circleSpawnOnly);
    circle.evaluationType = SlEveryFrame;
    VmVec3 circleEveryFrame[BenchRows];
    SlRingCheck(circle, circleEveryFrame);
    CHECK(SlRunsSame(circleSpawnOnly, circleEveryFrame));

    for (const int32 distribution : {SlRingDirect, SlRingUniform}) {
        SlRingCase test = SlHexagonCase();
        test.distribution = distribution;
        test.uPosition = 0.3f;
        VmVec3 plain[BenchRows];
        SlRingCheck(test, plain);
        test.evaluationType = SlEveryFrame;
        VmVec3 framed[BenchRows];
        SlRingCheck(test, framed);
        CHECK(SlRunsSame(plain, framed));
    }
}

// Uniform 기본값(Count binding = 행 수, 인덱스 = Engine.ExecIndex): 행마다 다르고 Ring / Disc
// Mode(Hexagon)와 무관하다.
TEST(PlumeCook_ShapeLocationRingUniform) {
    SlRingCase test = SlUniformRing();
    VmVec3 circle[BenchRows];
    SlRingCheck(test, circle);
    CHECK(SlRowsDistinct(circle));
    test.mode = SlRingHexagon;
    VmVec3 hexagon[BenchRows];
    SlRingCheck(test, hexagon);
    CHECK(SlRunsSame(circle, hexagon));
}

// NEI 1.0의 차이: Count 0(보호된 나눗셈 0 — 하한 1e−6), 1(n = 행 — max 보호 없음), binding과 다른
// 값 7.
TEST(PlumeCook_ShapeLocationRingUniformCount) {
    for (const int32 count : {0, 1, 7}) {
        SlRingCase test = SlUniformRing();
        test.overrideCount = true;
        test.uniformCount = count;
        SlRingCheck(test);
    }
}

// Uniform Particle Index 덮음은 θ만 바꾼다(반지름의 n은 행), Spiral Amount 0.5·Falloff 2·음수
// 반지름.
TEST(PlumeCook_ShapeLocationRingUniformInputs) {
    SlRingCase test = SlUniformRing();
    test.overrideIndex = true;
    test.particleIndex = 3;
    VmVec3 vectors[BenchRows];
    SlRingCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
    test.spiralAmount = 0.5f;
    test.spiralFalloff = 2.0f;
    test.ringRadius = -80.0f;
    SlRingCheck(test);
}

// seed: Circle·Hexagon Random.
TEST(PlumeCook_ShapeLocationRingSeeds) {
    SlRingSeedCheck(SlRingCase());
    SlRingSeedCheck(SlHexagonCase());
}

} // namespace rocks::plume_cook_test
