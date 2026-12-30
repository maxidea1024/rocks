// 원형 붓 시험이다(Docs/Design/Terrain 8.9.2절 — 에디터 데이터 빌드): 모양 넷의 값, 자리 줄이기,
// 겹친 자리, 지형 끝에서 자르기, 잘못된 입력, 선택 영역 mask.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Brush/TerrainCircleBrush.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_circle_brush_tests_file {

namespace {

constexpr float CircleRadius = 10.0f;
constexpr float CircleHalf = 0.5f;
constexpr float CircleTolerance = 1.0e-5f;
constexpr IntRect CircleExtent{IntVec2(0, 0), IntVec2(64, 64)};

TerrainCircleBrush CircleOf(TerrainBrushShape shape, float falloff) noexcept {
    TerrainCircleBrush circle;
    circle.radius = CircleRadius;
    circle.falloff = falloff;
    circle.shape = shape;
    return circle;
}

bool CircleNear(float value, float expected) noexcept {
    return math::Abs(value - expected) <= CircleTolerance;
}

} // namespace

// 반경 10, 감쇠 0.5: 안쪽 반경 5까지 1이고 10에서 0이다.
TEST(Terrain_CircleBrushShapes) {
    const TerrainCircleBrush linear = CircleOf(TerrainBrushShape::Linear, CircleHalf);
    const TerrainCircleBrush smooth = CircleOf(TerrainBrushShape::Smooth, CircleHalf);
    const TerrainCircleBrush spherical = CircleOf(TerrainBrushShape::Spherical, CircleHalf);
    const TerrainCircleBrush tip = CircleOf(TerrainBrushShape::Tip, CircleHalf);
    for (const TerrainCircleBrush* circle : {&linear, &smooth, &spherical, &tip}) {
        CHECK(circle->ValueAt(0.0f) == 1.0f);
        CHECK(circle->ValueAt(5.0f) == 1.0f);
        CHECK(circle->ValueAt(10.5f) == 0.0f);
    }

    CHECK(CircleNear(linear.ValueAt(6.25f), 0.75f));
    CHECK(CircleNear(linear.ValueAt(10.0f), 0.0f));
    CHECK(CircleNear(smooth.ValueAt(7.5f), 0.5f));
    CHECK(CircleNear(smooth.ValueAt(6.25f), 0.84375f));
    // 3-4-5 삼각형이다: 감쇠 구간의 0.6 자리에서 0.8이다.
    CHECK(CircleNear(spherical.ValueAt(8.0f), 0.8f));
    CHECK(CircleNear(tip.ValueAt(7.0f), 0.2f));

    // 감쇠가 없으면 가장자리까지 1이다.
    const TerrainCircleBrush hard = CircleOf(TerrainBrushShape::Smooth, 0.0f);
    CHECK(hard.ValueAt(9.99f) == 1.0f);
    CHECK(hard.ValueAt(10.0f) == 0.0f);
    CHECK(CircleOf(TerrainBrushShape::Spherical, 0.0f).ValueAt(10.0f) == 1.0f);
}

TEST(Terrain_CircleBrushBounds) {
    TerrainCircleBrush circle = CircleOf(TerrainBrushShape::Linear, 1.0f);
    circle.radius = 2.0f;
    const TerrainBrushPosition positions[] = {{Vec2d(5.5, 7.5), false}};
    TerrainBrushValues brush;
    REQUIRE(circle.Evaluate(positions, CircleExtent, brush));
    CHECK((brush.bounds == IntRect(IntVec2(3, 5), IntVec2(9, 11))));
    REQUIRE(!brush.IsEmpty());
    CHECK(CircleNear(brush.At(5, 7), 1.0f - math::Sqrt(0.5f) / 2.0f));
    CHECK(brush.At(3, 5) == 0.0f);

    // 지형의 끝에서 자른다.
    REQUIRE(circle.Evaluate(positions, IntRect(IntVec2(0, 0), IntVec2(6, 64)), brush));
    CHECK((brush.bounds == IntRect(IntVec2(3, 5), IntVec2(6, 11))));

    // 지형 밖이거나 자리가 없으면 비어 있다. 아주 먼 자리도 넘치지 않는다.
    const TerrainBrushPosition outside[] = {{Vec2d(-1.0e18, 1.0e18), false}};
    REQUIRE(circle.Evaluate(outside, CircleExtent, brush));
    CHECK(brush.IsEmpty());
    REQUIRE(circle.Evaluate({}, CircleExtent, brush));
    CHECK(brush.IsEmpty());
}

