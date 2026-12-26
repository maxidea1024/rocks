#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/Paint/ClothPaintDraw.h"
#include "../Private/Clothing/Paint/ClothPaintEye.h"
#include "../Private/Clothing/Paint/ClothPaintScene.h"
#include "MeshClothPaintTestSupport.h"

#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/ViewDesc.h>
#include <TestSupport/NFailAllocator.h>

// 천 칠하기 그림의 시험이다(Docs/Design/MeshEditor 14.7절 10 MX6c1): 값과 와이어프레임의 색, 앞뒤
// 판정과 Flip Normal·Cull Backface의 면·변 수, Opacity, 브러시 원 셋, 도구별 점, 시점 쪽으로 당긴
// 점의 화면 자리, 할당 실패.
namespace mesh_cloth_paint_draw_tests_file {

using namespace mesh_cloth_paint_test;
using editor::ClothPaintEye;
using editor::ClothPaintStrokeView;
using editor::ClothPaintViewRange;
using editor::SceneViewElements;
using render::RenderDepthGroup;
using render::RenderSimpleColor;

namespace {

constexpr ClothPaintViewRange PercentRange{0.0f, 100.0f};
// 판(3 × 3)의 삼각형과 변의 수다.
constexpr usize GridTriangles = 8;
constexpr usize GridEdges = 16;
// 가운데 정점에 닿은 변의 수다.
constexpr usize GridCenterEdges = 6;
constexpr usize BrushSides = 128;
constexpr usize BrushLines = BrushSides * 2 + 1;
constexpr double EyeDistance = 100.0;
constexpr double DrawTolerance = 1.0e-4;

constexpr uint32 White = RenderSimpleColor(255, 255, 255);
constexpr uint32 Green = RenderSimpleColor(0, 255, 0);
constexpr uint32 Red = RenderSimpleColor(255, 0, 0);
constexpr uint32 Magenta = RenderSimpleColor(255, 0, 255);

// 판의 가운데를 z에서 똑바로 보는 원근 view다. 판의 앞면은 -Z 쪽에서 보인다.
render::ViewDesc ViewFrom(double z) noexcept {
    render::ViewDesc view;
    view.cameraLocation = Vec3d(GridStep, GridStep, z);
    view.cameraRotation = Rotator<double>(z > 0.0 ? -90.0 : 90.0, 0.0, 0.0);
    return view;
}

render::ViewDesc FrontView() noexcept {
    return ViewFrom(-EyeDistance);
}

render::ViewDesc BackView() noexcept {
    return ViewFrom(EyeDistance);
}

// point가 view의 눈에서 target을 보는 직선 위인가다(화면 자리가 같다).
bool SameScreenSpot(const render::ViewDesc& view, const Vec3d& point,
                    const Vec3d& target) noexcept {
    const Vec3d to = target - view.cameraLocation;
    const Vec3d at = point - view.cameraLocation;
    return Dot(to, at) > 0.0 && Cross(to, at).Length() <= DrawTolerance * to.Length();
}

// 가까운 평면 바로 뒤로 당긴 점을 되돌려 z 평면 위의 자리로 옮긴다.
Vec3d OntoPlane(const render::ViewDesc& view, const Vec3d& point, double z) noexcept {
    const Vec3d ray = point - view.cameraLocation;
    return view.cameraLocation + ray * ((z - view.cameraLocation.z) / ray.z);
}

usize CountColor(Span<const render::RenderSimplePoint> points, uint32 color) noexcept {
    usize count = 0;
    for (const render::RenderSimplePoint& point : points) {
        count += point.color == color ? 1u : 0u;
    }

    return count;
}

// 원 하나(선 128개)가 center 둘레 반지름 radius이고 한 색이며 닫혔는가다. 원은 z 평면 위에 있다.
bool IsCircle(const render::ViewDesc& view, Span<const render::RenderSimpleLine> lines,
              const Vec3d& center, double radius, uint32 color) noexcept {
    if (lines.Size() != BrushSides || !(lines[0].start == lines[BrushSides - 1].end)) {
        return false;
    }

    for (usize side = 0; side < BrushSides; ++side) {
        const double distance = (OntoPlane(view, lines[side].start, center.z) - center).Length();
        const bool joined = side == 0 || lines[side].start == lines[side - 1].end;
        if (lines[side].color != color || !joined || math::Abs(distance - radius) > DrawTolerance) {
            return false;
        }
    }

    return true;
}

// 판 하나와 단순 요소다.
struct DrawBench : PainterBench {
    DrawBench() noexcept : out(scene.allocator), found(scene.allocator) {
        // 가운데에서 정점 다섯이 든다.
        settings.radius = 10.5f;
        settings.falloff = 0.5f;
    }

