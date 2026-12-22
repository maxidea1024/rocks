#include "PlumeShapeLocationBench.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4f2f3b Shape Location Torus 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f3 Ring/Disc·Torus" f3b): Torus·Torus Knot × Random(seed
// 난수 셋 — 반지름·U·V)·Direct와 Knot 관 반지름을 출력 여섯으로 행마다 비교하고 실행 출력의 분포
// 성질을 본다. MapSet_47은 접선 칸에 Torus 종법선을 넣고 마지막 MapSet_46은 종법선 = cross(N, T)다.
namespace rocks::plume_cook_test {

namespace {

// 경계 허용 오차 비율이다(크기에 곱한다).
constexpr float SlTorusTolerance = 0.0001f;
// √2의 위쪽 근사다(관 이동 상한).
constexpr float SlSquareRootTwo = 1.41422f;

void SlTorusInputs(BenchChain& chain, const SlTorusCase& test) noexcept {
    const SlTorusCase base;
    SlWriteOrigin(chain, test.origin);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Random Seed", "int", test.randomSeed,
                           base.randomSeed);
    SlWrite(chain, "ShapeLocation.Handle Radius", "float", &test.handleRadius, &base.handleRadius,
            1);
    SlWrite(chain, "ShapeLocation.Large Radius", "float", &test.largeRadius, &base.largeRadius, 1);
    SlWrite(chain, "ShapeLocation.Surface Distribution", "float", &test.surfaceDistribution,
            &base.surfaceDistribution, 1);
    SlWrite(chain, "ShapeLocation.U Distribution", "float", &test.uDistribution,
            &base.uDistribution, 1);
    SlWrite(chain, "ShapeLocation.V Distribution", "float", &test.vDistribution,
            &base.vDistribution, 1);
    SlWrite(chain, "ShapeLocation.U Position", "float", &test.uPosition, &base.uPosition, 1);
    SlWrite(chain, "ShapeLocation.V Position", "float", &test.vPosition, &base.vPosition, 1);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Knot Helix Loops", "int", test.helixLoops,
                           base.helixLoops);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Knot Ring Loops", "int", test.ringLoops,
                           base.ringLoops);
    SlWrite(chain, "ShapeLocation.Torus Knot Tube Radius", "float", &test.tubeRadius,
            &base.tubeRadius, 1);
}

void SlTorusBuild(BenchFunctionEmitter& function, const SlTorusCase& test) noexcept {
    SlTorusInputs(function.spawn, test);
    const Guid call = SlShapeCall(function, SlShapeTorus, test.overrideSeed);
    function.SetInt(call, "Torus Mode", test.mode);
    function.SetInt(call, "Torus Distribution Mode", test.distribution);
    function.SetBool(call, "Enable Torus Knot Radius", test.knotRadius);
    if (test.evaluationType != 0) {
        function.SetInt(call, "Evaluation Type", test.evaluationType);
    }

    SlFinishCall(function, call);
}

// 분포 성질이다(기대값 식과 따로): Torus·Knot 모두 점이 반지름 (Large, a)인 토러스 겉면 위에
// 있다(Knot 벡터도 ((c + a cos v) cos u, (c + a cos v) sin u, a sin v) 꼴). 그래서 Large ≥
// |Handle|이면 관 중심 원까지 거리가 |a| ≤ |Handle|이고(Torus a = √r × Handle, Knot a = r × Handle,
// Random r ∈ [Surface Distribution, 1], Direct r = 1) r = 1이면 같다. Knot 관 반지름을 켜면 이동
// B × x + N × y만큼 더 멀 수 있다(|B| = |N × T| ≤ 1이라 √2 × |관 반지름| 이하 — 거리는
// 1-Lipschitz). 법선은 단위 길이다.
void SlTorusProperties(const SlTorusCase& test, const VmVec3& vector,
                       const VmVec3& normal) noexcept {
    const float handle = ShapeAbs(test.handleRadius);
    const float large = ShapeAbs(test.largeRadius);
    const float tolerance = VmMax(large + handle, 1.0f) * SlTorusTolerance;
    if (test.largeRadius >= handle) {
        const float planar =
            platform::PlatformMath::Sqrt(vector.v[0] * vector.v[0] + vector.v[1] * vector.v[1]);
        const float radial = planar - test.largeRadius;
        const float tube =
            platform::PlatformMath::Sqrt(radial * radial + vector.v[2] * vector.v[2]);
        const bool pushed = test.mode == SlTorusKnot && test.knotRadius;
        const float push = pushed ? SlSquareRootTwo * ShapeAbs(test.tubeRadius) : 0.0f;
        CHECK(tube <= handle + push + tolerance);
        const bool surface = test.distribution == SlTorusDirect || test.surfaceDistribution >= 1.0f;
        if (surface && !pushed) {
            CHECK(tube >= handle - tolerance);
        }
    }

    if (VmGuardEpsilon < VmDot(normal.v, normal.v, VmVector3)) {
        const float unit = SlLength(normal);
        CHECK(unit <= SlRadiusSlack);
        CHECK(unit >= 1.0f / SlRadiusSlack);
    }
}

