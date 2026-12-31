#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshViewTestSupport.h"

#include <Base/InitializerList.h>

// 정적 메시 viewport 도구의 그리기 시험이다(Docs/Design/MeshEditor 16.6절 1–3·5–7): 보기마다의 선과
// 색, 선의 상한, 화면 글, F와 편집 키, 시작과 놓기.
namespace static_mesh_view_tool_tests_file {

using namespace static_mesh_view_test;

namespace {

constexpr uint32 Green = RenderSimpleColor(0, 255, 0);
constexpr uint32 Red = RenderSimpleColor(255, 0, 0);
constexpr uint32 Blue = RenderSimpleColor(0, 0, 255);
constexpr uint32 Yellow = RenderSimpleColor(255, 255, 0);
constexpr uint32 SocketColor = RenderSimpleColor(255, 128, 128);
constexpr uint32 SocketSelected = RenderSimpleColor(255, 220, 220);
constexpr uint32 ShapeColor = RenderSimpleColor(0, 125, 0);
constexpr uint32 ShapeSelected = RenderSimpleColor(20, 220, 20);
constexpr uint32 ComplexColor = RenderSimpleColor(0, 0, 125);
constexpr uint32 BoundsColor = RenderSimpleColor(72, 72, 255);

} // namespace

// 처음에는 소켓만 보인다. 고른 소켓은 색이 다르고, 소켓마다 고르기 id와 이름이 있다.
TEST(StaticMeshView_DrawsSockets) {
    ViewBench bench;
    REQUIRE(bench.ready && bench.Draw());
    CHECK(bench.Foreground() == 3u * SocketLines && bench.World() == 0u);
    CHECK(bench.LineCount(RenderDepthGroup::Foreground, SocketColor) == 3u * SocketLines);
    CHECK(bench.tool.Overlay()->Sockets().Size() == 3u);
    const uint32 first = bench.ElementOf(RenderDepthGroup::Foreground, 0);
    const uint32 second = bench.ElementOf(RenderDepthGroup::Foreground, SocketLines);
    CHECK(first != 0u && second != 0u && first != second);

    Array<uint32> picked(bench.scene.allocator);
    REQUIRE(picked.TryPushBack(1));
    bench.Sockets().Select(Move(picked));
    REQUIRE(bench.Draw());
    CHECK(bench.LineCount(RenderDepthGroup::Foreground, SocketSelected) == SocketLines);

    bench.tool.Views().Toggle(StaticMeshView::Sockets);
    REQUIRE(bench.Draw());
    // 고른 소켓의 gizmo는 남는다.
    CHECK(bench.LineCount(RenderDepthGroup::Foreground, SocketColor) == 0u &&
          bench.LineCount(RenderDepthGroup::Foreground, SocketSelected) == 0u &&
          bench.tool.Overlay()->Sockets().IsEmpty());
    bench.Sockets().Clear();
    REQUIRE(bench.Draw());
    CHECK(bench.out.IsEmpty());
}

// 저장하지 않은 소켓도 다음 그리기에 보인다.
TEST(StaticMeshView_FollowsDocument) {
    ViewBench bench;
    REQUIRE(bench.ready && bench.Draw());
    const uint64 redraws = bench.Viewport().View().RedrawChanges();
    REQUIRE(
        bench.scene.EditBox(mesh_socket_test::SocketFieldsOfMesh,
                            [](StaticMesh& mesh) noexcept { (void)mesh.sockets.TryRemoveAt(0); }));
    CHECK(bench.Viewport().View().RedrawChanges() > redraws);
    REQUIRE(bench.Draw());
    CHECK(bench.Foreground() == 2u * SocketLines);
}

// 단순 충돌은 켰을 때만 보인다. 고른 형상은 색이 다르다.
TEST(StaticMeshView_DrawsSimpleCollision) {
    ViewBench bench;
    REQUIRE(bench.ready && bench.Draw());
    CHECK(bench.World() == 0u && !bench.tool.IsCollisionShown());
    bench.tool.ToggleCollision();
    CHECK(bench.tool.IsCollisionShown() && bench.collision.IsShown());
    REQUIRE(bench.Draw());
    CHECK(bench.LineCount(RenderDepthGroup::World, ShapeColor) == SphereLines + BoxLines);
    const uint32 sphere = bench.ElementOf(RenderDepthGroup::World, 0);
    const uint32 box = bench.ElementOf(RenderDepthGroup::World, SphereLines);
    CHECK(sphere != 0u && box != 0u && sphere != box);

    REQUIRE(bench.collision.Add({.kind = SimpleCollisionShapeKind::Box, .index = 0}));
    REQUIRE(bench.Draw());
    CHECK(bench.LineCount(RenderDepthGroup::World, ShapeSelected) == BoxLines);
    CHECK(bench.LineCount(RenderDepthGroup::World, ShapeColor) == SphereLines);
    bench.tool.ToggleCollision();
    REQUIRE(bench.Draw());
    CHECK(bench.World() == 0u);
}

// 복잡 충돌은 삼각형의 변을 한 번씩 그리고 한 번만 읽는다. 단순 충돌을 복잡 충돌로 쓰는 메시면 단순
// 충돌을 그린다.
TEST(StaticMeshView_DrawsComplexCollision) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const Vec3d corners[] = {
        {0.0, 0.0, 0.0}, {10.0, 0.0, 0.0}, {10.0, 10.0, 0.0}, {0.0, 10.0, 0.0}};
    const uint32 indices[] = {0, 2, 1, 0, 3, 2};
    REQUIRE(bench.mesh.collision.vertices.TryAppend(corners) &&
            bench.mesh.collision.indices.TryAppend(indices));
    bench.tool.Views().Toggle(StaticMeshView::ComplexCollision);
    REQUIRE(bench.Draw() && bench.Draw());
    CHECK(bench.World() == 5u && bench.LineCount(RenderDepthGroup::World, ComplexColor) == 5u);
    CHECK(bench.mesh.collisionReads == 1u);
    // 고를 수 있는 것이 아니다.
    CHECK(bench.ElementOf(RenderDepthGroup::World, 0) == 0u);

