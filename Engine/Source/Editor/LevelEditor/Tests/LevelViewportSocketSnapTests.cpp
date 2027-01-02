#include "../Private/Viewport/LevelViewportInteraction.h"
#include "../Private/Viewport/LevelViewportSocketSnap.h"
#include "LevelViewportDragTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <UiFramework/Application/Commands.h>
#include <World/Camera/SpringArmComponent.generated.h>
#include <World/Camera/SpringArmComponent.h>

// 소켓 스냅의 시험이다(Docs/Design/RocksStrata 42.11절 9): 마름모를 그리는 대상, 누른 소켓을 찾는
// 규칙, 붙인 자리와 크기, 거부, 실제 패널의 클릭. 소켓은 카메라 팔의 끝이다.
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_socket_snap_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

constexpr usize DiamondLines = 12;
constexpr double Reach = 5.0;
constexpr double Tolerance = 1.0e-6;
constexpr float ArmLength = 40.0f;

struct SocketScene {
    explicit SocketScene(AssetEnv& env) noexcept : drag(env) {
        if (!drag.ready) {
            return;
        }

        target = drag.Place(Vec3d(0.0, 60.0, 20.0));
        arm = AddArm(target);
        projection = EditorViewportProjection::Make(drag.panel->Viewport().Navigation().Camera(),
                                                    drag.panel->Viewport().PixelSize());
        ready = !arm.IsNull() && projection.HasValue();
    }

    ObjectHandle AddArm(ObjectHandle actor) noexcept {
        World& world = *drag.world;
        auto added = world.AddComponent<SpringArmComponent>(actor);
        if (!added) {
            return {};
        }

        const bool placed =
            world
                .With<SpringArmComponent>(added.Value(),
                                          [&](SpringArmComponent& value) noexcept {
                                              CHECK(value.SetTargetArmLength(ArmLength));
                                              return value.AttachTo(
                                                  ViewportPanelRoot(world, actor),
                                                  AttachmentRules::KeepRelativeTransform(), {});
                                          })
                .IsOk();
        world.FlushDeferredEditEffects();
        return placed ? added.Value() : ObjectHandle();
    }

    Vec3d SocketAt(ObjectHandle component) noexcept {
        auto place =
            drag.world->With<SceneComponent>(component, [](const SceneComponent& value) noexcept {
                return value.GetSocketTransform(SpringArmComponent::SocketName,
                                                TransformSpace::World);
            });
        CHECK(place);
        return place ? place.Value().translation : Vec3d();
    }

    Vec3d RootAt(ObjectHandle actor) noexcept {
        return ViewportPanelWorldLocation(*drag.world, ViewportPanelRoot(*drag.world, actor));
    }

    usize LineCount() noexcept {
        SceneViewElements out(drag.allocator);
        CHECK(AppendLevelSockets(drag.allocator, *drag.world, out));
        return out.Lines(render::RenderDepthGroup::Foreground).Size();
    }

    // 마름모의 위 꼭짓점이 놓인 픽셀이다.
    Vec2d TopPixel(ObjectHandle component) noexcept {
        const Optional<Vec2d> pixel =
            projection->WorldToPixel(SocketAt(component) + Vec3d(0.0, 0.0, 2.0));
        CHECK(pixel);
        return pixel ? *pixel : Vec2d();
    }

    ObjectHandle Find(const Vec2d& pixel) noexcept {
        auto found = FindLevelSocket(drag.allocator, *drag.world, *projection, pixel, Reach);
        CHECK(found);
        return found && found.Value() ? found.Value()->component : ObjectHandle();
    }

    CommandResult Attach(ObjectHandle actor, ObjectHandle component) noexcept {
        LevelSocket socket(drag.allocator);
        socket.actor = actor;
        socket.component = component;
        CHECK(socket.name.TryAssign(SpringArmComponent::SocketName));
        return AttachSelectionToSocket(drag.Target(), socket, &drag.notifications);
    }

    DragScene drag;
    ObjectHandle target;
    ObjectHandle arm;
    Optional<EditorViewportProjection> projection;
    bool ready = false;
};

} // namespace

// 보이는 Actor의 소켓마다 선 열둘이다. 숨기거나 지우면 그리지 않는다.
TEST(LevelViewportSocketSnap_DrawsVisibleSockets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SocketScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.LineCount() == DiamondLines);

    const ObjectHandle other = scene.drag.Place(Vec3d(0.0, -60.0, 0.0));
    REQUIRE(!scene.AddArm(other).IsNull());
    CHECK(scene.LineCount() == DiamondLines * 2);

    REQUIRE(scene.drag.world->With<Actor>(
        other, [](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); }));
    scene.drag.world->FlushDeferredEditEffects();
    CHECK(scene.LineCount() == DiamondLines);
    REQUIRE(scene.drag.world->DestroyActor(scene.target));
    CHECK(scene.LineCount() == 0);
}

// 선에서 정한 픽셀 안만 누른 것이고, 숨긴 것은 눌리지 않는다.
TEST(LevelViewportSocketSnap_FindsTheSocketUnderTheCursor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SocketScene scene(env);
    REQUIRE(scene.ready);
    const Vec2d top = scene.TopPixel(scene.arm);
    CHECK(scene.Find(top) == scene.arm);
    CHECK(scene.Find(top - Vec2d(0.0, Reach - 1.0)) == scene.arm);
    CHECK(scene.Find(top - Vec2d(0.0, Reach + 1.0)).IsNull());

    REQUIRE(scene.drag.world->With<Actor>(
        scene.target, [](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); }));
    scene.drag.world->FlushDeferredEditEffects();
    CHECK(scene.Find(top).IsNull());
}