    // 장면 하나를 새로 그린다.
    bool Draw(const Optional<ClothPaintPointer>& pointer, const render::ViewDesc& view,
              const ClothPaintStrokeView& stroke = {}) noexcept {
        out.Clear();
        return editor::DrawClothPaintScene(painter, settings, pointer, stroke, view, found, out)
            .IsOk();
    }

    Span<const render::RenderSimpleLine> Lines() const noexcept {
        return out.Lines(RenderDepthGroup::Foreground);
    }

    Span<const render::RenderSimplePoint> Points() const noexcept {
        return out.Points(RenderDepthGroup::Foreground);
    }

    // 메시(앞면이 모두 보임)와 브러시, 점의 수다.
    bool Shows(usize lines, usize points) const noexcept {
        return out.OccluderTriangles().Size() == GridTriangles && Lines().Size() == lines &&
               Points().Size() == points && out.Lines(RenderDepthGroup::World).IsEmpty() &&
               out.Points(RenderDepthGroup::World).IsEmpty() &&
               out.Triangles(RenderDepthGroup::World).IsEmpty() &&
               out.Triangles(RenderDepthGroup::Foreground).IsEmpty();
    }

    SceneViewElements out;
    Array<uint32> found;
};

} // namespace

// 0은 magenta, 그 밖은 범위 안 자리의 회색이다. 와이어프레임은 밝은 면에서 어둡고 어두운 면에서
// 밝다(선형 0.28 − 0.2c).
TEST(MeshClothPaintDraw_ValueColors) {
    CHECK(editor::ClothPaintValueColor(0.0f, PercentRange) == Magenta);
    CHECK(editor::ClothPaintValueColor(100.0f, PercentRange) == White);
    CHECK(editor::ClothPaintValueColor(200.0f, PercentRange) == White);
    CHECK(editor::ClothPaintValueColor(50.0f, PercentRange) == RenderSimpleColor(188, 188, 188));

    const ClothPaintViewRange narrow{10.0f, 20.0f};
    CHECK(editor::ClothPaintValueColor(5.0f, narrow) == RenderSimpleColor(0, 0, 0));
    CHECK(editor::ClothPaintValueColor(15.0f, narrow) == RenderSimpleColor(188, 188, 188));
    CHECK(editor::ClothPaintValueColor(0.0f, narrow) == Magenta);

    const ClothPaintViewRange empty{10.0f, 10.0f};
    CHECK(editor::ClothPaintValueColor(10.0f, empty) == RenderSimpleColor(0, 0, 0));
    CHECK(editor::ClothPaintValueColor(0.0f, empty) == Magenta);

    CHECK(editor::ClothPaintWireColor(100.0f, PercentRange) == RenderSimpleColor(80, 80, 80));
    CHECK(editor::ClothPaintWireColor(5.0f, narrow) == RenderSimpleColor(144, 144, 144));
    CHECK(editor::ClothPaintWireColor(0.0f, PercentRange) == RenderSimpleColor(80, 144, 80));
}

// 삼각형마다의 변은 두 끝이 같은 것끼리 이어져 있고, 정점을 되풀이하는 변은 없다.
TEST(MeshClothPaintDraw_FaceEdges) {
    PainterBench bench;
    REQUIRE(bench.ready);
    const Span<const editor::ClothPaintFaceEdge> edges = bench.painter.Mesh().FaceEdges();
    REQUIRE(edges.Size() == GridTriangles * 3);
    usize unique = 1;
    for (usize edge = 0; edge < edges.Size(); ++edge) {
        CHECK(edges[edge].start < edges[edge].end && edges[edge].triangle < GridTriangles);
        if (edge > 0 && !edges[edge].HasSameEnds(edges[edge - 1])) {
            const bool ascending = edges[edge - 1].start < edges[edge].start ||
                                   (edges[edge - 1].start == edges[edge].start &&
                                    edges[edge - 1].end < edges[edge].end);
            CHECK(ascending);
            ++unique;
        }
    }

    CHECK(unique == GridEdges);

    ClothingLod lod = MakeClothLod(bench.scene.allocator, 0);
    lod.simMesh.indices[2] = 1;
    ClothWeightMap mask(bench.scene.allocator);
    REQUIRE(mask.values.TryResize(ClothTestVertices));
    ClothPaintMesh mesh(bench.scene.allocator);
    REQUIRE(mesh.Assign(lod, mask));
    REQUIRE(mesh.FaceEdges().Size() == 2u);
    CHECK(mesh.FaceEdges()[0].HasSameEnds(mesh.FaceEdges()[1]));
    mesh.Clear();
    CHECK(mesh.FaceEdges().IsEmpty());
}

// 앞에서 보면 면 여덟과 변 열여섯이다. 뒤에서 보면 변이 없고, Cull Backface면 면도 없다. Flip
// Normal은 앞뒤를 바꾼다.
TEST(MeshClothPaintDraw_FacesAndWires) {
    DrawBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Draw({}, FrontView()));
    CHECK(bench.Shows(GridEdges, 0));
    const uint32 face = editor::ClothPaintValueColor(GridValue, PercentRange);
    const uint32 wire = editor::ClothPaintWireColor(GridValue, PercentRange);
    for (const render::RenderSimpleTriangle& triangle : bench.out.OccluderTriangles()) {
        CHECK(triangle.colors[0] == face && triangle.colors[1] == face &&
              triangle.colors[2] == face);
    }

