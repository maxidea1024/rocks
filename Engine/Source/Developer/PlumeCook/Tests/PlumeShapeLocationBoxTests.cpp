#include "PlumeShapeLocationBench.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeLibraryEnums.h>
#include <TestSupport/Test.h>

// PU4f2f2b Shape Location Box/Plane 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f2 나눔과 host 모델" f2b): Box는 Random Point In Box
// (크기 = Madd(Band, Expansion Mode, Box Size), 두께 = Clamp(Band, 0, max(크기) × 0.5), Surface
// Only·Fixed·Override·Randomness Mode는 모듈 static 전파), Plane은 Calculate Random Range(0, Plane
// Size)다. 출력 여섯을 행마다 bit로 비교하고 실행 출력의 분포 성질을 본다.
namespace rocks::plume_cook_test {

namespace {

// 경계 허용 오차 비율이다(크기 최댓값에 곱한다).
constexpr float SlBoundTolerance = 0.0001f;

void SlBoxInputs(BenchChain& chain, const SlBoxCase& test) noexcept {
    const SlBoxCase base;
    SlWriteOrigin(chain, test.origin);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Random Seed", "int", test.randomSeed,
                           base.randomSeed);
    SlWrite(chain, "ShapeLocation.Box Size", "vec3", test.boxSize.v, base.boxSize.v, VmVector3);
    SlWrite(chain, "ShapeLocation.Box Midpoint", "vec3", test.boxMidpoint.v, base.boxMidpoint.v,
            VmVector3);
    SlWrite(chain, "ShapeLocation.Surface Only Band Thickness", "float", &test.bandThickness,
            &base.bandThickness, 1);
    BenchWriteIntIfChanged(chain, "ShapeLocation.Surface Expansion Mode",
                           PlumeExpansionModeTypeName, test.expansionMode, base.expansionMode);
    BenchWriteBoolIfChanged(chain, "ShapeLocation.Normalize Band Thickness", test.normalizeBand,
                            base.normalizeBand);
    SlWrite(chain, "ShapeLocation.Plane Size", "vec2", test.planeSize, base.planeSize,
            SlVector2Lanes);
    SlWrite(chain, "ShapeLocation.Plane Midpoint", "vec2", test.planeMidpoint, base.planeMidpoint,
            SlVector2Lanes);
}

void SlBoxBuild(BenchFunctionEmitter& function, const SlBoxCase& test) noexcept {
    SlBoxInputs(function.spawn, test);
    const Guid call = SlShapeCall(function, SlShapeBoxPlane, test.overrideSeed);
    function.SetInt(call, "Box / Plane Mode", test.mode);
    function.SetBool(call, "Surface Only", test.surfaceOnly);
    if (test.evaluationType != 0) {
        function.SetInt(call, "Evaluation Type", test.evaluationType);
    }

    SlFinishCall(function, call);
}

// 분포 성질이다(기대값 식과 따로): 점은 상자(Plane은 사각형, z = 0) 안이고, 겉면 경우는 어느 축에서
// 면까지 거리가 두께 이하이며 법선은 그 축 단위 벡터다. 부피 경우 법선은 (2 × 비율 − 1)의 가장 큰
// 성분 하나만 남긴 값이라(Box 함수 그대로 — 정규화하지 않음) 길이 1 이하다. 어느 경우든 0이 아닌
// 성분은 하나 이하다.
void SlBoxProperties(const SlBoxCase& test, const VmVec3& vector, const VmVec3& normal) noexcept {
    if (test.mode == SlPlaneMode) {
        const float largest = VmMax(ShapeAbs(test.planeSize[0]), ShapeAbs(test.planeSize[1]));
        const float tolerance = largest * SlBoundTolerance;
        for (usize axis = 0; axis < SlVector2Lanes; ++axis) {
            // 음수 크기는 사각형이 중심점 반대쪽으로 뒤집힌다.
            const float start = -test.planeSize[axis] * test.planeMidpoint[axis];
            const float end = start + test.planeSize[axis];
            CHECK(vector.v[axis] >= VmMin(start, end) - tolerance);
            CHECK(vector.v[axis] <= VmMax(start, end) + tolerance);
        }

        CHECK(vector.v[2] == 0.0f);
        CHECK(SlSameVector(normal, ShapeAxisZ));
        return;
    }

    const BoxCase box = SlBoxFunctionCase(test);
    const float largest = VmMax(VmMax(box.size.v[0], box.size.v[1]), box.size.v[2]);
    const float tolerance = largest * SlBoundTolerance;
    float nearest = largest;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float low = -box.size.v[axis] * box.midpoint.v[axis];
        const float high = low + box.size.v[axis];
        CHECK(vector.v[axis] >= low - tolerance);
        CHECK(vector.v[axis] <= high + tolerance);
        nearest = VmMin(nearest, VmMin(vector.v[axis] - low, high - vector.v[axis]));
    }

