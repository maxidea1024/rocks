// 칠하기 식과 설정 값의 시험이다(Docs/Design/Terrain 8.10.2절 — 에디터 데이터 빌드).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Paint/TerrainPaint.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_paint_tests_file {

namespace {

constexpr float PaintGamma = 2.2f;

} // namespace

TEST(Terrain_PaintAmounts) {
    CHECK(math::Abs(TerrainPaint::Strength(0.3f, PaintGamma) - 0.07074f) < 0.0001f);
    CHECK(TerrainPaint::Strength(1.0f, PaintGamma) == 1.0f);
    CHECK(TerrainPaint::Strength(0.0f, PaintGamma) == 0.0f);
    CHECK(TerrainPaint::Strength(-1.0f, PaintGamma) == 0.0f);

    CHECK(TerrainPaint::Amount(1.0f, 0.1f) == 26);
    CHECK(TerrainPaint::Amount(0.5f, 0.1f) == 13);
    // 아무리 약해도 붓 값이 1인 곳은 1씩 움직인다.
    CHECK(TerrainPaint::Amount(1.0f, 1.0e-6f) == 1);
    CHECK(TerrainPaint::Amount(0.4f, 1.0e-6f) == 0);
    // 아주 큰 세기도 정수를 넘지 않는다.
    CHECK(TerrainPaint::Amount(1.0f, 1.0e20f) == TerrainPaint::MaxWeight);
}

TEST(Terrain_PaintRaiseAndLower) {
    CHECK(TerrainPaint::Raise(100, 100, 30) == 130);
    CHECK(TerrainPaint::Raise(250, 250, 30) == 255);
    CHECK(TerrainPaint::Raise(100, 160, 30) == 160);
    CHECK(TerrainPaint::Lower(100, 100, 30) == 70);
    CHECK(TerrainPaint::Lower(20, 20, 30) == 0);
    CHECK(TerrainPaint::Lower(100, 40, 30) == 40);
}

// 약한 세기로도 위와 아래 어느 쪽에서든 목표에 닿고 지나치지 않는다.
TEST(Terrain_PaintApproachReachesTarget) {
    CHECK(TerrainPaint::TargetWeight(0.5f) == 127);
    CHECK(TerrainPaint::TargetWeight(1.0f) == 255);
    CHECK(TerrainPaint::TargetWeight(7.0f) == 255);
    CHECK(TerrainPaint::TargetWeight(0.0f) == 0);

    const uint8 target = TerrainPaint::TargetWeight(0.5f);
    for (const uint8 start : {uint8{0}, uint8{255}}) {
        uint8 weight = start;
        for (int32 step = 0; step < TerrainPaint::MaxWeight; ++step) {
            const uint8 next = TerrainPaint::Approach(weight, target, 0.01f);
            CHECK(next == weight ? weight == target : (next < weight) == (start > target));
            weight = next;
        }

        CHECK(weight == target);
        // float에 남지 않을 만큼 약해도 1은 움직이고, 0이면 그대로다.
        const int32 step = start > target ? -1 : 1;
        CHECK(TerrainPaint::Approach(200, step > 0 ? 255 : 0, 1.0e-9f) == 200 + step);
        CHECK(TerrainPaint::Approach(start, target, 0.0f) == start);
    }

    CHECK(TerrainPaint::Approach(10, 200, 5.0f) == 200);
    CHECK(TerrainPaint::Approach(10, 200, 0.0f) == 10);
}

TEST(Terrain_PaintNoiseFormula) {
    CHECK(TerrainPaint::AddNoise(100, 0.5f, 40.0f, TerrainNoiseMode::Both) == 120);
    CHECK(TerrainPaint::AddNoise(100, -0.5f, 40.0f, TerrainNoiseMode::Both) == 80);
    CHECK(TerrainPaint::AddNoise(100, -1.0f, 40.0f, TerrainNoiseMode::Add) == 100);
    CHECK(TerrainPaint::AddNoise(100, 1.0f, 40.0f, TerrainNoiseMode::Subtract) == 100);
    CHECK(TerrainPaint::AddNoise(250, 1.0f, 40.0f, TerrainNoiseMode::Both) == 255);
    CHECK(TerrainPaint::AddNoise(10, -1.0f, 40.0f, TerrainNoiseMode::Both) == 0);

    // 잡음 0은 가운데(127.5)이고 목표 값을 곱한다.
    CHECK(TerrainPaint::ApproachNoise(0, 0.0f, 1.0f, 1.0f, TerrainNoiseMode::Both) == 128);
    CHECK(TerrainPaint::ApproachNoise(0, 0.0f, 0.5f, 1.0f, TerrainNoiseMode::Both) == 64);
    CHECK(TerrainPaint::ApproachNoise(200, 0.0f, 1.0f, 1.0f, TerrainNoiseMode::Add) == 200);
    CHECK(TerrainPaint::ApproachNoise(50, 0.0f, 1.0f, 1.0f, TerrainNoiseMode::Subtract) == 50);
    // Subtract는 1에서 모자란 목표의 절반을 더한다: 63.75 + 63.75.
    CHECK(TerrainPaint::ApproachNoise(255, 0.0f, 0.5f, 1.0f, TerrainNoiseMode::Subtract) == 128);
    CHECK(TerrainPaint::ApproachNoise(100, 0.0f, 1.0f, 0.0f, TerrainNoiseMode::Both) == 100);
}

TEST(Terrain_PaintValues) {
    TerrainSculptValues shared;
    shared.noiseScale = 77.0f;
    TerrainPaintValues paint;
    paint.strength = 0.7f;
    paint.brushRadius = 321.0f;
    paint.brushFalloff = 0.25f;
    const TerrainSculptValues brush = paint.BrushValues(shared);
    CHECK(brush.strength == 0.7f);
    CHECK(brush.brushRadius == 321.0f);
    CHECK(brush.brushFalloff == 0.25f);
    CHECK(brush.noiseScale == 77.0f);

    struct Exclusive {
        TerrainExclusivePaintMode mode;
        bool withoutCtrl;
        bool withCtrl;
    };

    const Exclusive cases[] = {{TerrainExclusivePaintMode::RequiresCtrl, false, true},
                               {TerrainExclusivePaintMode::RequiresNoCtrl, true, false},
                               {TerrainExclusivePaintMode::Always, true, true},
                               {TerrainExclusivePaintMode::Never, false, false}};
    for (const Exclusive& entry : cases) {
        paint.exclusiveMode = entry.mode;
        CHECK(paint.IsExclusive(false) == entry.withoutCtrl);
        CHECK(paint.IsExclusive(true) == entry.withCtrl);
    }

    CHECK(paint.IsValid());
    TerrainPaintValues broken = paint;
    broken.strength = platform::PlatformMath::Infinity<float>();
    CHECK(!broken.IsValid());
    broken = paint;
    broken.targetValue = -0.5f;
    CHECK(!broken.IsValid());
    broken = paint;
    broken.brushFalloff = 1.5f;
    CHECK(!broken.IsValid());
    broken.strength = 99.0f;
    broken.targetValue = 99.0f;
    broken.brushRadius = 0.0f;
    const TerrainPaintValues clamped = broken.Clamped();
    CHECK(clamped.IsValid());
    CHECK(clamped.strength == TerrainSculptValues::MaxStrength);
    CHECK(clamped.targetValue == TerrainPaintValues::MaxTargetValue);
    CHECK(clamped.brushRadius == TerrainSculptValues::MinBrushRadius);
    CHECK(clamped.brushFalloff == 1.0f);
}

} // namespace rocks::test::terrain_paint_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
