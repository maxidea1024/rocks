#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportGrid.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 편집 viewport 바닥 격자 시험이다(Docs/Design/RocksStrata 37.14절 3·7): 원근 간격 단계, 직교 간격,
// 원근 선(z = 0·알파·축 색·단계 겹침 없음·수 상한), 직교 Top 선(z = 0·원점 축선 색·화면 덮음),
// 잘못된 입력 거절.

using namespace rocks;

namespace editor_viewport_grid_tests_file {

using editor::AppendEditorViewportGrid;
using editor::EditorViewportCamera;
using editor::EditorViewportGridHalfLines;
using editor::EditorViewportGridSegments;
using editor::EditorViewportGridTiers;
using editor::EditorViewportOrthoGridSpacing;
using editor::EditorViewportPerspectiveGridSpacing;
using editor::EditorViewportType;
using editor::SceneViewElements;

namespace {

constexpr IntVec2 GridTestSize{800, 600};

uint8 ColorR(uint32 color) noexcept {
    return static_cast<uint8>(color & 0xFFu);
}

uint8 ColorG(uint32 color) noexcept {
    return static_cast<uint8>((color >> 8) & 0xFFu);
}

uint8 ColorB(uint32 color) noexcept {
    return static_cast<uint8>((color >> 16) & 0xFFu);
}

uint8 ColorA(uint32 color) noexcept {
    return static_cast<uint8>(color >> 24);
}

bool IsGray(uint32 color) noexcept {
    return ColorR(color) == ColorG(color) && ColorG(color) == ColorB(color);
}

} // namespace

TEST(EditorViewport_GridPerspectiveSpacing) {
    // 1 m부터 높이가 간격의 100배에 이르면 10배로 오른다.
    CHECK(EditorViewportPerspectiveGridSpacing(0.0) == 100.0);
    CHECK(EditorViewportPerspectiveGridSpacing(512.0) == 100.0);
    CHECK(EditorViewportPerspectiveGridSpacing(9999.0) == 100.0);
    CHECK(EditorViewportPerspectiveGridSpacing(10000.0) == 1000.0);
    CHECK(EditorViewportPerspectiveGridSpacing(-10000.0) == 1000.0);
    CHECK(EditorViewportPerspectiveGridSpacing(100000.0) == 10000.0);
    // 유한하지 않으면 기본 간격이다.
    CHECK(EditorViewportPerspectiveGridSpacing(platform::PlatformMath::Infinity<double>()) ==
          100.0);
    CHECK(EditorViewportPerspectiveGridSpacing(platform::PlatformMath::QuietNaN<double>()) ==
          100.0);
}

TEST(EditorViewport_GridOrthoSpacing) {
    // 가는 선 사이가 8 px 이상이 되는 가장 작은 10의 거듭제곱이다.
    CHECK(EditorViewportOrthoGridSpacing(0.01) == 1.0);
    CHECK(EditorViewportOrthoGridSpacing(1.25) == 10.0);
    CHECK(EditorViewportOrthoGridSpacing(1.3) == 100.0);
    // 기본 직교 확대(10000 ÷ 7500 cm/px)에서 1 m다.
    const EditorViewportCamera camera;
    CHECK(EditorViewportOrthoGridSpacing(camera.OrthoUnitsPerPixel()) == 100.0);
}

TEST(EditorViewport_GridPerspectiveLines) {
    SystemAllocator allocator;
    SceneViewElements elements(allocator);
    const EditorViewportCamera camera;
    REQUIRE(AppendEditorViewportGrid(camera, GridTestSize, elements));
    CHECK(elements.Lines(render::RenderDepthGroup::Foreground).IsEmpty());
    const Span<const render::RenderSimpleLine> lines =
        elements.Lines(render::RenderDepthGroup::World);
    REQUIRE(!lines.IsEmpty());

    // 단계마다 지름 선 (2 × 50 + 1) × 2방향을 32조각으로 나눈 수를 넘지 않는다.
    const usize upper = static_cast<usize>(EditorViewportGridHalfLines * 2 + 1) * 2 *
                            EditorViewportGridSegments * EditorViewportGridTiers +
                        2 * EditorViewportGridSegments;
    CHECK(lines.Size() <= upper);

    usize xAxis = 0;
    usize yAxis = 0;
    bool flat = true;
    bool visible = true;
    bool axisAligned = true;
    for (const render::RenderSimpleLine& line : lines) {
        flat = flat && line.start.z == 0.0 && line.end.z == 0.0;
        visible = visible && ColorA(line.color) > 0;
        axisAligned = axisAligned && (line.start.x == line.end.x || line.start.y == line.end.y);
        if (IsGray(line.color)) {
            // 회색 선은 원점을 지나지 않는다(축선이 따로 그린다).
            CHECK(!(line.start.y == 0.0 && line.end.y == 0.0));
            CHECK(!(line.start.x == 0.0 && line.end.x == 0.0));
            continue;
        }

        // 축선은 UE 원근 약화 색이다(y = 0은 X 빨강, x = 0은 Y 초록).
        if (line.start.y == 0.0 && line.end.y == 0.0) {
            CHECK(ColorR(line.color) == 134 && ColorG(line.color) == 73 &&
                  ColorB(line.color) == 69);
            ++xAxis;
        } else {
            CHECK(line.start.x == 0.0 && line.end.x == 0.0);
            CHECK(ColorR(line.color) == 89 && ColorG(line.color) == 117 &&
                  ColorB(line.color) == 69);
            ++yAxis;
        }
    }

    CHECK(flat);
    CHECK(visible);
    CHECK(axisAligned);
    CHECK(xAxis > 0 && xAxis <= EditorViewportGridSegments);
    CHECK(yAxis > 0 && yAxis <= EditorViewportGridSegments);

    // 단계 사이 겹침이 없다 — 10 m·100 m 선은 굵은 단계 하나만 그린다(두 단계가 그리면 조각이
    // 32를 넘는다).
    usize tenMeter = 0;
    usize hundredMeter = 0;
    for (const render::RenderSimpleLine& line : lines) {
        if (line.start.x == 1000.0 && line.end.x == 1000.0) {
            ++tenMeter;
        }

        if (line.start.x == 10000.0 && line.end.x == 10000.0) {
            ++hundredMeter;
        }
    }

    CHECK(tenMeter > 0 && tenMeter <= EditorViewportGridSegments);
    CHECK(hundredMeter > 0 && hundredMeter <= EditorViewportGridSegments);
}

TEST(EditorViewport_GridPerspectiveFollowsCamera) {
    // 카메라 바로 아래가 중심이다 — 멀리 옮겨도 선이 카메라 둘레에 있다.
    SystemAllocator allocator;
    SceneViewElements elements(allocator);
    EditorViewportCamera camera;
    camera.perspective.location = Vec3d(123456.0, -654321.0, 500.0);
    REQUIRE(AppendEditorViewportGrid(camera, GridTestSize, elements));
    // 가장 굵은 단계(100 m 간격) 반경 + 한 간격(5.1 km)이다 — 원점 중심이면 Y가 6.5 km 밖이라
    // 걸린다.
    constexpr double coarsest = 10000.0;
    const double reach = coarsest * EditorViewportGridHalfLines + coarsest;
    for (const render::RenderSimpleLine& line : elements.Lines(render::RenderDepthGroup::World)) {
        if (!IsGray(line.color)) {
            continue;
        }

        CHECK(math::Abs(line.start.x - camera.perspective.location.x) <= reach);
        CHECK(math::Abs(line.start.y - camera.perspective.location.y) <= reach);
    }
}

TEST(EditorViewport_GridOrthoTopLines) {
    SystemAllocator allocator;
    SceneViewElements elements(allocator);
    EditorViewportCamera camera;
    camera.type = EditorViewportType::Top;
    REQUIRE(AppendEditorViewportGrid(camera, GridTestSize, elements));
    const Span<const render::RenderSimpleLine> lines =
        elements.Lines(render::RenderDepthGroup::World);
    REQUIRE(!lines.IsEmpty());

    // Top 평면은 z = 0이고 화면(800 × 600 px × 4/3 cm)을 덮는다 — 1 m 간격이면 방향마다 선이
    // 화면 폭 ÷ 간격 정도다.
    const double halfWidth = camera.OrthoUnitsPerPixel() * GridTestSize.x * 0.5;
    const double halfHeight = camera.OrthoUnitsPerPixel() * GridTestSize.y * 0.5;
    usize red = 0;
    usize green = 0;
    double minX = 0.0;
    double maxX = 0.0;
    double minY = 0.0;
    double maxY = 0.0;
    for (const render::RenderSimpleLine& line : lines) {
        CHECK(line.start.z == 0.0 && line.end.z == 0.0);
        CHECK(ColorA(line.color) > 0);
        minX = math::Min(minX, math::Min(line.start.x, line.end.x));
        maxX = math::Max(maxX, math::Max(line.start.x, line.end.x));
        minY = math::Min(minY, math::Min(line.start.y, line.end.y));
        maxY = math::Max(maxY, math::Max(line.start.y, line.end.y));
        if (IsGray(line.color)) {
            continue;
        }

        // 축선은 축 색 그대로다(X 방향 선 = 빨강, Y 방향 선 = 초록).
        if (line.start.y == 0.0 && line.end.y == 0.0) {
            CHECK(ColorR(line.color) == 203 && ColorG(line.color) == 38 && ColorB(line.color) == 0);
            ++red;
        } else {
            CHECK(line.start.x == 0.0 && line.end.x == 0.0);
            CHECK(ColorR(line.color) == 103 && ColorG(line.color) == 169 &&
                  ColorB(line.color) == 0);
            ++green;
        }
    }

    CHECK(red == 1);
    CHECK(green == 1);
    // Top은 화면 위가 −X, 오른쪽이 −Y다 — 어느 쪽이든 두 축 모두 반 화면 이상 덮는다.
    const double cover = math::Min(halfWidth, halfHeight);
    CHECK(minX <= -cover && maxX >= cover);
    CHECK(minY <= -cover && maxY >= cover);
    // 방향마다 선 수는 화면 픽셀 ÷ 8 + 3 이하다.
    const usize limit = static_cast<usize>(math::Max(GridTestSize.x, GridTestSize.y) / 8 + 3) * 2;
    CHECK(lines.Size() <= limit);
}

TEST(EditorViewport_GridRejectsBadInput) {
    SystemAllocator allocator;
    SceneViewElements elements(allocator);
    EditorViewportCamera camera;
    CHECK(AppendEditorViewportGrid(camera, IntVec2(0, 600), elements).Error() ==
          ErrorCode::InvalidArgument);
    camera.perspective.location.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(AppendEditorViewportGrid(camera, GridTestSize, elements).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(elements.IsEmpty());
}

} // namespace editor_viewport_grid_tests_file
