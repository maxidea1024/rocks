// 점의 값을 미리보기에 그리는 시험이다(Docs/Design/Foliage 21.12절).
#include "../../../../../../Source/Editor/GraphView/Tests/GraphViewTestShaper.h"
#include "../../PlantGraphTools/Tests/PlantSkeletonTestSupport.h"

#include <Base/Compiler.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <PlantGraphEditor/Private/Preview/PlantPointPicking.h>
#include <PlantGraphEditor/Private/Preview/PlantValueLayer.h>
#include <PlantGraphEditor/Private/Preview/PlantValueText.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::plant_value_layer_file {

namespace {

using namespace rocks::plant;
using plant_skeleton::TestAllocator;

constexpr IntVec2 ViewSize{800, 600};

// 원점에서 +X를 본다.
Optional<editor::EditorViewportProjection> LookForward() noexcept {
    editor::EditorViewportCamera camera;
    camera.perspective = {};
    return editor::EditorViewportProjection::Make(camera, ViewSize);
}

PlantPreviewLine EndingAt(float x, float y, float z) noexcept {
    return {.start = Vec3(x, y, z - 1.0f), .end = Vec3(x, y, z)};
}

PlantPreviewValues Radius(float amount) noexcept {
    PlantPreviewValues values;
    values.amounts[static_cast<usize>(PlantPreviewValue::Radius)] = amount;
    return values;
}

} // namespace

TEST(PlantValue_PicksTheNearestPointsInView) {
    const auto projection = LookForward();
    REQUIRE(projection.HasValue());
    // 둘째는 눈의 뒤이고 넷째는 화면 밖이다.
    const PlantPreviewLine lines[] = {EndingAt(300.0f, 0.0f, 0.0f), EndingAt(-100.0f, 0.0f, 0.0f),
                                      EndingAt(100.0f, 0.0f, 0.0f), EndingAt(10.0f, 900.0f, 0.0f),
                                      EndingAt(200.0f, 5.0f, 0.0f)};
    Array<PlantPickedPoint> points(TestAllocator());
    auto inView = PickPlantPoints(lines, *projection, 2, points);
    REQUIRE(inView && points.Size() == 2);
    CHECK(inView.Value() == 3);
    CHECK(points[0].line == 2 && points[1].line == 4);
    CHECK(points[0].pixel.x == 400.0 && points[0].pixel.y == 300.0);

    inView = PickPlantPoints(lines, *projection, 9, points);
    REQUIRE(inView && points.Size() == 3);
    CHECK(points[0].line == 0 && points[1].line == 2 && points[2].line == 4);

    // 하나도 고르지 않아도 센다.
    inView = PickPlantPoints(lines, *projection, 0, points);
    REQUIRE(inView);
    CHECK(inView.Value() == 3 && points.IsEmpty());
}

TEST(PlantValue_RangeClampsTheShare) {
    const PlantValueRange range{.least = 2.0f, .most = 6.0f};
    CHECK(range.ShareOf(4.0f) == 0.5f);
    CHECK(range.ShareOf(1.0f) == 0.0f && range.ShareOf(9.0f) == 1.0f);
    CHECK((PlantValueRange{.least = 3.0f, .most = 3.0f}).ShareOf(3.0f) == 0.0f);
}

TEST(PlantValue_TextKeepsTheDigits) {
    CHECK(PlantValueText(1.5f, PlantValueDigits(PlantPreviewValue::Radius)).SourcePattern() ==
          "1.50");
    CHECK(PlantValueText(12.0f, PlantValueDigits(PlantPreviewValue::Age)).SourcePattern() == "12");
    CHECK(PlantValueText(0.25f, PlantValueDigits(PlantPreviewValue::Light)).SourcePattern() ==
          "0.250");
}

TEST(PlantValue_LayerDrawsWhatIsTurnedOn) {
    auto shaper =
        SharedPtr<editor::test::GraphViewTestShaper>::TryMake(TestAllocator(), TestAllocator());
    const auto projection = LookForward();
    PlantValueLayer layer(TestAllocator());
    REQUIRE(shaper && projection.HasValue());
    REQUIRE(layer.Build(SharedPtr<ui::TextShaper>(shaper.Value())));

    const PlantPreviewLine lines[] = {EndingAt(300.0f, 0.0f, 0.0f), EndingAt(200.0f, 5.0f, 0.0f)};
    const PlantPreviewValues values[] = {Radius(2.0f), Radius(0.0f)};
    PlantPreviewDirections up;
    up.axes[static_cast<usize>(PlantPreviewDirection::Growth)] = Vec3(0.0f, 0.0f, 1.0f);
    const PlantPreviewDirections directions[] = {up, PlantPreviewDirections{}};
    PlantValueFrame frame{.lines = lines,
                          .values = values,
                          .directions = directions,
                          .value = PlantPreviewValue::Radius,
                          .range = {.least = 0.0f, .most = 2.0f},
                          .height = 100.0f,
                          .projection = &*projection};
    constexpr auto Front = render::RenderDepthGroup::Foreground;
    editor::SceneViewElements out(TestAllocator());

    // 아무것도 켜지 않으면 색 막대만 있다.
    REQUIRE(layer.Draw(frame, out));
    CHECK(out.IsEmpty() && layer.InViewCount() == 0);
    CHECK(layer.Overlay()->Labels().IsEmpty() && layer.Overlay()->Bar() == frame.range);

    layer.display.hasText = true;
    REQUIRE(layer.Draw(frame, out));
    REQUIRE(layer.Overlay()->Labels().Size() == 2);
    CHECK(layer.Overlay()->Labels()[0].value == 2.0f && layer.DrawnCount() == 2);

    // 굵기가 없는 점에는 구가 없고, 굵기의 구는 실제 반지름이다.
    layer.display.hasSpheres = true;
    REQUIRE(layer.Draw(frame, out));
    REQUIRE(out.Lines(Front).Size() == 48);
    for (const render::RenderSimpleLine& line : out.Lines(Front)) {
        CHECK(math::IsNearlyEqual((line.start - Vec3d(lines[0].end)).Length(), 2.0, 1.0e-6));
        CHECK(line.color == PlantValueColor(1.0f));
    }

    // 방향이 없는 점에는 화살표가 없고, 길이는 높이의 1/50이다.
    out.Clear();
    layer.display = {.direction = PlantPreviewDirection::Growth};
    REQUIRE(layer.Draw(frame, out));
    REQUIRE(out.Lines(Front).Size() == 3);
    CHECK(out.Lines(Front)[0].start == Vec3d(300.0, 0.0, 2.0));
    CHECK(layer.Overlay()->Labels().IsEmpty());

    // 값이 없으면 막대도 글자도 없다.
    out.Clear();
    layer.display = {.hasText = true, .hasSpheres = true};
    frame.value = PlantPreviewValue::None;
    REQUIRE(layer.Draw(frame, out));
    CHECK(out.IsEmpty() && !layer.Overlay()->Bar().HasValue());
    CHECK(layer.Overlay()->Labels().IsEmpty());
}

} // namespace rocks::test::plant_value_layer_file

#endif // ROCKS_WITH_EDITOR_DATA
