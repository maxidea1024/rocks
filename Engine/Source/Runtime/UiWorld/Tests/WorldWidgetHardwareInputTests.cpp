#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiWorld/GameViewportUi.h>
#include <World/Primitives/BoxComponent.generated.h>

#include "IdleViewportHost.h"
#include "InteractionBench.h"

// 플레이어의 마우스·터치·키보드가 월드 위젯에 닿는 길의 시험이다(Docs/Design/UiToolkit 53.11.6절).

namespace rocks::ui {

namespace world_widget_hardware_input_tests_file {

// 100 × 80 화면이 x = 50에서 -X를 본다. 화면 한 픽셀이 월드 1 cm이고, 가운데 (50, 40)이 원점이다.
// 화면 오른쪽이 월드 -Y, 위가 +Z다.
struct HardwareBench : InteractionBench {
    HardwareBench() noexcept : viewport(allocator, host) {
        if (!ready) {
            return;
        }

        ready = false;
        widgets = world->GetSubsystem<WorldWidgetSubsystem>();
        view.rectSize = {100, 80};
        for (double& value : view.viewProjection.m) {
            value = 0;
        }

        // clip.x = -y / 50, clip.y = z / 40, clip.z = x / 100 + 0.5(가까운 쪽이 1), clip.w = 1
        view.viewProjection.m[4] = -1.0 / 50.0;
        view.viewProjection.m[9] = 1.0 / 40.0;
        view.viewProjection.m[2] = 1.0 / 100.0;
        view.viewProjection.m[14] = 0.5;
        view.viewProjection.m[15] = 1.0;
        auto actor = world->SpawnActor<Actor>();
        auto other = world->SpawnActor<Actor>();
        if (!actor || !other || widgets == nullptr) {
            return;
        }

        // layer의 열쇠로만 쓰는 handle이다.
        player = actor.Value();
        secondPlayer = other.Value();
        ready = viewport.Create() && viewport.Resize(100, 80, 1) &&
                viewport.AddPlayerLayer(player) && widgets->SetPlayerView(0, view) &&
                widgets->AttachViewport(viewport);
    }

    bool MakeHardwarePanel(double y, Panel& panel) noexcept {
        return MakePanel(y, panel) &&
               Edit<WorldWidgetComponent>(panel.component,
                                          [](WorldWidgetComponent& widget) noexcept {
                                              widget.SetReceiveHardwareInput(true);
                                              return Result<void>::Success();
                                          }) &&
               Step();
    }

    InputRoute Send(const input::InputEvent& event) noexcept {
        return SendFrom(player, event);
    }

    InputRoute SendFrom(ObjectHandle from, const input::InputEvent& event) noexcept {
        auto routed = viewport.RouteInput(from, event);
        CHECK(routed);
        return routed ? routed.Value() : InputRoute::Consumed;
    }

    InputRoute Down(float x, float y) noexcept {
        return Send(input::InputEvent::MouseDown(input::MouseButton::Left, x, y));
    }

    InputRoute Up(float x, float y) noexcept {
        return Send(input::InputEvent::MouseUp(input::MouseButton::Left, x, y));
    }

    // 위젯의 단추 위에 포인터가 있는지다.
    bool IsHovered(const Panel& panel) noexcept {
        auto& objects = world->Objects();
        ObjectAccessScope scope(world->Access());
        auto component =
            objects.ResolveForWrite<WorldWidgetComponent>(world->Access(), panel.component);
        auto button = objects.Resolve<ButtonWidget>(world->Access(), panel.button);
        if (!component || !button) {
            return false;
        }

        auto element = button.Value().Get().Value()->CachedElement();
        return element &&
               component.Value().Get().Value()->WindowApplication().IsHoveredByAnyUser(*element);
    }

    // 첫 플레이어 layer에 화면 단추를 놓는다. area는 왼쪽 위 자리와 크기다.
    SharedPtr<Button> PlaceButton(Vec4 area) noexcept {
        auto button = SharedPtr<Button>::TryMake(allocator, allocator);
        CanvasSlot slot;
        slot.offset = area;
        slot.alignment = {0, 0};
        if (!button || !viewport.PlayerLayerAt(0)->TryAddSlot(button.Value(), slot) || !Paint()) {
            return {};
        }

        return button.Value();
    }

    // 화면 입력은 마지막으로 그린 자리로 찾는다.
    bool Paint() noexcept {
        return viewport.App().UpdatePaintCache(Geometry::Root({100, 80}, {}), 1.0f).IsOk();
    }