    // 첫 변은 0–1이다. 화면 자리는 그대로이고 거리의 1/2000만큼 가깝다.
    const render::RenderSimpleLine& first = bench.Lines()[0];
    CHECK(first.color == wire && first.thickness == 0.0f);
    CHECK(SameScreenSpot(FrontView(), first.start, Vec3d(0.0, 0.0, 0.0)));
    CHECK(SameScreenSpot(FrontView(), first.end, Vec3d(GridStep, 0.0, 0.0)));
    CHECK(math::Abs(first.start.z + EyeDistance / 2000.0) < 1.0e-9);

    REQUIRE(bench.Draw({}, BackView()));
    CHECK(bench.Shows(0, 0));
    bench.settings.cullBackface = true;
    REQUIRE(bench.Draw({}, BackView()));
    CHECK(bench.out.IsEmpty());
    REQUIRE(bench.Draw({}, FrontView()));
    CHECK(bench.Shows(GridEdges, 0));

    bench.settings.flipNormal = true;
    REQUIRE(bench.Draw({}, BackView()));
    CHECK(bench.Shows(GridEdges, 0));
    REQUIRE(bench.Draw({}, FrontView()));
    CHECK(bench.out.IsEmpty());
}

// 두 끝의 색이 다른 변은 가운데에서 나뉘고, 문서가 바뀌면 다시 읽은 값으로 그린다.
TEST(MeshClothPaintDraw_WiresSplitBetweenColors) {
    DrawBench bench;
    REQUIRE(bench.ready);
    bench.settings.radius = 1.0f;
    bench.settings.falloff = 1.0f;
    REQUIRE(bench.Click(PainterBench::At(GridCenter)));
    bench.painter.Sync(ClothPaintTool::Brush);
    REQUIRE(bench.Draw({}, FrontView()));
    CHECK(bench.Shows(GridEdges + GridCenterEdges, 0));
    const uint32 painted = editor::ClothPaintWireColor(52.5f, PercentRange);
    const uint32 rest = editor::ClothPaintWireColor(GridValue, PercentRange);
    usize halves = 0;
    const Span<const render::RenderSimpleLine> lines = bench.Lines();
    for (usize line = 0; line < lines.Size(); ++line) {
        if (lines[line].color != painted) {
            CHECK(lines[line].color == rest);
            continue;
        }

        // 다른 색 절반이 바로 앞이나 뒤에 있고 가운데에서 만난다.
        ++halves;
        const bool before =
            line > 0 && lines[line - 1].end == lines[line].start && lines[line - 1].color == rest;
        const bool after = line + 1 < lines.Size() && lines[line].end == lines[line + 1].start &&
                           lines[line + 1].color == rest;
        CHECK(before || after);
    }

    CHECK(halves == GridCenterEdges);
    REQUIRE(bench.Undo());
    REQUIRE(bench.Draw({}, FrontView()));
    CHECK(bench.Shows(GridEdges, 0));
}