    const StringView fields[] = {"complexity"};
    REQUIRE(bench.scene.EditBox(fields, [](StaticMesh& mesh) noexcept {
        mesh.complexity = CollisionComplexity::SimpleAsComplex;
    }));
    REQUIRE(bench.Draw());
    CHECK(bench.World() == SphereLines + BoxLines &&
          bench.LineCount(RenderDepthGroup::World, ShapeColor) == bench.World());
}

// 법선·접선·종법선은 정점마다 5 cm 선이고, 정점은 상자다. 메시를 한 번만 읽는다.
TEST(StaticMeshView_DrawsVertices) {
    struct Basis {
        StaticMeshView view;
        uint32 color;
        Vec3d along;
    };

    ViewBench bench;
    REQUIRE(bench.ready);
    bench.tool.Views().Toggle(StaticMeshView::Sockets);
    for (const Basis& basis : {Basis{StaticMeshView::Normals, Green, {0.0, 0.0, 5.0}},
                               Basis{StaticMeshView::Tangents, Red, {5.0, 0.0, 0.0}},
                               Basis{StaticMeshView::Binormals, Blue, {0.0, 5.0, 0.0}}}) {
        bench.tool.Views().Toggle(basis.view);
        REQUIRE(bench.Draw());
        const auto lines = bench.out.Lines(RenderDepthGroup::World);
        REQUIRE(lines.Size() == 4u);
        CHECK(lines[1].start == Vec3d(100.0, 0.0, 0.0) &&
              lines[1].end - lines[1].start == basis.along && lines[1].color == basis.color);
        bench.tool.Views().Toggle(basis.view);
    }

    bench.tool.Views().Toggle(StaticMeshView::Vertices);
    REQUIRE(bench.Draw());
    CHECK(bench.World() == 4u * BoxLines &&
          bench.LineCount(RenderDepthGroup::World, Green) == 4u * BoxLines);
    CHECK(bench.mesh.geometryReads == 1u);
    CHECK((bench.out.Lines(RenderDepthGroup::World)[0].start - Vec3d()).Length() > 3.4);
}

