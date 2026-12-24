#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshViewTestSupport.h"

// 정적 메시 viewport의 클릭 시험이다(Docs/Design/MeshEditor 16.6절 4): 소켓과 형상, 누른 칸 둘레,
// Ctrl·Shift, 메시의 변과 UV 짝, 답이 오는 사이 바뀐 문서와 메시.
namespace static_mesh_view_pick_tests_file {

using namespace static_mesh_view_test;

namespace {

constexpr uint32 EdgeColor = RenderSimpleColor(255, 255, 0);
constexpr CollisionShapeRef SphereShape{.kind = SimpleCollisionShapeKind::Sphere, .index = 0};
constexpr CollisionShapeRef BoxShape{.kind = SimpleCollisionShapeKind::Box, .index = 0};

// 그린 선에서 읽은 고르기 id들이다.
struct Elements {
    explicit Elements(ViewBench& bench) noexcept {
        if (!bench.collision.IsShown()) {
            bench.tool.ToggleCollision();
        }

        if (bench.Draw()) {
            for (usize socket = 0; socket < 3; ++socket) {
                sockets[socket] =
                    bench.ElementOf(RenderDepthGroup::Foreground, socket * SocketLines);
            }

            sphere = bench.ElementOf(RenderDepthGroup::World, 0);
            box = bench.ElementOf(RenderDepthGroup::World, SphereLines);
        }
    }

    uint32 sockets[3] = {};
    uint32 sphere = 0;
    uint32 box = 0;
};

bool SelectedSockets(ViewBench& bench, Span<const uint32> sockets) noexcept {
    return editor::SameSockets(bench.Sockets().Selected(), sockets);
}

// 누른 광선에서 3 cm 떨어진 곳에 변 0–1이 오게 네모를 놓는다.
bool PlaceQuad(ViewBench& bench) noexcept {
    const Optional<Vec3d> spot = bench.Spot();
    return spot.HasValue() &&
           bench.mesh.SetQuad(Vec3(static_cast<float>(spot.Value().x) - 50.0f,
                                   static_cast<float>(spot.Value().y) + 3.0f, 0.0f),
                              100.0f) &&
           bench.Draw();
}

} // namespace

// 소켓과 형상을 누르면 그것만 고르고 다른 종류는 비운다.
TEST(StaticMeshViewPick_SelectsOne) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const Elements elements(bench);
    const uint32 second[] = {1};
    bench.Click();
    REQUIRE(bench.Answer(elements.sockets[1]));
    CHECK(SelectedSockets(bench, second) && bench.collision.Selected().IsEmpty());
    bench.Click();
    REQUIRE(bench.Answer(elements.box));
    CHECK(SelectedSockets(bench, {}) && bench.collision.Selected().Size() == 1u &&
          bench.collision.IsSelected(BoxShape));
    bench.Click();
    REQUIRE(bench.Answer(elements.sphere));
    CHECK(bench.collision.Selected().Size() == 1u && bench.collision.IsSelected(SphereShape));
    bench.Click();
    REQUIRE(bench.Answer(elements.sockets[2]));
    const uint32 third[] = {2};
    CHECK(SelectedSockets(bench, third) && bench.collision.Selected().IsEmpty());
}

// Ctrl은 넣고 뺀다. 다른 종류로 넘어가면 앞의 것은 비운다.
TEST(StaticMeshViewPick_ControlToggles) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const Elements elements(bench);
    const uint32 both[] = {0, 2};
    const uint32 last[] = {2};
    bench.Click(true);
    REQUIRE(bench.Answer(elements.sockets[0]));
    bench.Click(true);
    REQUIRE(bench.Answer(elements.sockets[2]));
    CHECK(SelectedSockets(bench, both));
    bench.Click(true);
    REQUIRE(bench.Answer(elements.sockets[0]));
    CHECK(SelectedSockets(bench, last));

    bench.Click(true);
    REQUIRE(bench.Answer(elements.sphere));
    bench.Click(true);
    REQUIRE(bench.Answer(elements.box));
    CHECK(SelectedSockets(bench, {}) && bench.collision.Selected().Size() == 2u);
    bench.Click(true);
    REQUIRE(bench.Answer(elements.sphere));
    CHECK(bench.collision.Selected().Size() == 1u && bench.collision.IsSelected(BoxShape));
}

