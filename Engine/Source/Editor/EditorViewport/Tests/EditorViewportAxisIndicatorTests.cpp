#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorViewport/EditorViewportAxisIndicator.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>

// 편집 viewport 축 표시 시험이다(Docs/Design/RocksStrata 37.14절 6·7): 기본 원근 카메라와 Top의 축
// 화면 방향, 작은 요소는 그리지 않음, 원점 칸 자리·색.

using namespace rocks;

namespace editor_viewport_axis_indicator_tests_file {

using editor::EditorViewportAxisMinElementSize;
using editor::EditorViewportAxisOriginInset;
using editor::EditorViewportAxisScreenVectors;
using editor::EditorViewportCamera;
using editor::EditorViewportType;
using editor::PaintEditorViewportAxisIndicator;

namespace {

constexpr float AxisTolerance = 1.0e-5f;

bool NearAxis(Vec2 value, Vec2 expected, float tolerance = AxisTolerance) noexcept {
    return math::Abs(value.x - expected.x) <= tolerance &&
           math::Abs(value.y - expected.y) <= tolerance;
}

float LengthOf(Vec2 value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y);
}

} // namespace

TEST(EditorViewport_AxisScreenVectorsPerspective) {
    // 기본 원근(pitch −15, yaw −90 — −Y를 본다): X는 오른쪽, Z는 거의 위, Y는 카메라 쪽이라 짧게
    // 아래로 보인다.
    const EditorViewportCamera camera;
    Vec2 axes[3];
    EditorViewportAxisScreenVectors(camera.ViewRotation(), axes);
    CHECK(NearAxis(axes[0], Vec2{1.0f, 0.0f}));
    const float pitch = math::DegreesToRadians(15.0f);
    CHECK(NearAxis(axes[2], Vec2{0.0f, -math::Cos(pitch)}, 1.0e-4f));
    CHECK(NearAxis(axes[1], Vec2{0.0f, math::Sin(pitch)}, 1.0e-4f));
}

TEST(EditorViewport_AxisScreenVectorsTop) {
    // Top(오른쪽 −Y, 위 −X): X는 아래, Y는 왼쪽, Z는 화면에 수직이라 길이 0이다.
    EditorViewportCamera camera;
    camera.type = EditorViewportType::Top;
    Vec2 axes[3];
    EditorViewportAxisScreenVectors(camera.ViewRotation(), axes);
    CHECK(NearAxis(axes[0], Vec2{0.0f, 1.0f}));
    CHECK(NearAxis(axes[1], Vec2{-1.0f, 0.0f}));
    CHECK(LengthOf(axes[2]) < AxisTolerance);
}

TEST(EditorViewport_AxisIndicatorSkipsSmallElements) {
    SystemAllocator allocator;
    ui::PaintList list(allocator);
    const EditorViewportCamera camera;
    const ui::Geometry small = ui::Geometry::Root(
        Vec2{EditorViewportAxisMinElementSize - 1.0f, 400.0f}, ui::AffineTransform2D{});
    REQUIRE(PaintEditorViewportAxisIndicator(list, small, camera.ViewRotation(), 0));
    CHECK(list.Boxes().IsEmpty());
}

TEST(EditorViewport_AxisIndicatorOriginTiles) {
    // 원점 칸은 마지막 상자 둘이다: 바깥 4×4(0.05)·안 2×2(0.2), 왼쪽에서·아래에서 45 지점 중심.
    SystemAllocator allocator;
    ui::PaintList list(allocator);
    const EditorViewportCamera camera;
    const Vec2 size{640.0f, 360.0f};
    const ui::Geometry root = ui::Geometry::Root(size, ui::AffineTransform2D{});
    REQUIRE(PaintEditorViewportAxisIndicator(list, root, camera.ViewRotation(), 3));
    const Span<const ui::PaintBox> boxes = list.Boxes();
    REQUIRE(boxes.Size() >= 2);
    const ui::PaintBox& outer = boxes[boxes.Size() - 2];
    const ui::PaintBox& inner = boxes[boxes.Size() - 1];
    const Vec2 origin{EditorViewportAxisOriginInset, size.y - EditorViewportAxisOriginInset};
    CHECK(NearAxis(outer.geometry.size, Vec2{4.0f, 4.0f}));
    CHECK(NearAxis(inner.geometry.size, Vec2{2.0f, 2.0f}));
    CHECK(NearAxis(Vec2{outer.geometry.render.tx, outer.geometry.render.ty},
                   origin - Vec2{2.0f, 2.0f}));
    CHECK(NearAxis(Vec2{inner.geometry.render.tx, inner.geometry.render.ty},
                   origin - Vec2{1.0f, 1.0f}));
    CHECK(math::Abs(outer.color.r - 0.05f) <= AxisTolerance);
    CHECK(math::Abs(inner.color.r - 0.2f) <= AxisTolerance);
    CHECK(outer.layer == 3);
    CHECK(inner.layer == 3);
}

} // namespace editor_viewport_axis_indicator_tests_file