// Bounds는 상자와 원 셋이고, Pivot은 고를 수 없는 gizmo다.
TEST(StaticMeshView_DrawsBoundsAndPivot) {
    ViewBench bench;
    REQUIRE(bench.ready);
    bench.tool.Views().Toggle(StaticMeshView::Sockets);
    bench.tool.Views().Toggle(StaticMeshView::Bounds);
    REQUIRE(bench.Draw());
    CHECK(bench.LineCount(RenderDepthGroup::World, BoundsColor) == BoxLines &&
          bench.LineCount(RenderDepthGroup::World, Yellow) == SphereLines);
    bench.tool.Views().Toggle(StaticMeshView::Bounds);
    bench.tool.Views().Toggle(StaticMeshView::Pivot);
    REQUIRE(bench.Draw());
    const auto pivot = bench.out.Triangles(RenderDepthGroup::Foreground);
    CHECK(bench.World() == 0u && !pivot.IsEmpty());
    for (const render::RenderSimpleTriangle& triangle : pivot) {
        CHECK(triangle.hitProxy == 0u);
    }

    for (const render::RenderSimpleLine& line : bench.out.Lines(RenderDepthGroup::Foreground)) {
        CHECK(line.hitProxy == 0u);
    }

    CHECK(bench.mesh.geometryReads == 0u);
}

// 상한을 넘을 보기는 통째로 빠지고 화면 글이 알린다. 나머지는 그린다.
TEST(StaticMeshView_SkipsTooManyLines) {
    ViewBench bench;
    REQUIRE(bench.ready);
    // 정점 상자의 선만 상한을 넘는다.
    constexpr usize Vertices = editor::StaticMeshMaxLines / BoxLines + 1;
    bench.mesh.uvs.Clear();
    REQUIRE(bench.mesh.positions.TryResize(Vertices));
    bench.tool.Views().Toggle(StaticMeshView::Normals);
    bench.tool.Views().Toggle(StaticMeshView::Vertices);
    REQUIRE(bench.Draw());
    CHECK(bench.World() == Vertices && bench.Foreground() == 3u * SocketLines);
    CHECK(bench.Shows("Too many elements to draw: Vertices") &&
          !bench.Shows("Too many elements to draw: Normals"));
    bench.tool.Views().Toggle(StaticMeshView::Vertices);
    REQUIRE(bench.Draw());
    CHECK(!bench.Shows("Too many elements to draw: Vertices"));

    // 삼각형이 너무 많은 복잡 충돌은 변을 모으지 않고 알린다.
    REQUIRE(bench.mesh.collision.vertices.TryPushBack({}) &&
            bench.mesh.collision.indices.TryResize((editor::StaticMeshMaxLines + 1) * 3));
    bench.tool.Views().Toggle(StaticMeshView::ComplexCollision);
    REQUIRE(bench.Draw());
    CHECK(bench.LineCount(RenderDepthGroup::World, ComplexColor) == 0u &&
          bench.Shows("Too many elements to draw: Complex Collision"));
}

// 읽지 못한 메시는 Warning을 한 번 남기고 그 보기만 빠진다. LOD가 바뀌면 다시 읽는다.
TEST(StaticMeshView_ReadsAgainForNewLod) {
    WarningCapture warnings;
    ViewBench bench;
    REQUIRE(bench.ready);
    (void)warnings.Take();
    bench.mesh.readError = ErrorCode::CorruptData;
    bench.tool.Views().Toggle(StaticMeshView::Normals);
    REQUIRE(bench.Draw() && bench.Draw());
    CHECK(bench.World() == 0u && bench.Foreground() == 3u * SocketLines);
    CHECK(bench.mesh.geometryReads == 1u && warnings.Take() == 1u);
    bench.mesh.readError = ErrorCode::None;
    bench.mesh.info.Value().key.lod = 1;
    REQUIRE(bench.Draw());
    CHECK(bench.World() == 4u && bench.mesh.geometryReads == 2u);
    CHECK(bench.Shows("LOD: 1") && warnings.Take() == 0u);
}

