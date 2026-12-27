#include "PlumeCurveModuleRig.h"
#include "PlumeShapeLocationBench.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4f2f2c Shape Location Cylinder 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f2 나눔과 host 모델" f2c): Random(seed 난수 넷 —
// vec3·Float(0, 1)·Bool·Float(0, 2), 부피·겉면·뚜껑·띠 두께·반원 X·Y·내부 cap)과 Direct(U·V)를
// 출력 여섯과 Output.ShapeLocation.IsEndcapTop·IsEndcapBottom으로 행마다 비교하고 실행 출력의
// 분포 성질을 본다. Lathe(데이터 포트)는 PU8e3b PlumeCurveModule_ShapeLocationLathe가 호스트로
// 돈다(PlumeCurveModuleRig.h).
namespace rocks::plume_cook_test {

namespace {

// 경계 허용 오차 비율이다(크기 최댓값에 곱한다).
constexpr float SlCylinderTolerance = 0.0001f;

void SlCylinderInputs(BenchChain& chain, const SlCylinderCase& test) noexcept {
    const SlCylinderCase base;
    SlWriteOrigin(chain, test.origin);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Random Seed", "int", test.randomSeed,
                           base.randomSeed);
    SlWrite(chain, "ShapeLocation.Cylinder Radius", "float", &test.radius, &base.radius, 1);
    SlWrite(chain, "ShapeLocation.Cylinder Height", "float", &test.height, &base.height, 1);
    SlWrite(chain, "ShapeLocation.Cylinder Height Midpoint", "float", &test.heightMidpoint,
            &base.heightMidpoint, 1);
    SlWrite(chain, "ShapeLocation.Surface Only Band Thickness", "float", &test.bandThickness,
            &base.bandThickness, 1);
    SlWrite(chain, "ShapeLocation.U Position", "float", &test.uPosition, &base.uPosition, 1);
    SlWrite(chain, "ShapeLocation.V Position", "float", &test.vPosition, &base.vPosition, 1);
}

void SlCylinderBuild(BenchFunctionEmitter& function, const SlCylinderCase& test) noexcept {
    SlCylinderInputs(function.spawn, test);
    const Guid call = SlShapeCall(function, SlShapeCylinder, test.overrideSeed);
    function.SetInt(call, "Cylinder Distribution", test.distribution);
    function.SetBool(call, "Surface Only", test.surfaceOnly);
    function.SetBool(call, "Use Endcaps In Surface Only Mode", test.useEndcaps);
    function.SetBool(call, "Hemicircle X", test.hemicircleX);
    function.SetBool(call, "Hemicircle Y", test.hemicircleY);
    function.SetBool(call, "Hemicircle Internal Cap", test.internalCap);
    function.SetBool(call, "Enable Lathe Profile", test.lathe != nullptr);
    if (test.evaluationType != 0) {
        function.SetInt(call, "Evaluation Type", test.evaluationType);
    }

    SlFinishCall(function, call);
}

// 분포 성질이다(기대값 식과 따로): 축에서 거리는 |R| 이하, 높이는 [−H × 중심점, H × (1 − 중심점)]
// 안이다. 띠 두께 0인 겉면은 Top 뚜껑이면 높이가 낮은 끝(UE 그대로 — Top은 floor(r.z) = 0, 중심점을
// 빼면 −H × 중심점), Bottom 뚜껑이면 높은 끝, 아니면 거리가 |R|이다. 반원 X·Y면 그 성분이 0
// 이상이다(R 양수). 법선은 단위 길이다.
void SlCylinderProperties(const SlCylinderCase& test, BenchExecution& run, usize row,
                          const VmVec3& vector, const VmVec3& normal) noexcept {
    const float radius = ShapeAbs(test.radius);
    const float height = ShapeAbs(test.height);
    const float tolerance = VmMax(VmMax(radius, height), 1.0f) * SlCylinderTolerance;
    const float distance =
        platform::PlatformMath::Sqrt(vector.v[0] * vector.v[0] + vector.v[1] * vector.v[1]);
    CHECK(distance <= radius + tolerance);
    const float low = -test.height * test.heightMidpoint;
    const float high = low + test.height;
    const float bottom = VmMin(low, high);
    const float top = VmMax(low, high);
    CHECK(vector.v[2] >= bottom - tolerance);
    CHECK(vector.v[2] <= top + tolerance);
    if (test.distribution == SlCylinderRandom && test.surfaceOnly && test.bandThickness == 0.0f &&
        !test.hemicircleX && !test.hemicircleY) {
        const bool top = SlFlagIs(run, SlEndcapTopName, row, true);
        const bool bottom = SlFlagIs(run, SlEndcapBottomName, row, true);
        CHECK(!(top && bottom));
        if (top) {
            CHECK(ShapeAbs(vector.v[2] - low) <= tolerance);
        } else if (bottom) {
            CHECK(ShapeAbs(vector.v[2] - high) <= tolerance);
        } else {
            CHECK(distance >= radius - tolerance);
        }
    }

    if (test.radius > 0.0f && test.hemicircleX) {
        CHECK(vector.v[0] >= 0.0f);
    }

    if (test.radius > 0.0f && test.hemicircleY) {
        CHECK(vector.v[1] >= 0.0f);
    }

    if (VmGuardEpsilon < VmDot(normal.v, normal.v, VmVector3)) {
        const float unit = SlLength(normal);
        CHECK(unit <= SlRadiusSlack);
        CHECK(unit >= 1.0f / SlRadiusSlack);
    }
}

void SlCylinderCheck(const SlCylinderCase& test, VmVec3* vectors = nullptr) noexcept {
    SlCheck([&](BenchFunctionEmitter& function) { SlCylinderBuild(function, test); },
            [&](usize row, FunctionProbes& probes) { return SlCylinderOf(test, row, probes); },
            [&](BenchExecution& run, usize row, const VmVec3& vector, const VmVec3& normal,
                const VmVec3&) { SlCylinderProperties(test, run, row, vector, normal); },
            vectors);
}

SlCylinderCase SlCylinderSurface() noexcept {
    SlCylinderCase test;
    test.surfaceOnly = true;
    return test;
}

// 반원 경우 셋(X·Y·X와 Y)을 base에 적용해 본다.
void SlHemicircleChecks(SlCylinderCase base) noexcept {
    for (const int32 which : {0, 1, 2}) {
        SlCylinderCase test = base;
        test.hemicircleX = which != 1;
        test.hemicircleY = which != 0;
        SlCylinderCheck(test);
    }
}

} // namespace