    IdleViewportHost host;
    GameViewportUi viewport;
    WorldWidgetSubsystem* widgets = nullptr;
    WorldWidgetPlayerView view;
    ObjectHandle player;
    ObjectHandle secondPlayer;
};

TEST(UiWorld_MouseClicksHardwareInputWidgets) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel, silent;
    REQUIRE(bench.MakeHardwarePanel(0, panel));
    REQUIRE(bench.MakePanel(45, silent) && bench.Step());

    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(bench.Up(50, 40) == InputRoute::ToUi);
    CHECK(panel.clicks == 1);

    // 켜지 않은 위젯과 빈 곳은 게임 몫이다.
    CHECK(bench.Down(5, 40) == InputRoute::ToGame);
    CHECK(bench.Up(5, 40) == InputRoute::ToGame);
    CHECK(bench.Down(50, 5) == InputRoute::ToGame);
    CHECK(bench.Up(50, 5) == InputRoute::ToGame);
    CHECK(panel.clicks == 1 && silent.clicks == 0);

    // 누른 채 밖으로 끌면 놓을 때까지 위젯이 받고, 밖에서 놓으면 눌리지 않는다.
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(bench.Send(input::InputEvent::MouseMove(50, 5)) == InputRoute::ToUi);
    CHECK(bench.Up(50, 5) == InputRoute::ToUi);
    CHECK(panel.clicks == 1);
    CHECK(bench.Down(50, 5) == InputRoute::ToGame);

    // 떨어진 화면은 월드 위젯을 부르지 않는다.
    bench.widgets->DetachViewport();
    CHECK(bench.Down(50, 40) == InputRoute::ToGame);
    CHECK(panel.clicks == 1);
}

TEST(UiWorld_HardwareInputNeedsAnUncoveredFrontFace) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakeHardwarePanel(0, panel));

    // 뒷면이다.
    const auto turn = [&](double yaw) noexcept {
        return bench.Edit<WorldWidgetComponent>(panel.component,
                                                [&](WorldWidgetComponent& widget) noexcept {
                                                    return widget.SetRelativeRotation(
                                                        Rotator<double>(0, yaw, 0).ToQuaternion());
                                                }) &&
               bench.Step();
    };
    REQUIRE(turn(180));
    CHECK(bench.Down(50, 40) == InputRoute::ToGame);
    CHECK(bench.Up(50, 40) == InputRoute::ToGame);
    REQUIRE(turn(0));

    // 화면 UI 요소가 처리하지 않아도 가린다.
    auto cover = bench.PlaceButton({0, 0, 100, 80});
    REQUIRE(cover);
    cover->SetEnabled(false);
    REQUIRE(bench.Paint());
    (void)bench.Down(50, 40);
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == 0);
    REQUIRE(bench.viewport.PlayerLayerAt(0)->RemoveChild(*cover));
    REQUIRE(bench.Paint());
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(bench.Up(50, 40) == InputRoute::ToUi);
    CHECK(panel.clicks == 1);

    // 장면 물체가 가린다.
    ObjectHandle actor;
    const ObjectHandle box = bench.Add<BoxComponent>(actor);
    REQUIRE(bench.Edit<BoxComponent>(box, [](BoxComponent& component) noexcept {
        auto profiled = component.SetCollisionProfileName("BlockAll");
        if (!profiled) {
            return Move(profiled);
        }

        auto sized = component.SetBoxExtent({5, 5, 5});
        return sized ? component.SetRelativeLocation({20, 0, 0}) : Move(sized);
    }));
    REQUIRE(bench.Step());
    CHECK(bench.Down(50, 40) == InputRoute::ToGame);
    CHECK(bench.Up(50, 40) == InputRoute::ToGame);
    CHECK(panel.clicks == 1);
}