// 그릴 메시가 없으면 아무것도 그리지 않고 글도 지운다.
TEST(StaticMeshView_NothingBeforeLoad) {
    ViewBench bench;
    REQUIRE(bench.ready && bench.Draw());
    CHECK(!bench.tool.Overlay()->Lines().IsEmpty() && bench.tool.UvChannelCount() == 2u);
    bench.mesh.info = {};
    REQUIRE(bench.Draw());
    CHECK(bench.out.IsEmpty() && bench.tool.Overlay()->Lines().IsEmpty() &&
          bench.tool.Overlay()->Sockets().IsEmpty());
    CHECK(bench.tool.UvChannelCount() == 0u);
}

// 화면 글의 값들이다. 화면 크기는 경계 구의 지름을 화면의 짧은 변으로 나눈 것이다.
TEST(StaticMeshView_ShowsStatistics) {
    ViewBench bench;
    REQUIRE(bench.ready && bench.Draw());
    const auto lines = bench.tool.Overlay()->Lines();
    REQUIRE(lines.Size() == 7u);
    CHECK(bench.Shows("LOD: 0") && bench.Shows("Triangles: 2") && bench.Shows("Vertices: 4") &&
          bench.Shows("UV Channels: 2") && bench.Shows("Approx Size: 100x40x30") &&
          bench.Shows("Num Collision Primitives: 2"));

    // 짧은 변의 절반이 반지름이면 1이다.
    const IntVec2 pixels = bench.Viewport().View().PixelSize();
    const int32 shorter = pixels.x < pixels.y ? pixels.x : pixels.y;
    bench.mesh.info.Value().boundsRadius = static_cast<double>(shorter) * 0.5;
    REQUIRE(bench.Draw());
    CHECK(bench.Shows("Current Screen Size: 1.000"));
    // 원근은 화면비와 거리를 본다. 화각 90도의 가로 배율은 1이다.
    editor::EditorViewportCamera camera;
    camera.perspective.location = bench.mesh.info.Value().bounds.Center() + Vec3d(0.0, 0.0, 2000.0);
    REQUIRE(bench.Viewport().View().Navigation().SetCamera(camera));
    const double aspect = static_cast<double>(pixels.x) / pixels.y;
    bench.mesh.info.Value().boundsRadius = aspect > 1.0 ? 1000.0 / aspect : 1000.0;
    REQUIRE(bench.Draw());
    CHECK(bench.Shows("Current Screen Size: 0.500"));

    // 고른 LOD가 최소 LOD보다 낮으면 경고한다.
    const StringView fields[] = {"minLod"};
    REQUIRE(bench.scene.EditBox(fields,
                                [](StaticMesh& mesh) noexcept { mesh.minLod.defaultValue = 2; }));
    REQUIRE(bench.Draw());
    CHECK(!bench.Shows("Selected LOD is below the minimum of 2"));
    bench.screen->State().SetLod(1);
    REQUIRE(bench.Draw());
    CHECK(bench.Shows("Selected LOD is below the minimum of 2"));
    bench.screen->State().SetLod(MeshPreviewState::AutoLod);

    bench.screen->State().IsolateSlot(0);
    REQUIRE(bench.Draw());
    CHECK(bench.Shows("Mesh Sections Hidden"));
}

// 그리는 메시에 Polyte 데이터가 있으면 Polyte 줄이 나오고, 없어지면 LOD 줄로 돌아온다.
TEST(StaticMeshView_ShowsPolyte) {
    ViewBench bench;
    REQUIRE(bench.ready && bench.Draw());
    bench.mesh.info.Value().polyte = Optional<editor::MeshDrawPolyte>(
        editor::MeshDrawPolyte{.triangleCount = 5000, .clusterCount = 40});
    REQUIRE(bench.Draw());
    CHECK(bench.Shows("Polyte Enabled") && bench.Shows("Polyte Triangles: 5,000") &&
          bench.Shows("Polyte Clusters: 40") && bench.Shows("Fallback Triangles: 2") &&
          bench.Shows("Fallback Vertices: 4") && !bench.Shows("LOD: 0"));
    bench.mesh.info.Value().polyte.Reset();
    REQUIRE(bench.Draw());
    CHECK(bench.Shows("LOD: 0") && !bench.Shows("Polyte Enabled"));
}