// 누른 칸이 비었어도 둘레에 요소가 있으면 고른다.
TEST(StaticMeshViewPick_FindsNearbyElement) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const Elements elements(bench);
    const uint32 first[] = {0};
    bench.Click();
    REQUIRE(bench.Answer(elements.sockets[0], 0));
    CHECK(SelectedSockets(bench, first));
}

// 다른 단추의 클릭은 고르기를 바꾸지 않는다.
TEST(StaticMeshViewPick_OnlyLeftButton) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const Elements elements(bench);
    bench.screen->Click(input::MouseButton::Right);
    REQUIRE(bench.Answer(elements.sockets[0]));
    CHECK(SelectedSockets(bench, {}));
}

// 빈 곳은 가까운 변을 고르고 소켓과 형상을 비운다. UV 상자에는 그 변의 짝이 놓인다.
TEST(StaticMeshViewPick_SelectsEdge) {
    ViewBench bench;
    REQUIRE(bench.ready && PlaceQuad(bench));
    const Elements elements(bench);
    bench.tool.Views().SetUvChannel(Optional<uint32>(0));
    bench.Click();
    REQUIRE(bench.Answer(elements.sockets[0]));
    bench.Click();
    REQUIRE(bench.Answer(0));
    REQUIRE(bench.tool.SelectedEdges().Size() == 1u);
    const editor::MeshEdge bottom{0, 1};
    CHECK(bench.tool.SelectedEdges()[0] == bottom && SelectedSockets(bench, {}));
    REQUIRE(bench.Draw());
    CHECK(bench.LineCount(RenderDepthGroup::World, EdgeColor) == 1u);
    const auto selected = bench.tool.Overlay()->SelectedUvEdges();
    REQUIRE(selected.Size() == 1u);
    CHECK(selected[0].a == Vec2(0.0f, 0.0f) && selected[0].b == Vec2(1.0f, 0.0f));

    // Shift는 이미 고른 것을 두고, Ctrl은 뺀다.
    bench.Click(false, true);
    REQUIRE(bench.Answer(0));
    CHECK(bench.tool.SelectedEdges().Size() == 1u);
    bench.Click(true);
    REQUIRE(bench.Answer(0));
    CHECK(bench.tool.SelectedEdges().IsEmpty());

    // 소켓을 누르면 고른 변을 비운다.
    bench.Click();
    REQUIRE(bench.Answer(0));
    CHECK(bench.tool.SelectedEdges().Size() == 1u);
    bench.Click();
    REQUIRE(bench.Answer(elements.sockets[0]));
    CHECK(bench.tool.SelectedEdges().IsEmpty());
}

// 가까운 변이 없으면 고른 것을 모두 비운다. Ctrl이나 Shift를 눌렀으면 고른 변은 남는다.
TEST(StaticMeshViewPick_MissClears) {
    ViewBench bench;
    REQUIRE(bench.ready && PlaceQuad(bench));
    bench.Click();
    REQUIRE(bench.Answer(0));
    REQUIRE(bench.tool.SelectedEdges().Size() == 1u);
    // 카메라를 옮겨 같은 자리가 메시 밖이 되게 한다.
    editor::EditorViewportCamera camera = bench.Viewport().View().Navigation().Camera();
    camera.ortho.location = camera.ortho.location + Vec3d(0.0, -500.0, 0.0);
    REQUIRE(bench.Viewport().View().Navigation().SetCamera(camera));
    bench.Click(true);
    REQUIRE(bench.Answer(0));
    CHECK(bench.tool.SelectedEdges().Size() == 1u);
    bench.Click();
    REQUIRE(bench.Answer(0));
    CHECK(bench.tool.SelectedEdges().IsEmpty());
}

