#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetInteractionComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/World.h>

#include "InteractionBench.h"

// 월드 위젯 포인터 시험이다(Docs/Design/UiToolkit 53.11.5절): 광선으로 고르기, 누름과 놓음, 가상
// 사용자 분리, 가리는 물체와 소유 Actor의 충돌체, 끄기, 일시 정지, 시점 광선.

namespace rocks::ui {

namespace world_widget_interaction_tests_file {

TEST(UiWorld_InteractionPressesTheWidgetItPointsAt) {
    InteractionBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel left, right;
    REQUIRE(bench.MakePanel(0, left) && bench.MakePanel(60, right));
    const ObjectHandle pointer = bench.MakePointer(0, 0);
    REQUIRE(!pointer.IsNull());
    int32 changes = 0;
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
            auto bound = laser.hoveredWidgetChanged.TryAddLambda(
                [&](WeakObjectRef<WorldWidgetComponent>,
                    WeakObjectRef<WorldWidgetComponent>) noexcept { ++changes; });
            return bound ? Result<void>::Success() : Result<void>::Failure(bound.Error());
        }));
    REQUIRE(bench.Aim(pointer, 5));
    CHECK(bench.Hovered(pointer) == left.component);
    CHECK(changes == 1);
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer, [](WorldWidgetInteractionComponent& laser) noexcept {
            CHECK(laser.IsOverInteractable() && laser.IsOverHitTestVisible());
            CHECK(laser.LocalHitLocation() == Vec2(15, 10));
            CHECK(laser.VirtualUser() == WorldWidgetInteractionComponent::FirstVirtualUser);
            return Result<void>::Success();
        }));
    CHECK(bench.Press(pointer));
    // 이미 누른 단추는 다시 누르지 않는다.
    CHECK(!bench.Press(pointer));
    CHECK(bench.Release(pointer));
    CHECK(left.clicks == 1);

    // 누른 채 다른 위젯으로 넘어가면 누른 위젯이 놓음을 받는다. 밖에서 놓았으니 눌리지 않는다.
    CHECK(bench.Press(pointer));
    REQUIRE(bench.Aim(pointer, 60));
    CHECK(bench.Hovered(pointer) == right.component);
    CHECK(bench.Release(pointer));
    CHECK(left.clicks == 1 && right.clicks == 0);

    // 위젯 밖을 보면 아무것도 가리키지 않는다.
    REQUIRE(bench.Aim(pointer, 200));
    CHECK(bench.Hovered(pointer).IsNull());
    CHECK(!bench.Press(pointer));
    CHECK(!bench.Release(pointer));
    CHECK(changes == 3);

    // 너무 멀면 닿지 않는다.
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer, [](WorldWidgetInteractionComponent& laser) noexcept {
            CHECK(laser.SetInteractionDistance(0).Error() == ErrorCode::InvalidArgument);
            return laser.SetInteractionDistance(50);
        }));
    REQUIRE(bench.Aim(pointer, 0));
    CHECK(bench.Hovered(pointer).IsNull());
}

TEST(UiWorld_InteractionKeepsVirtualUsersApart) {
    InteractionBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakePanel(0, panel));
    const ObjectHandle first = bench.MakePointer(0, 0), second = bench.MakePointer(1, 0);
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(bench.Aim(first, 0) && bench.Aim(second, 0));
    CHECK(bench.Press(first));
    // 누르지 않은 포인터의 놓음은 아무 일도 하지 않는다.
    CHECK(!bench.Release(second));
    CHECK(panel.clicks == 0);
    // 단추를 먼저 누른 사용자가 놓을 때까지 다른 사용자의 누름과 놓음은 그 누름을 끝내지 않는다.
    (void)bench.Press(second);
    (void)bench.Release(second);
    CHECK(panel.clicks == 0);
    CHECK(bench.Release(first));
    CHECK(panel.clicks == 1);
    CHECK(bench.Press(second));
    CHECK(bench.Release(second));
    CHECK(panel.clicks == 2);
}

TEST(UiWorld_InteractionSendsKeysTextAndWheelToItsWidget) {
    InteractionBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakePanel(0, panel));
    const ObjectHandle pointer = bench.MakePointer(0, 0);
    REQUIRE(!pointer.IsNull());
    REQUIRE(bench.Aim(pointer, 0));
    const auto enter = [&]() noexcept {
        bool handled = false;
        CHECK(bench.Edit<WorldWidgetInteractionComponent>(
            pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
                auto sent = laser.PressAndReleaseKey(input::Key::Enter);
                handled = sent && sent.Value();
                return sent ? Result<void>::Success() : Result<void>::Failure(sent.Error());
            }));
        return handled;
    };
    // 누르기 전에는 focus가 없다.
    CHECK(!enter());
    CHECK(panel.clicks == 0);
    CHECK(bench.Press(pointer));
    CHECK(bench.Release(pointer));
    CHECK(enter());
    CHECK(panel.clicks == 2);
    // 단추는 글자와 휠을 쓰지 않는다. 오류는 아니다.
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
            CHECK(laser.FocusedWidget() == panel.component);
            auto text = laser.SendText("ab");
            CHECK(text && !text.Value());
            auto wheel = laser.ScrollWheel(1);
            CHECK(wheel && !wheel.Value());
            CHECK(laser.ScrollWheel(platform::PlatformMath::QuietNaN<float>()).Error() ==
                  ErrorCode::InvalidArgument);
            return Result<void>::Success();
        }));
    CHECK(panel.clicks == 2);
}