// 소켓 자리로 옮기고 월드 크기는 지킨다. 실행 취소 한 번에 돌아간다.
TEST(LevelViewportSocketSnap_AttachMovesToTheSocket) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SocketScene scene(env);
    REQUIRE(scene.ready);
    World& world = *scene.drag.world;
    REQUIRE(world.With<SceneComponent>(ViewportPanelRoot(world, scene.target),
                                       [](SceneComponent& value) noexcept {
                                           return value.SetRelativeScale(Vec3d(2.0, 2.0, 2.0));
                                       }));
    world.FlushDeferredEditEffects();
    const ObjectHandle root = ViewportPanelRoot(world, scene.drag.source);
    const Vec3d before = scene.RootAt(scene.drag.source);

    REQUIRE(scene.Attach(scene.target, scene.arm).IsSuccess());
    CHECK(scene.drag.ParentOf(root) == scene.arm);
    CHECK((scene.RootAt(scene.drag.source) - scene.SocketAt(scene.arm)).Length() <= Tolerance);
    const auto placed = world.With<SceneComponent>(
        root, [](const SceneComponent& value) noexcept { return value.TryWorldTransform(); });
    REQUIRE(placed);
    CHECK((placed.Value().scale - Vec3d(1.0, 1.0, 1.0)).Length() <= Tolerance);
    CHECK(scene.drag.list->Count() == 0);

    REQUIRE(scene.drag.Undo());
    CHECK(scene.drag.ParentOf(root).IsNull());
    CHECK((scene.RootAt(scene.drag.source) - before).Length() <= Tolerance);
}

// 이미 붙은 Actor도 같은 부모의 다른 소켓으로 옮긴다.
TEST(LevelViewportSocketSnap_MovesBetweenSocketsOfOneActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SocketScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle second = scene.AddArm(scene.target);
    REQUIRE(!second.IsNull());
    REQUIRE(scene.Attach(scene.target, scene.arm).IsSuccess());
    REQUIRE(scene.Attach(scene.target, second).IsSuccess());
    CHECK(scene.drag.ParentOf(ViewportPanelRoot(*scene.drag.world, scene.drag.source)) == second);
    CHECK(scene.drag.list->Count() == 0);
}

// 자기 소켓에는 붙지 않고 알림 하나가 나온다. 함께 고른 나머지는 붙는다.
TEST(LevelViewportSocketSnap_RefusalIsShownAndTheRestAttach) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SocketScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle both[] = {scene.target, scene.drag.source};
    REQUIRE(OutlinerActions::Select(scene.drag.Target(), both).IsSuccess());
    REQUIRE(scene.Attach(scene.target, scene.arm).IsSuccess());
    CHECK(scene.drag.list->Count() == 1);
    CHECK(scene.drag.ParentOf(ViewportPanelRoot(*scene.drag.world, scene.drag.source)) ==
          scene.arm);
    CHECK(scene.drag.ParentOf(ViewportPanelRoot(*scene.drag.world, scene.target)).IsNull());
}

// 고른 것이 없으면 기록이 생기지 않는다.
TEST(LevelViewportSocketSnap_NothingSelectedChangesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SocketScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(OutlinerActions::Select(scene.drag.Target(), {}).IsSuccess());
    const auto revision = scene.drag.Document().Revision();
    CHECK(scene.Attach(scene.target, scene.arm).IsSuccess());
    CHECK(scene.drag.Document().Revision() == revision);
}

// 명령을 켠 동안만 패널이 그리고, 왼쪽 클릭만 붙인다.
TEST(LevelViewportSocketSnap_PanelUsesTheCommand) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SocketScene scene(env);
    REQUIRE(scene.ready);
    LevelViewportPanel& panel = *scene.drag.panel;
    const ui::CommandList& commands = *panel.Commands();
    const auto parent = [&]() noexcept {
        return scene.drag.ParentOf(ViewportPanelRoot(*scene.drag.world, scene.drag.source));
    };
    const auto lineCount = [&]() noexcept {
        SceneViewElements out(scene.drag.allocator);
        render::ViewDesc view[1];
        CHECK(scene.drag.scene.views.FillViews(*scene.drag.world, view) == 1);
        CHECK(scene.drag.scene.views.DrawViewElements(view[0], out));
        return out.Lines(render::RenderDepthGroup::Foreground).Size();
    };
    EditorViewportClick click;
    click.pointer.dpiScale = panel.Viewport().DpiScale();
    click.pointer.pixel = scene.TopPixel(scene.arm);

    const usize without = lineCount();
    panel.Interaction()->OnClick(click);
    CHECK(parent().IsNull());

    REQUIRE(!commands.IsChecked(EditorViewportSocketSnappingCommand));
    REQUIRE(commands.Execute(EditorViewportSocketSnappingCommand));
    CHECK(commands.IsChecked(EditorViewportSocketSnappingCommand));
    CHECK(lineCount() == without + DiamondLines);
    click.button = EditorViewportButton::Right;
    panel.Interaction()->OnClick(click);
    CHECK(parent().IsNull());
    click.button = EditorViewportButton::Left;
    panel.Interaction()->OnClick(click);
    CHECK(parent() == scene.arm);
    CHECK(scene.drag.Selection().Contains(scene.drag.source));

    REQUIRE(commands.Execute(EditorViewportSocketSnappingCommand));
    CHECK(!commands.IsChecked(EditorViewportSocketSnappingCommand));
}

} // namespace level_viewport_socket_snap_tests_file

#endif
