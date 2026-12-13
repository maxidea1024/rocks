#include "RenderSceneTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <WorldIntegration/Components/ArrowComponent.generated.h>
#include <WorldIntegration/Components/ArrowComponent.h>
#include <WorldIntegration/Components/DrawFrustumComponent.generated.h>
#include <WorldIntegration/Components/DrawFrustumComponent.h>

// 렌더 장면의 시각화 컴포넌트 시험이다(Docs/Design/Renderer 39.5e절 RS13d2a): 게임 World 기본
// (hiddenInGame)은 없고, 보이면 Normal 집합에 Arrow 삼각형 94(UE 원뿔 32 + 원기둥 62)·DrawFrustum
// 선 12다. 화면 크기 배율은 가까운 view에서 줄이고, Editor World는 숨김과 상관없이 Editor 집합이다.
namespace rocks::test::render_scene_visualizer_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr usize ArrowTriangles = 32 + 15 * 2 + 16 * 2;
constexpr usize FrustumLines = 12;
constexpr double VisualizerTolerance = 1.0e-3;

// 집합 삼각형 꼭짓점의 가장 큰 x다.
double MaxTriangleX(const render::RenderSimpleElementSet& set) noexcept {
    double maxX = -1.0e30;
    for (const render::RenderSimpleTriangle& triangle : set.triangles) {
        maxX = math::Max(maxX, math::Max(triangle.a.x, math::Max(triangle.b.x, triangle.c.x)));
    }

    return maxX;
}

// 가까운 카메라(원점 뒤 100 cm, +X를 봄, 90° 시야)다.
bool NearView(void*, World&, render::ViewDesc& view) noexcept {
    view.cameraLocation = Vec3d(-100.0, 0.0, 0.0);
    view.renderSize = IntVec2(256, 256);
    return true;
}

TEST(WorldIntegration_RenderSceneSendsVisualizers) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    World& world = *rig.world;
    auto actor = world.SpawnActor<SceneActor>();
    REQUIRE(actor);
    auto arrow = world.AddComponent<ArrowComponent>(actor.Value());
    auto frustum = world.AddComponent<DrawFrustumComponent>(actor.Value());
    REQUIRE(arrow && frustum);
    REQUIRE(rig.scene->LiveVisualizers() == 2);

    // 기본은 게임에서 숨는다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(world.With<ArrowComponent>(
        arrow.Value(), [](ArrowComponent& value) noexcept { value.SetHiddenInGame(false); }));
    REQUIRE(
        world.With<DrawFrustumComponent>(frustum.Value(), [](DrawFrustumComponent& value) noexcept {
            value.SetHiddenInGame(false);
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    const render::RenderSimpleElementSet& set = frame.packets[0].simpleElements[0];
    CHECK(set.collection == render::RenderSimpleElementCollection::Normal &&
          set.group == render::RenderDepthGroup::World);
    REQUIRE(set.triangles.Size() == ArrowTriangles && set.lines.Size() == FrustumLines);
    // 화살표 끝은 크기 1 × 길이 80, 색은 기본 빨강이다.
    CHECK(math::Abs(MaxTriangleX(set) - ArrowComponent::DefaultArrowLength) <= VisualizerTolerance);
    CHECK(set.triangles[0].color == render::RenderSimpleColor(255, 0, 0));
    // 원평면 모서리: x 1000, |y| 1000 × tan 45°, |z| 그 / 1.333333.
    double maxY = 0.0;
    double maxZ = 0.0;
    double maxX = 0.0;
    for (const render::RenderSimpleLine& line : set.lines) {
        maxX = math::Max(maxX, math::Max(line.start.x, line.end.x));
        maxY = math::Max(maxY, math::Max(math::Abs(line.start.y), math::Abs(line.end.y)));
        maxZ = math::Max(maxZ, math::Max(math::Abs(line.start.z), math::Abs(line.end.z)));
    }

    CHECK(math::Abs(maxX - 1000.0) <= VisualizerTolerance);
    CHECK(math::Abs(maxY - 1000.0) <= VisualizerTolerance);
    CHECK(math::Abs(maxZ - 1000.0 / DrawFrustumComponent::DefaultFrustumAspectRatio) <= 1.0e-2);
    rig.connection->Commit(true);

    // 화면 크기 배율: W = 100, Radius = 100 × 0.0025 / 1 = 0.25 → 화살표 길이 20.
    REQUIRE(world.With<ArrowComponent>(
        arrow.Value(), [](ArrowComponent& value) noexcept { value.SetScreenSizeScaled(true); }));
    REQUIRE(world.Tick(1.0 / 60.0));
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &NearView, nullptr, frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    CHECK(math::Abs(MaxTriangleX(frame.packets[0].simpleElements[0]) -
                    ArrowComponent::DefaultArrowLength * 0.25) <= VisualizerTolerance);
    rig.connection->Commit(true);

    // 프러스텀을 끄고 화살표를 지우면 없다.
    REQUIRE(
        world.With<DrawFrustumComponent>(frustum.Value(), [](DrawFrustumComponent& value) noexcept {
            value.SetFrustumEnabled(false);
        }));
    REQUIRE(world.DestroyComponent(arrow.Value()));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    CHECK(rig.scene->LiveVisualizers() == 1);
    rig.connection->Commit(true);
}

// 편집 World는 hiddenInGame이어도 보이고 편집 수집(PC9a)이다.
TEST(WorldIntegration_RenderSceneEditorVisualizers) {
    SceneRig rig;
    REQUIRE(rig.StartConnection());
    WorldDesc desc;
    desc.name = "RenderSceneEditor";
    desc.context = {0x52534345ull, 3};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.kind = WorldKind::Editor;
    desc.subsystems = Span<const WorldSubsystemType>(rig.subsystems, SceneRigSubsystemCount);
    auto created = UniquePtr<World>::TryMake(rig.allocator, rig.allocator, rig.types, desc);
    REQUIRE(created && created.Value()->Initialize());
    rig.secondWorld = Move(created.Value());
    World& editor = *rig.secondWorld;
    auto* scene = editor.GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(scene != nullptr && scene->AttachConnection(rig.connection.Get()));
    auto actor = editor.SpawnActor<SceneActor>();
    REQUIRE(actor);
    REQUIRE(editor.AddComponent<ArrowComponent>(actor.Value()));
    RenderSceneFrame frame;
    (void)rig.arena.Reset();
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    REQUIRE(!frame.packets.IsEmpty());
    const render::RendererFramePacket* packet = nullptr;
    for (const render::RendererFramePacket& candidate : frame.packets) {
        if (candidate.scene == scene->SceneId()) {
            packet = &candidate;
        }
    }

    REQUIRE(packet != nullptr && packet->simpleElements.Size() == 1);
    CHECK(packet->simpleElements[0].collection == render::RenderSimpleElementCollection::Editor);
    CHECK(packet->simpleElements[0].triangles.Size() == ArrowTriangles);
    rig.connection->Commit(true);
    REQUIRE(scene->AttachConnection(nullptr));
}

} // namespace rocks::test::render_scene_visualizer_tests_file