// UV 채널을 고르면 그 채널의 변이 상자에 놓인다. 없는 채널이면 글만 남는다.
TEST(StaticMeshView_ShowsUvChannel) {
    ViewBench bench;
    REQUIRE(bench.ready && bench.Draw());
    const editor::StaticMeshOverlay& overlay = *bench.tool.Overlay();
    CHECK(overlay.UvEdges().IsEmpty() && bench.mesh.geometryReads == 0u);
    bench.tool.Views().SetUvChannel(Optional<uint32>(1));
    REQUIRE(bench.Draw());
    REQUIRE(overlay.UvEdges().Size() == 5u);
    CHECK(overlay.UvEdges()[0].a == Vec2(0.5f, 0.5f) && overlay.UvEdges()[0].b == Vec2(2.0f, 0.5f));
    CHECK(overlay.SelectedUvEdges().IsEmpty() && bench.Shows("Showing UV channel 1 for LOD 0"));
    bench.tool.Views().SetUvChannel(Optional<uint32>(5));
    REQUIRE(bench.Draw());
    CHECK(overlay.UvEdges().IsEmpty() && bench.Shows("Showing UV channel 5 for LOD 0"));
    bench.tool.Views().SetUvChannel({});
    REQUIRE(bench.Draw());
    CHECK(!bench.Shows("Showing UV channel 5 for LOD 0") && bench.mesh.geometryReads == 1u);
}

// 라이트맵이 쓰는 채널에서만 잘못된 texel을 칠하고 수를 적는다. 해상도나 메시가 바뀌면 다시 찾는다.
TEST(StaticMeshView_MarksLightmapUv) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const editor::StaticMeshOverlay& overlay = *bench.tool.Overlay();
    bench.mesh.info.Value().lightmap =
        Optional<editor::MeshDrawLightmap>(editor::MeshDrawLightmap{.channel = 0, .resolution = 4});
    // 채널 0에서 두 삼각형을 포갠다.
    bench.mesh.uvs[3] = Vec2(1.0f, 0.0f);
    bench.tool.Views().SetUvChannel(Optional<uint32>(1));
    REQUIRE(bench.Draw());
    CHECK(!overlay.UvEdges().IsEmpty() && overlay.UvMarks().IsEmpty());

    // 안쪽은 2×2이고 대각선 위의 한 texel이 두 삼각형에 덮인다.
    bench.tool.Views().SetUvChannel(Optional<uint32>(0));
    REQUIRE(bench.Draw());
    REQUIRE(overlay.UvMarks().Size() == 1u);
    CHECK((overlay.UvMarks()[0] == editor::LightmapUvMark{{0.5f, 0.0f}, {1.0f, 0.5f}}));
    CHECK(bench.Shows("Overlapping lightmap texels: 1 of 4x4"));

    // 채널을 껐다 켜거나 그대로 다시 그려도 남는다.
    REQUIRE(bench.Draw());
    CHECK(overlay.UvMarks().Size() == 1u);
    bench.tool.Views().SetUvChannel({});
    REQUIRE(bench.Draw());
    CHECK(overlay.UvMarks().IsEmpty() && !bench.Shows("Overlapping lightmap texels: 1 of 4x4"));
    bench.tool.Views().SetUvChannel(Optional<uint32>(0));
    REQUIRE(bench.Draw());
    CHECK(overlay.UvMarks().Size() == 1u && bench.Shows("Overlapping lightmap texels: 1 of 4x4"));

    bench.mesh.info.Value().lightmap.Value().resolution = 6;
    REQUIRE(bench.Draw());
    CHECK(overlay.UvMarks().Size() == 3u && bench.Shows("Overlapping lightmap texels: 6 of 6x6"));

    // 라이트맵이 다른 채널을 쓰면 지운다.
    bench.mesh.info.Value().lightmap.Value().channel = 1;
    REQUIRE(bench.Draw());
    CHECK(overlay.UvMarks().IsEmpty() && !bench.Shows("Overlapping lightmap texels: 6 of 6x6"));

    // 다른 LOD의 UV가 깨끗하면 칠하지 않는다.
    bench.mesh.info.Value().lightmap.Value().channel = 0;
    REQUIRE(bench.Draw());
    CHECK(!overlay.UvMarks().IsEmpty());
    bench.mesh.uvs[3] = Vec2(0.0f, 1.0f);
    bench.mesh.info.Value().key.lod = 1;
    REQUIRE(bench.Draw());
    CHECK(!overlay.UvEdges().IsEmpty() && overlay.UvMarks().IsEmpty());

    // 그릴 것이 없어졌다가 같은 메시가 돌아와도 다시 찾는다.
    const Optional<MeshDrawInfo> shown = bench.mesh.info;
    bench.mesh.uvs[3] = Vec2(1.0f, 0.0f);
    bench.mesh.info = {};
    REQUIRE(bench.Draw());
    bench.mesh.info = shown;
    REQUIRE(bench.Draw());
    CHECK(!overlay.UvMarks().IsEmpty());
}