// Random 부피 기본값(R 100, H 100, 중심점 0.5): 행마다 다른 점, 뚜껑 표지는 거짓.
TEST(PlumeCook_ShapeLocationCylinderVolume) {
    SlCylinderCase test;
    VmVec3 vectors[BenchRows];
    SlCylinderCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Random 부피 입력: R 40, H 120, 중심점 0(바닥이 원점), Override Seed.
TEST(PlumeCook_ShapeLocationCylinderVolumeInputs) {
    SlCylinderCase test;
    test.radius = 40.0f;
    test.height = 120.0f;
    test.heightMidpoint = 0.0f;
    test.overrideSeed = true;
    test.randomSeed = 9;
    SlCylinderCheck(test);
}

// 음수 R·H: 넓이는 max(·, 0)이라 0이고(비율 0 ÷ 0 = 0), 벡터는 R·H를 그대로 곱한다.
TEST(PlumeCook_ShapeLocationCylinderNegativeSize) {
    SlCylinderCase test;
    test.radius = -50.0f;
    test.height = -30.0f;
    SlCylinderCheck(test);
    test.surfaceOnly = true;
    SlCylinderCheck(test);
}

// 겉면 기본값(Use Endcaps 참 — 옆면 넓이 = 뚜껑 넓이라 비율 1, Float(0, 2)로 고름): 뚜껑이면
// IsEndcapTop(Bool)·IsEndcapBottom.
TEST(PlumeCook_ShapeLocationCylinderSurface) {
    VmVec3 vectors[BenchRows];
    SlCylinderCheck(SlCylinderSurface(), vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Use Endcaps 거짓: 모두 옆면, 뚜껑 표지 거짓.
TEST(PlumeCook_ShapeLocationCylinderSurfaceNoEndcaps) {
    SlCylinderCase test = SlCylinderSurface();
    test.useEndcaps = false;
    SlCylinderCheck(test);
}

// 넓이 비교 두 갈래: 납작한 원통(R 300, H 10 — 뚜껑이 큼)과 긴 원통(R 10, H 300).
TEST(PlumeCook_ShapeLocationCylinderEndcapRatio) {
    SlCylinderCase test = SlCylinderSurface();
    test.radius = 300.0f;
    test.height = 10.0f;
    SlCylinderCheck(test);
    test.radius = 10.0f;
    test.height = 300.0f;
    SlCylinderCheck(test);
}

// 띠 두께: 0.4, 3(saturate → 1 — 축까지 채움), −1(→ 0).
TEST(PlumeCook_ShapeLocationCylinderBand) {
    SlCylinderCase test = SlCylinderSurface();
    for (const float band : {0.4f, 3.0f, -1.0f}) {
        test.bandThickness = band;
        SlCylinderCheck(test);
    }
}

// 반원 X·Y·둘 다: 부피, 겉면 내부 cap 참(음수 쪽을 뚜껑·안쪽 면으로 접음), 내부 cap 거짓.
TEST(PlumeCook_ShapeLocationCylinderHemicircle) {
    SlHemicircleChecks(SlCylinderCase());
    SlHemicircleChecks(SlCylinderSurface());
    SlCylinderCase noCap = SlCylinderSurface();
    noCap.internalCap = false;
    SlHemicircleChecks(noCap);
}

// 반원은 넓이도 줄인다(X·Y 모두면 0.25배 — 비율은 그대로라 뚜껑 고르기는 같다): 띠 두께와 함께.
TEST(PlumeCook_ShapeLocationCylinderHemicircleBand) {
    SlCylinderCase test = SlCylinderSurface();
    test.hemicircleX = true;
    test.hemicircleY = true;
    test.bandThickness = 0.4f;
    SlCylinderCheck(test);
}

// Direct 기본값(U binding Emitter.Age 0, V 0.5)과 입력(U 0.3·V 0.8, R·H·중심점).
TEST(PlumeCook_ShapeLocationCylinderDirect) {
    SlCylinderCase test;
    test.distribution = SlCylinderDirect;
    SlCylinderCheck(test);
    test.uPosition = 0.3f;
    test.vPosition = 0.8f;
    test.radius = 25.0f;
    test.height = 60.0f;
    test.heightMidpoint = 0.25f;
    SlCylinderCheck(test);
}

// Direct V 경계(3 → 1, −1.25 → 0.25)와 U 음수, Surface Only는 Direct에 쓰이지 않는다.
TEST(PlumeCook_ShapeLocationCylinderDirectWrap) {
    SlCylinderCase test;
    test.distribution = SlCylinderDirect;
    test.uPosition = -0.3f;
    for (const float v : {3.0f, -1.25f}) {
        test.vPosition = v;
        SlCylinderCheck(test);
    }

    VmVec3 volume[BenchRows];
    SlCylinderCheck(test, volume);
    test.surfaceOnly = true;
    VmVec3 surface[BenchRows];
    SlCylinderCheck(test, surface);
    CHECK(SlRunsSame(volume, surface));
}

// 모듈 static Evaluation Type(Every Frame 1)은 Cylinder 난수 호출 넷에 전파되지 않는다(호출 핀 저장
// 값 0 — 전파되면 s2가 TickCount라 값이 갈린다). 부피·Random 겉면.
TEST(PlumeCook_ShapeLocationCylinderEvaluationTypeUnused) {
    for (const bool surface : {false, true}) {
        SlCylinderCase test;
        test.surfaceOnly = surface;
        VmVec3 spawnOnly[BenchRows];
        SlCylinderCheck(test, spawnOnly);
        test.evaluationType = 1;
        VmVec3 everyFrame[BenchRows];
        SlCylinderCheck(test, everyFrame);
        CHECK(SlRunsSame(spawnOnly, everyFrame));
    }
}

// seed: Override 거짓이면 Random Seed 값은 쓰지 않고(G와 같다), Override 참이면 그 seed로 바뀐다
// (부피·겉면).
TEST(PlumeCook_ShapeLocationCylinderSeeds) {
    for (const bool surface : {false, true}) {
        SlCylinderCase test;
        test.surfaceOnly = surface;
        VmVec3 emitter[BenchRows];
        SlCylinderCheck(test, emitter);
        test.randomSeed = 77;
        VmVec3 ignored[BenchRows];
        SlCylinderCheck(test, ignored);
        CHECK(SlRunsSame(emitter, ignored));
        test.overrideSeed = true;
        VmVec3 overridden[BenchRows];
        SlCylinderCheck(test, overridden);
        CHECK(SlRunsDiffer(emitter, overridden));
    }
}

// PU8e3b Shape Location Lathe(06.12.19절 — Cylinder Random): 반원 접기 뒤 s₁ = SampleCurve(Lathe
// Profile, z)·s₂ = SampleCurve(…, z + 0.01)로 벡터 = (s₁, s₁, 1) × 벡터, Surface Only면 옆면
// 법선에 (0, 0, (s₁ − s₂) × 20)을 더한다. 결정성 + Override Seed라 seed가 행(Particles.UniqueID —
// 호스트 첫 묶음 0..2)·호출 번호·Seed에만 달려 호스트 실행과 기대 모델이 같은 난수를 쓴다. 기대
// 모델의 sin·cos는 같은 시스템의 probe bit다(FunctionProbes 패스 — PUD104, 호스트 실행에서 읽음).
// 처음 컴파일이 사본 LUT와 참조 LUT(모듈 기본값을 다시 구운 값)를 맞추고, probe 패스가 고정 변환의
// 모양 출력(벡터·법선·접선·종법선)과 뚜껑 표지를 비교한다(Surface Only 끔, Surface Only 켬 + 뚜껑
// 켬, Surface Only 켬 + 뚜껑 끔 — 마지막은 모든 행이 옆면이라 Lathe 미분 법선을 반드시 지난다).
TEST(PlumeCurveModule_ShapeLocationLathe) {
    // Surface Only·뚜껑 사용의 경우다.
    struct LatheCase {
        bool surfaceOnly;
        bool useEndcaps;
    };

    constexpr LatheCase cases[] = {
        {.surfaceOnly = false, .useEndcaps = true},
        {.surfaceOnly = true, .useEndcaps = true},
        {.surfaceOnly = true, .useEndcaps = false},
    };
    constexpr int32 seed = 0x2F1;
    // 이미터다: 생성 정보 + 원통 호출(+ probe).
    const auto build = [](BenchFunctionEmitter& function, const SlCylinderCase& test,
                          FunctionProbes* probes) noexcept {
        CurveRigSpawn(function);
        SlCylinderBuild(function, test);
        if (probes != nullptr) {
            probes->Add(function);
        }
    };

    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    usize sideRows = 0;
    for (const LatheCase& latheCase : cases) {
        PlumeCurveLut reference(bench.env.allocator);
        SlCylinderCase test;
        test.surfaceOnly = latheCase.surfaceOnly;
        test.useEndcaps = latheCase.useEndcaps;
        test.overrideSeed = true;
        test.randomSeed = seed;
        test.lathe = &reference;
        {
            BenchFunctionEmitter function(bench);
            build(function, test, nullptr);
            BenchFunctionCompile compiled(function, true);
            CurveRig rig(bench, compiled.compiled.data);
            REQUIRE(CurveRigPrepare<CurvePort>(bench, compiled.compiled, rig,
                                               PlumeEngineScriptShapeLocationId, "CurvePort",
                                               reference));
        }

        FunctionProbes probes;
        bool checked = false;
        for (usize pass = 0; pass < FunctionProbePasses && !checked; ++pass) {
            probes.Begin();
            SlExpected expected[BenchRows];
            for (usize row = 0; row < BenchRows; ++row) {
                expected[row] = SlCylinderOf(test, row, probes);
            }

            probes.Prune();
            BenchFunctionEmitter function(bench);
            build(function, test, &probes);
            BenchFunctionCompile compiled(function, true);
            REQUIRE(compiled.Clean());
            CurveRig rig(bench, compiled.compiled.data);
            REQUIRE(rig.ready && rig.Run());
            const int32 first = rig.FirstBatchRow(0);
            REQUIRE(first >= 0);
            const bool same = probes.ReadWith(
                [&](StringView name, uint32 component) noexcept {
                    return rig.Float(name, first, component);
                },
                [&](StringView name) noexcept { return rig.Int(name, first); });
            if (!probes.Complete()) {
                continue;
            }

            CHECK(same);
            for (usize row = 0; row < BenchRows; ++row) {
                const int32 particle = rig.FirstBatchRow(row);
                REQUIRE(particle >= 0);
                const SlExpected& wanted = expected[row];
                CHECK(CurveRigSame(rig, SlVectorName, particle, wanted.vector.v, VmVector3));
                CHECK(CurveRigSame(rig, SlNormalName, particle, wanted.normal.v, VmVector3));
                CHECK(CurveRigSame(rig, SlTangentName, particle, wanted.tangent.v, VmVector3));
                CHECK(CurveRigSame(rig, SlBitangentName, particle, wanted.bitangent.v, VmVector3));
                CHECK((rig.Int(SlEndcapTopName, particle) != 0) == wanted.endcapTop);
                CHECK((rig.Int(SlEndcapBottomName, particle) != 0) == wanted.endcapBottom);
                const bool side = !wanted.endcapTop && !wanted.endcapBottom;
                sideRows += test.surfaceOnly && side ? 1 : 0;
            }

            checked = true;
        }

        CHECK(checked);
    }

    // Surface Only 옆면 행(Lathe 미분이 법선에 들어가는 길)을 하나 이상 지났다.
    CHECK(sideRows > 0);
}

} // namespace rocks::plume_cook_test