TEST(UiWorld_InteractionStopsAtBlockersButNotAtItsOwnActor) {
    InteractionBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakePanel(0, panel));
    const ObjectHandle pointer = bench.MakePointer(0, 0);
    REQUIRE(!pointer.IsNull());
    const auto addBox = [&](ObjectHandle actor, ObjectHandle parent, double x) noexcept {
        const ObjectHandle box = bench.Add<BoxComponent>(actor);
        return !box.IsNull() &&
               bench.Edit<BoxComponent>(box, [&](BoxComponent& component) noexcept {
                   if (!parent.IsNull()) {
                       if (auto attached = component.AttachTo(parent); !attached) {
                           return attached;
                       }
                   }

                   auto profiled = component.SetCollisionProfileName("BlockAll");
                   return profiled ? component.SetRelativeLocation({x, 0, 0}) : Move(profiled);
               });
    };
    ObjectHandle hand;
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
            hand = laser.GetOwner();
            return Result<void>::Success();
        }));
    // 자기 Actor의 뿌리에 붙은 상자는 광선을 막지 않는다(포인터가 돌아 있어 로컬 +X가 앞이다).
    REQUIRE(bench.Edit<Actor>(
        hand, [&](Actor& actor) noexcept { return actor.SetRootComponent(pointer); }));
    REQUIRE(addBox(hand, pointer, 20));
    REQUIRE(bench.Aim(pointer, 0));
    CHECK(bench.Hovered(pointer) == panel.component);
    REQUIRE(addBox({}, {}, 50));
    REQUIRE(bench.Step());
    CHECK(bench.Hovered(pointer).IsNull());
}

TEST(UiWorld_InteractionReleasesWhenDisabledAndWaitsWhilePaused) {
    InteractionBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakePanel(0, panel));
    const ObjectHandle pointer = bench.MakePointer(0, 0);
    REQUIRE(!pointer.IsNull());
    REQUIRE(bench.Aim(pointer, 0));
    CHECK(bench.Press(pointer));
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer,
        [](WorldWidgetInteractionComponent& laser) noexcept { return laser.SetEnabled(false); }));
    CHECK(bench.Hovered(pointer).IsNull());
    CHECK(!bench.Release(pointer));
    CHECK(panel.clicks == 0);
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer,
        [](WorldWidgetInteractionComponent& laser) noexcept { return laser.SetEnabled(true); }));
    REQUIRE(bench.Step());
    CHECK(bench.Hovered(pointer) == panel.component);

    // 멈춘 World에서는 멈춰도 도는 위젯만 가리킨다.
    bench.world->Clock().SetPaused(true);
    REQUIRE(bench.Step());
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer,
        [](WorldWidgetInteractionComponent& laser) noexcept { return laser.UpdatePointer(); }));
    CHECK(bench.Hovered(pointer).IsNull());
    bench.world->Clock().SetPaused(false);
    REQUIRE(bench.Step());
    CHECK(bench.Hovered(pointer) == panel.component);
}

TEST(UiWorld_InteractionUsesTheGivenHitResult) {
    InteractionBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakePanel(0, panel));
    const ObjectHandle pointer = bench.MakePointer(0, 0);
    REQUIRE(!pointer.IsNull());
    HitResult hit;
    hit.component = panel.component;
    hit.impactPoint = {0, 10, 5};
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
            laser.SetSource(WidgetInteractionSource::Custom);
            laser.SetCustomHitResult(hit);
            return laser.UpdatePointer();
        }));
    CHECK(bench.Hovered(pointer) == panel.component);
    REQUIRE(bench.Edit<WorldWidgetInteractionComponent>(
        pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
            CHECK(laser.LocalHitLocation() == Vec2(10, 5));
            // 플레이어가 없는 소유자는 화면에서 광선을 만들 수 없다.
            laser.SetSource(WidgetInteractionSource::CenterScreen);
            return laser.UpdatePointer();
        }));
    CHECK(bench.Hovered(pointer).IsNull());
}

// 단위 행렬 시점은 화면 가운데가 (0, 0)이고 가까운 면이 z = 1이다.
TEST(UiWorld_PlayerViewMakesRaysThroughPixels) {
    WorldWidgetPlayerView view;
    view.rectMin = {10, 20};
    view.rectSize = {100, 80};
    Vec3d start, direction;
    REQUIRE(view.RayThrough({60, 60}, start, direction));
    CHECK(start == Vec3d(0, 0, 1));
    CHECK(direction == Vec3d(0, 0, -1));
    REQUIRE(view.RayThrough({10, 20}, start, direction));
    CHECK(start == Vec3d(-1, 1, 1));
    for (double& value : view.viewProjection.m) {
        value = 0;
    }

    CHECK(!view.RayThrough({60, 60}, start, direction));
}

} // namespace world_widget_interaction_tests_file

} // namespace rocks::ui