// 앞면과 뒷면이 함께 쓰는 변은 그리고, 뒷면만 쓰는 변은 뺀다.
TEST(MeshClothPaintDraw_SharedEdgeNeedsOneFront) {
    DrawBench bench;
    REQUIRE(bench.ready);
    // 정점 0–1이 함께 쓰는 변이다. 2와 3은 변의 양쪽이고 index 차례가 같아 한쪽만 앞면이다.
    ClothingLod lod = MakeClothLod(bench.scene.allocator, 0);
    lod.simMesh.positions[2] = Vec3(0, 10, 0);
    REQUIRE(lod.simMesh.positions.TryPushBack(Vec3(0, -10, 0)));
    constexpr uint32 Corners[] = {0, 1, 3};
    for (const uint32 corner : Corners) {
        REQUIRE(lod.simMesh.indices.TryPushBack(corner));
    }

    ClothWeightMap mask(bench.scene.allocator);
    REQUIRE(mask.values.TryResize(4));
    ClothPaintMesh mesh(bench.scene.allocator);
    REQUIRE(mesh.Assign(lod, mask));
    bench.settings.cullBackface = true;
    REQUIRE(editor::DrawClothPaintMesh(mesh, mesh.Values(), bench.settings, PercentRange,
                                       FrontView(), bench.out));
    CHECK(bench.out.OccluderTriangles().Size() == 1u && bench.Lines().Size() == 3u);
}

// Opacity는 면과 선의 알파다. 0이면 그리지 않는다. 값 수가 정점 수와 다르면 그리지 않는다.
TEST(MeshClothPaintDraw_Opacity) {
    DrawBench bench;
    REQUIRE(bench.ready);
    bench.settings.opacity = 0.5f;
    REQUIRE(bench.Draw({}, FrontView()));
    REQUIRE(bench.Shows(GridEdges, 0));
    CHECK(bench.out.OccluderTriangles()[0].colors[2] >> 24 == 128u);
    CHECK(bench.Lines()[0].color >> 24 == 128u);

    bench.settings.opacity = 0.0f;
    REQUIRE(bench.Draw({}, FrontView()));
    CHECK(bench.out.IsEmpty());
    bench.settings.opacity = 1.0f;
    const Span<const float> values = bench.painter.Values();
    REQUIRE(editor::DrawClothPaintMesh(bench.painter.Mesh(), values.Left(GridVertices - 1),
                                       bench.settings, PercentRange, FrontView(), bench.out));
    CHECK(bench.out.IsEmpty());
}