void SlTorusCheck(const SlTorusCase& test, VmVec3* vectors = nullptr) noexcept {
    SlCheck([&](BenchFunctionEmitter& function) { SlTorusBuild(function, test); },
            [&](usize row, FunctionProbes& probes) { return SlTorusOf(test, row, probes); },
            [&](BenchExecution&, usize, const VmVec3& vector, const VmVec3& normal, const VmVec3&) {
                SlTorusProperties(test, vector, normal);
            },
            vectors);
}

SlTorusCase SlKnotCase() noexcept {
    SlTorusCase test;
    test.mode = SlTorusKnot;
    return test;
}

// seed: Override 거짓이면 Random Seed 값은 쓰지 않고(G와 같다), Override 참이면 그 seed로 바뀐다.
void SlTorusSeedCheck(SlTorusCase test) noexcept {
    VmVec3 emitter[BenchRows];
    SlTorusCheck(test, emitter);
    CHECK(SlRowsDistinct(emitter));
    test.randomSeed = 77;
    VmVec3 ignored[BenchRows];
    SlTorusCheck(test, ignored);
    CHECK(SlRunsSame(emitter, ignored));
    test.overrideSeed = true;
    VmVec3 overridden[BenchRows];
    SlTorusCheck(test, overridden);
    CHECK(SlRunsDiffer(emitter, overridden));
}

} // namespace

// Torus Random 기본값(Handle 25, Large 100 — 부피): 행마다 다른 점.
TEST(PlumeCook_ShapeLocationTorus) {
    SlTorusCase test;
    VmVec3 vectors[BenchRows];
    SlTorusCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Torus Random 입력: Handle 40·Large 70, Surface Distribution 0.5·1(겉면), U·V Distribution, 음수
// Handle.
TEST(PlumeCook_ShapeLocationTorusInputs) {
    for (const float surface : {0.5f, 1.0f}) {
        SlTorusCase test;
        test.handleRadius = 40.0f;
        test.largeRadius = 70.0f;
        test.surfaceDistribution = surface;
        test.uDistribution = 0.25f;
        test.vDistribution = 0.5f;
        SlTorusCheck(test);
    }

    SlTorusCase negative;
    negative.handleRadius = -20.0f;
    SlTorusCheck(negative);
}

// Torus Direct(r = 1): 기본값(U binding Emitter.Age·V 0.5)과 U·V Position.
TEST(PlumeCook_ShapeLocationTorusDirect) {
    SlTorusCase test;
    test.distribution = SlTorusDirect;
    SlTorusCheck(test);
    test.uPosition = 0.3f;
    test.vPosition = 0.7f;
    SlTorusCheck(test);
}

// Torus Knot Random(√ 없는 r × Handle): 기본값(q 2, p 5)과 q 3·p 7·Handle 15.
TEST(PlumeCook_ShapeLocationTorusKnot) {
    SlTorusCase test = SlKnotCase();
    VmVec3 vectors[BenchRows];
    SlTorusCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
    test.helixLoops = 3;
    test.ringLoops = 7;
    test.handleRadius = 15.0f;
    SlTorusCheck(test);
    // Surface Distribution 1: r = 1이라 관 거리가 |Handle|이다(√ 유무와 무관).
    test.surfaceDistribution = 1.0f;
    SlTorusCheck(test);
}

// Knot 관 반지름(MapSet_21): 켜면 관 둘레로 밀고 법선·종법선이 바뀐다. 관 반지름 15·음수 −5.
TEST(PlumeCook_ShapeLocationTorusKnotRadius) {
    SlTorusCase test = SlKnotCase();
    VmVec3 plain[BenchRows];
    SlTorusCheck(test, plain);
    test.knotRadius = true;
    VmVec3 tube[BenchRows];
    SlTorusCheck(test, tube);
    CHECK(SlRunsDiffer(plain, tube));
    test.tubeRadius = 15.0f;
    SlTorusCheck(test);
    test.tubeRadius = -5.0f;
    SlTorusCheck(test);
}

// Knot Direct: 관 반지름 끔·켬.
TEST(PlumeCook_ShapeLocationTorusKnotDirect) {
    for (const bool knotRadius : {false, true}) {
        SlTorusCase test = SlKnotCase();
        test.distribution = SlTorusDirect;
        test.knotRadius = knotRadius;
        test.uPosition = 0.4f;
        test.vPosition = 0.2f;
        SlTorusCheck(test);
    }
}

// 모듈 static Evaluation Type(Every Frame 1)은 Torus 난수 호출 셋에 전파되지 않는다(호출 핀 저장
// 값 0 — 전파되면 s2가 TickCount라 값이 갈린다). Torus·Knot.
TEST(PlumeCook_ShapeLocationTorusEvaluationTypeUnused) {
    for (const SlTorusCase& base : {SlTorusCase(), SlKnotCase()}) {
        SlTorusCase test = base;
        VmVec3 spawnOnly[BenchRows];
        SlTorusCheck(test, spawnOnly);
        test.evaluationType = SlEveryFrame;
        VmVec3 everyFrame[BenchRows];
        SlTorusCheck(test, everyFrame);
        CHECK(SlRunsSame(spawnOnly, everyFrame));
    }
}

// seed: Torus·Knot Random.
TEST(PlumeCook_ShapeLocationTorusSeeds) {
    SlTorusSeedCheck(SlTorusCase());
    SlTorusSeedCheck(SlKnotCase());
}

} // namespace rocks::plume_cook_test