    const float unit = SlLength(normal);
    CHECK(unit <= SlRadiusSlack);
    if (test.surfaceOnly) {
        CHECK(unit >= 1.0f / SlRadiusSlack);
        CHECK(nearest <= box.thickness + tolerance);
    }

    usize nonzero = 0;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        nonzero += normal.v[axis] != 0.0f ? 1 : 0;
    }

    CHECK(nonzero <= 1);
}

void SlBoxCheck(const SlBoxCase& test, VmVec3* vectors = nullptr) noexcept {
    SlCheck([&](BenchFunctionEmitter& function) { SlBoxBuild(function, test); },
            [&](usize row, FunctionProbes&) { return SlBoxOf(test, row); },
            [&](BenchExecution&, usize, const VmVec3& vector, const VmVec3& normal, const VmVec3&) {
                SlBoxProperties(test, vector, normal);
            },
            vectors);
}

SlBoxCase SlSurfaceCase() noexcept {
    SlBoxCase test;
    test.surfaceOnly = true;
    test.boxSize = VmVec3{{100.0f, 60.0f, 30.0f}};
    test.bandThickness = 10.0f;
    return test;
}

// seed: Override 거짓이면 Random Seed 값은 쓰지 않고(G와 같다), Override 참이면 그 seed로 바뀐다.
void SlBoxSeedCheck(SlBoxCase test) noexcept {
    VmVec3 emitter[BenchRows];
    SlBoxCheck(test, emitter);
    CHECK(SlRowsDistinct(emitter));
    test.randomSeed = 77;
    VmVec3 ignored[BenchRows];
    SlBoxCheck(test, ignored);
    CHECK(SlRunsSame(emitter, ignored));
    test.overrideSeed = true;
    VmVec3 overridden[BenchRows];
    SlBoxCheck(test, overridden);
    CHECK(SlRunsDiffer(emitter, overridden));
}

} // namespace