// 브러시는 바깥 원, 안쪽 원, 법선 선이다. 칠하는 동안 원의 색이 바뀌고, 처음 0.2초에는 자라는
// 원이 있다(Ctrl이면 줄어든다).
TEST(MeshClothPaintDraw_BrushCircles) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const render::ViewDesc view = FrontView();
    const Vec3d center(GridStep, GridStep, 0.15);
    const uint32 idle = RenderSimpleColor(149, 255, 149);
    const auto circle = [&](usize index) noexcept {
        return bench.Lines().Slice(GridEdges + index * BrushSides, BrushSides);
    };
    REQUIRE(bench.Draw(PainterBench::At(GridCenter), view));
    REQUIRE(bench.Shows(GridEdges + BrushLines, 5));
    CHECK(IsCircle(view, circle(0), center, 10.5, idle));
    CHECK(IsCircle(view, circle(1), center, 5.25, RenderSimpleColor(89, 188, 89)));
    // 가까운 평면 바로 뒤라 천이 가리지 못한다.
    CHECK(math::Abs(circle(0)[7].start.z - (view.nearPlane * 1.01 - EyeDistance)) < DrawTolerance);
    const render::RenderSimpleLine& normal = bench.Lines()[GridEdges + BrushLines - 1];
    CHECK(normal.color == idle && SameScreenSpot(view, normal.start, center));
    CHECK(SameScreenSpot(view, normal.end, center + Vec3d(0.0, 0.0, 10.5 * 0.35)));

    REQUIRE(bench.Draw(PainterBench::At(GridCenter), view, {.painting = true, .seconds = 0.1f}));
    REQUIRE(bench.Shows(GridEdges + BrushLines + BrushSides, 5));
    CHECK(IsCircle(view, circle(0), center, 10.5, RenderSimpleColor(255, 255, 149)));
    CHECK(IsCircle(view, circle(1), center, 5.25, RenderSimpleColor(188, 188, 89)));
    CHECK(IsCircle(view, circle(2), center, 10.5 * 0.25, RenderSimpleColor(149, 149, 149)));
    CHECK(bench.Lines()[bench.Lines().Size() - 1].color == idle);

    REQUIRE(bench.Draw(PainterBench::At(GridCenter), view,
                       {.painting = true, .shrinks = true, .seconds = 0.05f}));
    REQUIRE(bench.Shows(GridEdges + BrushLines + BrushSides, 5));
    CHECK(IsCircle(view, circle(2), center, 10.5 * 0.5625, RenderSimpleColor(170, 170, 170)));
    REQUIRE(bench.Draw(PainterBench::At(GridCenter), view, {.painting = true, .seconds = 0.25f}));
    CHECK(bench.Shows(GridEdges + BrushLines, 5));
}

// 정점 점은 브러시 안의 것마다 흰색이고 화면에서 정점 자리에 있다. 크기 0이면 없고 1픽셀부터다.
// 천을 벗어난 포인터는 메시만 그린다.
TEST(MeshClothPaintDraw_BrushPoints) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const render::ViewDesc view = FrontView();
    constexpr ClothPaintTool Tools[] = {ClothPaintTool::Brush, ClothPaintTool::Smooth};
    for (const ClothPaintTool tool : Tools) {
        bench.Use(tool);
        REQUIRE(bench.Draw(PainterBench::At(GridCenter), view));
        REQUIRE(bench.Shows(GridEdges + BrushLines, 5));
        CHECK(CountColor(bench.Points(), White) == 5u);
        CHECK(bench.Points()[0].size == 3.0f);
        CHECK(SameScreenSpot(view, bench.Points()[0].position, Vec3d(GridStep, 0.0, 0.15)));
        REQUIRE(bench.Draw(PainterBench::Outside(), view));
        CHECK(bench.Shows(GridEdges, 0));
    }

    bench.settings.vertexPreviewSize = 0.5f;
    REQUIRE(bench.Draw(PainterBench::At(GridCenter), view));
    CHECK(bench.Points().Size() == 5u && bench.Points()[0].size == 1.0f);
    bench.settings.vertexPreviewSize = 0.0f;
    REQUIRE(bench.Draw(PainterBench::At(GridCenter), view));
    CHECK(bench.Shows(GridEdges + BrushLines, 0));

    // Ignore Back-Facing이면 등진 면의 정점은 칠해지지 않으므로 점도 없다.
    bench.settings.vertexPreviewSize = 3.0f;
    bench.settings.ignoreBackFacing = true;
    REQUIRE(bench.Draw(PainterBench::At(GridCenter), view));
    CHECK(bench.Shows(GridEdges + BrushLines, 0));
}