// 겹친 자리는 더하지 않고 큰 값을 쓴다. 자리가 열을 넘으면 고르게 열만 쓴다.
TEST(Terrain_CircleBrushPositions) {
    TerrainCircleBrush circle = CircleOf(TerrainBrushShape::Linear, 1.0f);
    circle.radius = 4.0f;
    const TerrainBrushPosition overlapped[] = {{Vec2d(20.0, 20.0), false},
                                               {Vec2d(22.0, 20.0), false}};
    TerrainBrushValues brush;
    REQUIRE(circle.Evaluate(overlapped, CircleExtent, brush));
    CHECK((brush.bounds == IntRect(IntVec2(16, 16), IntVec2(27, 25))));
    CHECK(brush.At(20, 20) == 1.0f);
    CHECK(brush.At(22, 20) == 1.0f);
    CHECK(CircleNear(brush.At(21, 20), 0.75f));
    CHECK(CircleNear(brush.At(19, 20), 0.75f));

    // 자리 열하나 가운데 번호 i·10/9에 없는 9번만 빠진다.
    circle.radius = 1.0f;
    constexpr usize Count = TerrainCircleBrush::MaxPositions + 1;
    constexpr usize Skipped = 9;
    TerrainBrushPosition line[Count];
    for (usize index = 0; index < Count; ++index) {
        line[index].position = Vec2d(4.0 + 5.0 * static_cast<double>(index), 8.0);
    }

    REQUIRE(circle.Evaluate(line, CircleExtent, brush));
    REQUIRE(!brush.IsEmpty());
    for (usize index = 0; index < Count; ++index) {
        const int32 x = 4 + 5 * static_cast<int32>(index);
        CHECK(brush.At(x, 8) == (index == Skipped ? 0.0f : 1.0f));
    }
}

TEST(Terrain_CircleBrushRejects) {
    const TerrainBrushPosition positions[] = {{Vec2d(5.0, 5.0), false}};
    const TerrainBrushPosition broken[] = {
        {Vec2d(5.0, 5.0), false}, {Vec2d(static_cast<double>(math::Sqrt(-1.0f)), 5.0), false}};
    TerrainBrushValues brush;
    const auto rejected = [&](const TerrainCircleBrush& circle,
                              Span<const TerrainBrushPosition> at) noexcept {
        const auto result = circle.Evaluate(at, CircleExtent, brush);
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    TerrainCircleBrush flat = CircleOf(TerrainBrushShape::Smooth, CircleHalf);
    flat.radius = 0.0f;
    CHECK(rejected(flat, positions));
    CHECK(rejected(CircleOf(TerrainBrushShape::Smooth, 1.5f), positions));
    CHECK(rejected(CircleOf(TerrainBrushShape::Smooth, -0.5f), positions));
    CHECK(rejected(CircleOf(TerrainBrushShape::Smooth, CircleHalf), broken));
}

// 선택 영역이 없으면 그대로다. 있으면 mask나 1 − mask를 곱한다.
TEST(Terrain_CircleBrushMask) {
    TerrainCircleBrush circle = CircleOf(TerrainBrushShape::Linear, 0.0f);
    circle.radius = 3.0f;
    const TerrainBrushPosition positions[] = {{Vec2d(10.0, 10.0), false}};
    TerrainSelection selection(TerrainAllocator());
    selection.Reset(7);
    TerrainBrushValues brush;
    REQUIRE(circle.Evaluate(positions, CircleExtent, brush));
    REQUIRE(brush.ApplyMask(selection, true));
    CHECK(brush.At(10, 10) == 1.0f);

    const float mask[] = {0.25f, 1.0f};
    REQUIRE(selection.WriteRegion(IntVec2(10, 10), IntVec2(11, 10), mask));
    REQUIRE(brush.ApplyMask(selection, false));
    CHECK(CircleNear(brush.At(10, 10), 0.25f));
    CHECK(CircleNear(brush.At(11, 10), 1.0f));
    CHECK(brush.At(9, 10) == 0.0f);

    REQUIRE(circle.Evaluate(positions, CircleExtent, brush));
    REQUIRE(brush.ApplyMask(selection, true));
    CHECK(CircleNear(brush.At(10, 10), 0.75f));
    CHECK(brush.At(11, 10) == 0.0f);
    CHECK(brush.At(9, 10) == 1.0f);
}

} // namespace rocks::test::terrain_circle_brush_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