// 라이트맵이 없거나 찾지 못하면 변만 남는다. 실패는 한 번만 알린다.
TEST(StaticMeshView_KeepsUvWithoutMarks) {
    WarningCapture warnings;
    ViewBench bench;
    REQUIRE(bench.ready);
    const editor::StaticMeshOverlay& overlay = *bench.tool.Overlay();
    bench.mesh.uvs[3] = Vec2(1.0f, 0.0f);
    bench.tool.Views().SetUvChannel(Optional<uint32>(0));
    (void)warnings.Take();
    REQUIRE(bench.Draw());
    CHECK(!overlay.UvEdges().IsEmpty() && overlay.UvMarks().IsEmpty() && warnings.Take() == 0u);

    // 받지 않는 해상도다(읽는 쪽이 걸러 실제로는 오지 않는다).
    bench.mesh.info.Value().lightmap = Optional<editor::MeshDrawLightmap>(
        editor::MeshDrawLightmap{.channel = 0, .resolution = 4097});
    REQUIRE(bench.Draw() && bench.Draw());
    CHECK(!overlay.UvEdges().IsEmpty() && overlay.UvMarks().IsEmpty() && warnings.Take() == 1u);

    // 같은 메시면 채널을 껐다 켜도 다시 찾지 않는다.
    bench.tool.Views().SetUvChannel({});
    REQUIRE(bench.Draw());
    bench.tool.Views().SetUvChannel(Optional<uint32>(0));
    REQUIRE(bench.Draw());
    CHECK(!overlay.UvEdges().IsEmpty() && warnings.Take() == 0u);
}

// 변이 너무 많은 메시는 상자 대신 글이 까닭을 알린다. 채널을 끄면 사라진다.
TEST(StaticMeshView_SkipsTooManyUvEdges) {
    ViewBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.mesh.triangles.TryResize((editor::StaticMeshMaxUvEdges + 1) * 3));
    // 상자가 없으므로 라이트맵의 texel도 찾지 않는다.
    bench.mesh.uvs[3] = Vec2(1.0f, 0.0f);
    bench.mesh.info.Value().lightmap =
        Optional<editor::MeshDrawLightmap>(editor::MeshDrawLightmap{.channel = 0, .resolution = 4});
    bench.tool.Views().SetUvChannel(Optional<uint32>(0));
    REQUIRE(bench.Draw() && bench.Draw());
    CHECK(bench.tool.Overlay()->UvEdges().IsEmpty() &&
          bench.Shows("Too many elements to draw: UV") &&
          bench.Shows("Showing UV channel 0 for LOD 0"));
    CHECK(bench.tool.Overlay()->UvMarks().IsEmpty() &&
          !bench.Shows("Overlapping lightmap texels: 1 of 4x4"));
    bench.tool.Views().SetUvChannel({});
    REQUIRE(bench.Draw());
    CHECK(!bench.Shows("Too many elements to draw: UV"));
}