// Fill은 가장 가까운 정점 하나를 초록으로 찍고 브러시가 없다.
TEST(MeshClothPaintDraw_FillPoint) {
    DrawBench bench;
    REQUIRE(bench.ready);
    bench.Use(ClothPaintTool::Fill);
    ClothPaintPointer near8 = PainterBench::At(8);
    near8.origin.x -= 3.0;
    REQUIRE(bench.Draw(near8, FrontView()));
    REQUIRE(bench.Shows(GridEdges, 1));
    CHECK(bench.Points()[0].color == Green);
    CHECK(SameScreenSpot(FrontView(), bench.Points()[0].position,
                         Vec3d(GridStep * 2.0, GridStep * 2.0, 0.0)));
}

// Gradient는 고른 점과, 지금 고르는 쪽의 색으로 고를 점을 찍는다. Use Regular Brush면 브러시와
// 반지름 안의 점이 모두 보인다.
TEST(MeshClothPaintDraw_GradientPoints) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const render::ViewDesc view = FrontView();
    bench.Use(ClothPaintTool::Gradient);
    ClothPaintPointer pointer = PainterBench::At(GridCenter);
    REQUIRE(bench.Draw(pointer, view));
    REQUIRE(bench.Shows(GridEdges, 1));
    CHECK(bench.Points()[0].color == Green);
    pointer.endPoints = true;
    REQUIRE(bench.Draw(pointer, view));
    REQUIRE(bench.Shows(GridEdges, 1));
    CHECK(bench.Points()[0].color == Red);

    // 정점에서 2 cm보다 멀면 고를 점이 없다.
    pointer.origin.x -= 5.0;
    REQUIRE(bench.Draw(pointer, view));
    CHECK(bench.Shows(GridEdges, 0));

    ClothPaintPointer end = PainterBench::At(8);
    end.endPoints = true;
    REQUIRE(bench.Click(PainterBench::At(0)) && bench.Click(end));
    REQUIRE(bench.Draw({}, view));
    REQUIRE(bench.Shows(GridEdges, 2));
    CHECK(bench.Points()[0].color == Green && bench.Points()[1].color == Red);
    CHECK(SameScreenSpot(view, bench.Points()[0].position, Vec3d(0.0, 0.0, 0.0)));

    bench.settings.gradientUsesBrush = true;
    REQUIRE(bench.Draw(PainterBench::At(GridCenter), view));
    REQUIRE(bench.Shows(GridEdges + BrushLines, 12));
    CHECK(CountColor(bench.Points(), White) == 5u && CountColor(bench.Points(), Green) == 6u);
}

// 칠할 마스크가 없으면 아무것도 그리지 않는다.
TEST(MeshClothPaintDraw_NothingWithoutMask) {
    DrawBench bench;
    REQUIRE(bench.ready);
    bench.state.SelectCloth(1);
    bench.painter.Sync(ClothPaintTool::Brush);
    REQUIRE(!bench.painter.IsReady());
    REQUIRE(bench.Draw(PainterBench::At(GridCenter), FrontView()));
    CHECK(bench.out.IsEmpty());
}