// 답이 오는 사이 문서나 그리는 메시가 바뀐 클릭은 없던 일이다. 메시가 바뀌면 고른 변도 비운다.
TEST(StaticMeshViewPick_StaleAnswer) {
    ViewBench bench;
    REQUIRE(bench.ready && PlaceQuad(bench));
    const Elements elements(bench);
    bench.Click();
    REQUIRE(
        bench.scene.EditBox(mesh_socket_test::SocketFieldsOfMesh,
                            [](StaticMesh& mesh) noexcept { (void)mesh.sockets.TryRemoveAt(0); }));
    REQUIRE(bench.Answer(elements.sockets[1]));
    CHECK(SelectedSockets(bench, {}));

    REQUIRE(bench.Draw());
    bench.Click();
    REQUIRE(bench.Answer(0));
    REQUIRE(bench.tool.SelectedEdges().Size() == 1u);
    bench.Click();
    bench.mesh.info.Value().key.lod = 1;
    REQUIRE(bench.Draw());
    CHECK(bench.tool.SelectedEdges().IsEmpty());
    REQUIRE(bench.Answer(0));
    CHECK(bench.tool.SelectedEdges().IsEmpty());
}

// 소켓을 고른 채 정점을 누르면 고른 소켓이 모두 그 정점에 붙는다. 고른 것은 그대로다.
TEST(StaticMeshViewPick_SnapsSocketsToVertex) {
    ViewBench bench;
    REQUIRE(bench.ready);
    // 정점 1은 (100, 0, 0)이고 법선이 Z, 접선이 X다.
    const auto vertex = [&bench]() noexcept {
        return bench.Draw() ? bench.ElementOf(RenderDepthGroup::World, BoxLines) : 0;
    };
    bench.tool.Views().Toggle(StaticMeshView::Vertices);
    CHECK(vertex() == 0u);
    const uint32 both[] = {1, 0};
    Array<uint32> picked(bench.scene.allocator);
    REQUIRE(picked.TryAppend(both));
    bench.Sockets().Select(Move(picked));
    const uint32 element = vertex();
    REQUIRE(element != 0u);
    const usize records = bench.scene.boxDoc->History().UndoCount();
    bench.Click();
    REQUIRE(bench.Answer(element));
    CHECK(SelectedSockets(bench, both));
    CHECK(bench.scene.boxDoc->History().UndoCount() == records + 1 &&
          bench.scene.boxDoc->History().NextUndoTitle() == StringView("Snap Socket to Vertex"));
    CHECK(bench.scene.ReadBox([](const StaticMesh& mesh) noexcept {
        for (uint32 socket = 0; socket < 2; ++socket) {
            const Quatd turned = mesh.sockets[socket].relativeRotation.ToQuaternion();
            if (mesh.sockets[socket].relativeLocation != Vec3d(100.0, 0.0, 0.0) ||
                !turned.GetAxisY().Equals(Vec3d::UnitZ(), 1.0e-6) ||
                !turned.GetAxisZ().Equals(Vec3d::UnitX(), 1.0e-6)) {
                return false;
            }
        }

        return mesh.sockets[2].relativeLocation == Vec3d(20.0, 5.0, 0.0);
    }));

    // 답이 오는 사이 소켓을 놓으면 없던 일이다.
    bench.Click();
    bench.Sockets().Clear();
    REQUIRE(bench.Answer(element));
    CHECK(bench.scene.boxDoc->History().UndoCount() == records + 1);
}

// 소켓이나 정점을 보지 않거나 고칠 수 없으면 정점은 눌리지 않는다.
TEST(StaticMeshViewPick_VertexNeedsSocketsAndViews) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const auto pickable = [&bench]() noexcept {
        return bench.Draw() && bench.ElementOf(RenderDepthGroup::World, 0) != 0u;
    };
    Array<uint32> picked(bench.scene.allocator);
    REQUIRE(picked.TryPushBack(0));
    bench.Sockets().Select(Move(picked));
    CHECK(!pickable());
    bench.tool.Views().Toggle(StaticMeshView::Vertices);
    CHECK(pickable());
    bench.tool.Views().Toggle(StaticMeshView::Sockets);
    CHECK(!pickable());
    bench.tool.Views().Toggle(StaticMeshView::Sockets);
    bench.scene.boxDoc->SetReadOnly(true);
    CHECK(!pickable());
    bench.scene.boxDoc->SetReadOnly(false);
    CHECK(pickable());
}

// 그리기 전의 클릭은 아무것도 고르지 않는다.
TEST(StaticMeshViewPick_BeforeFirstDraw) {
    ViewBench bench;
    REQUIRE(bench.ready);
    bench.Click();
    REQUIRE(bench.Answer(1));
    CHECK(SelectedSockets(bench, {}) && bench.tool.SelectedEdges().IsEmpty());
}

} // namespace static_mesh_view_pick_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