// F는 고른 소켓, 고른 형상의 차례로 맞추고, 고른 것이 없으면 메시에 맡긴다.
TEST(StaticMeshView_FocusFramesSelection) {
    ViewBench bench;
    REQUIRE(bench.ready && bench.Viewport().Commands() != nullptr);
    REQUIRE(bench.Viewport().View().Navigation().SetCamera({}));
    // 시험 메시는 올라오지 않으므로 맞출 상자를 준다. 첫 프레임이 전체를 맞춘다.
    bench.Viewport().SetTargetBounds(
        EditorPreviewViewport::TargetBounds::CreateLambda([]() noexcept {
            return Optional<Box<double>>(Box<double>(Vec3d(), Vec3d(10.0, 10.0, 10.0)));
        }));
    render::ViewDesc drawn;
    (void)bench.Viewport().FillSceneView(drawn, render::ViewId{});
    REQUIRE(!bench.Viewport().IsFramePending());
    const auto focus = [&bench]() noexcept {
        return bench.Viewport().Commands()->Execute(editor::EditorViewportFrameSelectedCommand);
    };
    const auto lookAt = [&bench]() noexcept {
        return bench.Viewport().View().Navigation().Camera().perspective.lookAt;
    };
    // 소켓 "Grip"은 (20, 0, 0), "Sight"는 (20, 5, 0)이다.
    Array<uint32> both(bench.scene.allocator);
    REQUIRE(both.TryPushBack(1) && both.TryPushBack(2));
    bench.Sockets().Select(Move(both));
    REQUIRE(bench.collision.Add({.kind = SimpleCollisionShapeKind::Box, .index = 0}));
    CHECK(focus() && (lookAt() - Vec3d(20.0, 2.5, 0.0)).Length() < 1.0e-6);
    bench.Sockets().Clear();
    CHECK(focus() && (lookAt() - Vec3d(0.0, 400.0, 0.0)).Length() < 1.0e-6);
    bench.collision.Clear();
    CHECK(!bench.Viewport().IsFramePending());
    CHECK(focus() && bench.Viewport().IsFramePending());
}

// viewport에 초점이 있을 때의 편집 키를 명령 목록이 받는다.
TEST(StaticMeshView_EditKeys) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const auto send = [&bench](input::Key key, bool down) noexcept {
        const input::InputEvent event =
            down ? input::InputEvent::KeyDown(key) : input::InputEvent::KeyUp(key);
        return bench.tool.OnKeyEvent(ui::KeyEvent{.input = event, .chord = {.key = key}});
    };
    CHECK(send(input::Key::Delete, true) && bench.deletes == 1u);
    CHECK(!send(input::Key::Delete, false) && bench.deletes == 1u);
    CHECK(!send(input::Key::X, true));
}

// 두 번 시작하지 못하고, 재료가 모자라면 아무것도 걸지 않는다. 놓으면 viewport와 값에서 빠진다.
TEST(StaticMeshView_StartAndRelease) {
    ViewBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Viewport().Tool() == &bench.tool);
    const auto again = bench.Start();
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    bench.tool.Release();
    bench.tool.Release();
    CHECK(bench.Viewport().Tool() == nullptr && !bench.tool.HasCollision());
    const uint64 redraws = bench.Viewport().View().RedrawChanges();
    bench.tool.Views().Toggle(StaticMeshView::Normals);
    bench.collision.SetShown(true);
    Array<uint32> picked(bench.scene.allocator);
    REQUIRE(picked.TryPushBack(0));
    bench.Sockets().Select(Move(picked));
    CHECK(bench.Viewport().View().RedrawChanges() == redraws);

    auto args = bench.Args();
    args.source = {};
    const auto lacking = bench.tool.Start(Move(args));
    CHECK(!lacking && lacking.Error() == ErrorCode::InvalidArgument &&
          bench.Viewport().Tool() == nullptr);
    CHECK(bench.Start() && bench.Draw());
}

} // namespace static_mesh_view_tool_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