// 앞으로 당긴 점은 화면 자리가 같다. 가까운 평면 앞이나 눈 뒤의 점은 그대로다.
TEST(MeshClothPaintDraw_EyeKeepsScreenSpot) {
    render::ViewDesc view;
    view.cameraLocation = Vec3d(30.0, -20.0, 50.0);
    view.cameraRotation = Rotator<double>(-20.0, 35.0, 0.0);
    const Vec3d forward = view.cameraRotation.Vector();
    const Vec3d side = Cross(Vec3d(0.0, 0.0, 1.0), forward);
    const Vec3d point = view.cameraLocation + forward * 400.0 + side * 150.0;
    const ClothPaintEye eye(view);
    const Vec3d front = eye.InFront(point);
    CHECK(SameScreenSpot(view, front, point));
    CHECK(math::Abs(Dot(front - view.cameraLocation, forward) - view.nearPlane * 1.01) < 1.0e-9);
    const Vec3d pulled = eye.Pull(point);
    CHECK(SameScreenSpot(view, pulled, point));
    CHECK(
        math::Abs((pulled - view.cameraLocation).Length() / (point - view.cameraLocation).Length() -
                  0.9995) < 1.0e-9);
    CHECK((eye.ToEye(point) - (view.cameraLocation - point)).Length() < 1.0e-9);
    const Vec3d behind = view.cameraLocation - forward * 5.0;
    CHECK(eye.InFront(behind) == behind);

    // 직교는 보는 방향으로만 옮긴다.
    view.projection = render::ViewProjection::Orthographic;
    view.orthoWidth = 1000.0;
    view.orthoNearPlane = 100.0;
    view.orthoFarPlane = 1100.0;
    const ClothPaintEye flat(view);
    const Vec3d flatFront = flat.InFront(point);
    CHECK(Cross(flatFront - point, forward).Length() < 1.0e-6);
    const double depth = Dot(flatFront - view.cameraLocation, forward);
    CHECK(math::Abs(depth - 101.0) < 1.0e-6);
    CHECK((flat.Pull(point) - (point - forward * 0.5)).Length() < 1.0e-9);
    CHECK((flat.ToEye(point) + forward).Length() < 1.0e-9);
}

// 직교 view에서는 보는 방향 하나로 앞뒤를 정한다.
TEST(MeshClothPaintDraw_OrthographicFacing) {
    DrawBench bench;
    REQUIRE(bench.ready);
    render::ViewDesc view = FrontView();
    view.projection = render::ViewProjection::Orthographic;
    view.orthoWidth = 200.0;
    REQUIRE(bench.Draw({}, view));
    CHECK(bench.Shows(GridEdges, 0));
    view = BackView();
    view.projection = render::ViewProjection::Orthographic;
    view.orthoWidth = 200.0;
    REQUIRE(bench.Draw({}, view));
    CHECK(bench.Shows(0, 0));
}

// 요소와 임시 배열의 할당이 어디서 실패해도 OutOfMemory이고, 다시 그리면 온전하다.
TEST(MeshClothPaintDraw_AllocationFailures) {
    DrawBench bench;
    REQUIRE(bench.ready);
    bench.Use(ClothPaintTool::Gradient);
    REQUIRE(bench.Click(PainterBench::At(0)));
    bench.settings.gradientUsesBrush = true;
    test::NFailAllocator failing(bench.scene.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt <= 256; ++attempt) {
        SceneViewElements out(failing);
        Array<uint32> found(failing);
        failing.FailOnAttempt(attempt);
        const Result<void> drawn = editor::DrawClothPaintScene(
            bench.painter, bench.settings, PainterBench::At(GridCenter),
            {.painting = true, .seconds = 0.1f}, FrontView(), found, out);
        const bool reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!reached) {
            CHECK(drawn && out.Lines(RenderDepthGroup::Foreground).Size() ==
                               GridEdges + BrushLines + BrushSides);
            break;
        }

        CHECK(drawn.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 3u && failures < 256u);
}

} // namespace mesh_cloth_paint_draw_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