TEST(UiWorld_WorldWidgetsShareKeyboardFocusWithTheScreen) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakeHardwarePanel(0, panel));
    const auto enter = [&]() noexcept {
        const InputRoute route = bench.Send(input::InputEvent::KeyDown(input::Key::Enter));
        (void)bench.Send(input::InputEvent::KeyUp(input::Key::Enter));
        return route;
    };
    CHECK(enter() == InputRoute::ToGame);
    CHECK(bench.viewport.ViewportHasFocus());
    (void)bench.Down(50, 40);
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == 1);
    CHECK(bench.widgets->HasFocus(0));
    CHECK(!bench.viewport.ViewportHasFocus());
    CHECK(enter() == InputRoute::ToUi);
    CHECK(panel.clicks == 2);

    // 빈 곳을 누르면 게임으로 돌아온다.
    (void)bench.Down(50, 5);
    (void)bench.Up(50, 5);
    CHECK(!bench.widgets->HasFocus(0));
    CHECK(enter() == InputRoute::ToGame);

    // 화면 UI가 focus를 얻으면 월드 위젯은 놓는다.
    (void)bench.Down(50, 40);
    (void)bench.Up(50, 40);
    REQUIRE(bench.widgets->HasFocus(0));
    auto button = bench.PlaceButton({0, 0, 10, 10});
    REQUIRE(button);
    REQUIRE(bench.viewport.App().SetFocus(0, button));
    const int32 before = panel.clicks;
    (void)enter();
    CHECK(panel.clicks == before);
    CHECK(!bench.widgets->HasFocus(0));

    // focus를 받지 않는 위젯도 눌린다.
    REQUIRE(bench.Edit<WorldWidgetComponent>(panel.component,
                                             [](WorldWidgetComponent& widget) noexcept {
                                                 widget.SetWindowFocusable(false);
                                                 return Result<void>::Success();
                                             }));
    (void)bench.Down(50, 40);
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == before + 1);
    CHECK(!bench.widgets->HasFocus(0));
}

TEST(UiWorld_StillMouseFollowsMovingWorldWidgets) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakeHardwarePanel(60, panel));
    CHECK(bench.Send(input::InputEvent::MouseMove(50, 40)) == InputRoute::ToGame);
    CHECK(!bench.IsHovered(panel));
    const auto slide = [&](double y) noexcept {
        return bench.Edit<WorldWidgetComponent>(panel.component,
                                                [&](WorldWidgetComponent& widget) noexcept {
                                                    return widget.SetRelativeLocation({0, y, 0});
                                                }) &&
               bench.Step() && bench.widgets->PlaceScreenWidgets().IsOk();
    };
    REQUIRE(slide(0));
    CHECK(bench.IsHovered(panel));
    REQUIRE(slide(60));
    CHECK(!bench.IsHovered(panel));
    REQUIRE(slide(0));
    CHECK(bench.IsHovered(panel));

    // 화면이 마우스를 잃으면 멈춘 자리도 잊는다.
    (void)bench.Send(input::InputEvent::FocusLost());
    CHECK(!bench.IsHovered(panel));
    REQUIRE(slide(1));
    CHECK(!bench.IsHovered(panel));
}

TEST(UiWorld_TouchesAndPlayersPressWorldWidgetsApart) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel left, right;
    REQUIRE(bench.MakeHardwarePanel(25, left) && bench.MakeHardwarePanel(-25, right));
    // 두 손가락이 서로 다른 위젯을 누른다. 하나를 취소해도 다른 것은 눌린다.
    CHECK(bench.Send(input::InputEvent::TouchBegan(0, 25, 40)) == InputRoute::ToUi);
    CHECK(bench.Send(input::InputEvent::TouchBegan(1, 75, 40)) == InputRoute::ToUi);
    (void)bench.Send(input::InputEvent::TouchEnded(0, 25, 40, true));
    CHECK(bench.Send(input::InputEvent::TouchEnded(1, 75, 40)) == InputRoute::ToUi);
    CHECK(left.clicks == 0 && right.clicks == 1);

    // 두 번째 플레이어는 자기 시점의 자리(화면 오른쪽 반)에서 누른다.
    REQUIRE(bench.viewport.AddPlayerLayer(bench.secondPlayer));
    const auto press = [&](float x) noexcept {
        (void)bench.SendFrom(bench.secondPlayer,
                             input::InputEvent::MouseDown(input::MouseButton::Left, x, 40));
        return bench.SendFrom(bench.secondPlayer,
                              input::InputEvent::MouseUp(input::MouseButton::Left, x, 40));
    };
    CHECK(press(62) == InputRoute::ToGame);
    WorldWidgetPlayerView half = bench.view;
    half.rectMin = {50, 0};
    half.rectSize = {50, 80};
    REQUIRE(bench.widgets->SetPlayerView(1, half));
    CHECK(press(62) == InputRoute::ToUi);
    CHECK(left.clicks == 1 && right.clicks == 1);

    // 플레이어를 지우면 누름과 focus가 풀린다.
    (void)bench.Down(25, 40);
    REQUIRE(bench.viewport.RemovePlayerLayer(bench.secondPlayer));
    CHECK(!bench.widgets->HasFocus(0));
    (void)bench.Up(25, 40);
    CHECK(left.clicks == 1);
}

} // namespace world_widget_hardware_input_tests_file

} // namespace rocks::ui