// Box 부피 기본값(크기 100, 중심점 0.5 — 원점 중심, 두께 0)과 행마다 다른 점.
TEST(PlumeCook_ShapeLocationBoxVolume) {
    SlBoxCase test;
    VmVec3 vectors[BenchRows];
    SlBoxCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Box 입력: 축마다 다른 크기와 중심점(0·0.25·1 — 끝에 붙은 상자), Override Seed.
TEST(PlumeCook_ShapeLocationBoxInputs) {
    SlBoxCase test;
    test.boxSize = VmVec3{{40.0f, 80.0f, 120.0f}};
    test.boxMidpoint = VmVec3{{0.0f, 0.25f, 1.0f}};
    test.overrideSeed = true;
    test.randomSeed = 9;
    SlBoxCheck(test);
}

// Box 부피에도 Band × Expansion Mode가 크기에 더해진다(Outside 10 → 크기 + 20).
TEST(PlumeCook_ShapeLocationBoxVolumeExpansion) {
    SlBoxCase test;
    test.bandThickness = 10.0f;
    test.expansionMode = SlExpansionOutside;
    SlBoxCheck(test);
}

// Box 겉면(Surface Only static 전파): 판 셋 넓이 비례 고르기, 두께 10.
TEST(PlumeCook_ShapeLocationBoxSurface) {
    VmVec3 vectors[BenchRows];
    SlBoxCheck(SlSurfaceCase(), vectors);
    CHECK(SlRowsDistinct(vectors));
}

// 겉면 두께 0(기본값): 판이 두께 없는 면이 된다.
TEST(PlumeCook_ShapeLocationBoxSurfaceZeroBand) {
    SlBoxCase test;
    test.surfaceOnly = true;
    SlBoxCheck(test);
}

// Expansion Mode 셋: Inside(크기 그대로)·Centered(+ Band)·Outside(+ 2 × Band) — 크기가 달라 점도
// 다르다.
TEST(PlumeCook_ShapeLocationBoxExpansionModes) {
    SlBoxCase test = SlSurfaceCase();
    VmVec3 inside[BenchRows];
    SlBoxCheck(test, inside);
    test.expansionMode = SlExpansionCentered;
    VmVec3 centered[BenchRows];
    SlBoxCheck(test, centered);
    test.expansionMode = SlExpansionOutside;
    VmVec3 outside[BenchRows];
    SlBoxCheck(test, outside);
    CHECK(SlRunsDiffer(inside, centered));
    CHECK(SlRunsDiffer(centered, outside));
}

// 두께는 [0, max(크기) × 0.5]로 자른다(200 → 50 — 옆 판 넓이가 0이라 위아래 판만, −5 → 0).
TEST(PlumeCook_ShapeLocationBoxBandClamp) {
    SlBoxCase test;
    test.surfaceOnly = true;
    test.bandThickness = 200.0f;
    SlBoxCheck(test);
    test.bandThickness = -5.0f;
    SlBoxCheck(test);
}

// 음수 두께는 크기를 줄인다(Outside −5 → 90·두께 0, Centered −5 → 95). 겉면 점은 면 위다.
TEST(PlumeCook_ShapeLocationBoxNegativeBand) {
    SlBoxCase test;
    test.surfaceOnly = true;
    test.bandThickness = -5.0f;
    for (const int32 mode : {SlExpansionCentered, SlExpansionOutside}) {
        test.expansionMode = mode;
        SlBoxCheck(test);
    }
}

// Centered 200: 크기 300으로 늘어난 뒤 두께가 max × 0.5 = 150으로 잘린다.
TEST(PlumeCook_ShapeLocationBoxCenteredClamp) {
    SlBoxCase test;
    test.surfaceOnly = true;
    test.bandThickness = 200.0f;
    test.expansionMode = SlExpansionCentered;
    SlBoxCheck(test);
}

// 크기 성분 0: 부피 법선의 비율 나누기가 보호돼 0이 된다(그 축 성분은 0).
TEST(PlumeCook_ShapeLocationBoxZeroSizeAxis) {
    SlBoxCase test;
    test.boxSize = VmVec3{{100.0f, 0.0f, 50.0f}};
    SlBoxCheck(test);
}

// Normalize Band Thickness는 생성 그래프에서 결과를 쓰지 않는다(UE 그래프 그대로 — 기본값 참과
// 거짓의 값이 같다).
TEST(PlumeCook_ShapeLocationBoxNormalizeBandUnused) {
    SlBoxCase test = SlSurfaceCase();
    VmVec3 normalized[BenchRows];
    SlBoxCheck(test, normalized);
    test.normalizeBand = false;
    VmVec3 plain[BenchRows];
    SlBoxCheck(test, plain);
    CHECK(SlRunsSame(normalized, plain));
}

// 모듈 static Evaluation Type(Every Frame 1)은 Box·Plane 난수 호출에 전파되지 않는다(호출 핀 저장
// 값 0 — 전파되면 s2가 TickCount라 값이 갈린다).
TEST(PlumeCook_ShapeLocationBoxEvaluationTypeUnused) {
    for (const int32 mode : {SlBoxMode, SlPlaneMode}) {
        SlBoxCase test = SlSurfaceCase();
        test.mode = mode;
        VmVec3 spawnOnly[BenchRows];
        SlBoxCheck(test, spawnOnly);
        test.evaluationType = 1;
        VmVec3 everyFrame[BenchRows];
        SlBoxCheck(test, everyFrame);
        CHECK(SlRunsSame(spawnOnly, everyFrame));
    }
}

// Box seed: 부피·겉면(겉면은 호출 둘 — Translator.CallID 0·1).
TEST(PlumeCook_ShapeLocationBoxSeeds) {
    SlBoxSeedCheck(SlBoxCase());
    SlBoxSeedCheck(SlSurfaceCase());
}

// Plane 기본값(크기 100, 중심점 0.5)과 행마다 다른 점.
TEST(PlumeCook_ShapeLocationPlane) {
    SlBoxCase test;
    test.mode = SlPlaneMode;
    VmVec3 vectors[BenchRows];
    SlBoxCheck(test, vectors);
    CHECK(SlRowsDistinct(vectors));
}

// Plane 입력: 크기 (30, 70), 중심점 (0, 1), Box 입력과 Surface Only는 쓰지 않는다.
TEST(PlumeCook_ShapeLocationPlaneInputs) {
    SlBoxCase test;
    test.mode = SlPlaneMode;
    test.planeSize[0] = 30.0f;
    test.planeSize[1] = 70.0f;
    test.planeMidpoint[0] = 0.0f;
    test.planeMidpoint[1] = 1.0f;
    VmVec3 plain[BenchRows];
    SlBoxCheck(test, plain);
    test.surfaceOnly = true;
    test.boxSize = VmVec3{{5.0f, 6.0f, 7.0f}};
    test.bandThickness = 3.0f;
    VmVec3 boxInputs[BenchRows];
    SlBoxCheck(test, boxInputs);
    CHECK(SlRunsSame(plain, boxInputs));
}

// Plane 음수 크기: Madd(크기, −중심점, r)를 그대로 따른다(사각형이 뒤집힌다).
TEST(PlumeCook_ShapeLocationPlaneNegativeSize) {
    SlBoxCase test;
    test.mode = SlPlaneMode;
    test.planeSize[0] = -40.0f;
    test.planeSize[1] = 25.0f;
    test.planeMidpoint[0] = 0.25f;
    SlBoxCheck(test);
}

// Plane seed.
TEST(PlumeCook_ShapeLocationPlaneSeeds) {
    SlBoxCase test;
    test.mode = SlPlaneMode;
    SlBoxSeedCheck(test);
}

} // namespace rocks::plume_cook_test
