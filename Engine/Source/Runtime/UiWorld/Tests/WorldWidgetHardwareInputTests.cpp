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
    CHECK(bench.Up(50, 5) == InputRoute::ToGame);
    CHECK(!bench.viewport.IsCaptured());

    // 떨어진 화면은 월드 위젯을 부르지 않는다.
    bench.widgets->DetachViewport();
    CHECK(bench.Down(50, 40) == InputRoute::ToGame);
    CHECK(bench.Up(50, 40) == InputRoute::ToGame);
    CHECK(panel.clicks == 1);
}

TEST(UiWorld_DragsKeepTheirWorldWidget) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakeHardwarePanel(0, panel));

    // 끌어 나간 곳에서 누른 다른 단추도 끄는 위젯의 것이다. focus도 남는다.
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(bench.Send(input::InputEvent::MouseMove(50, 5)) == InputRoute::ToUi);
    CHECK(bench.Send(input::InputEvent::MouseDown(input::MouseButton::Right, 50, 5)) ==
          InputRoute::ToUi);
    CHECK(bench.widgets->HasFocus(0));
    CHECK(bench.Send(input::InputEvent::MouseUp(input::MouseButton::Right, 50, 5)) ==
          InputRoute::ToUi);
    CHECK(bench.Send(input::InputEvent::MouseMove(50, 40)) == InputRoute::ToUi);
    CHECK(bench.Up(50, 40) == InputRoute::ToUi);
    CHECK(panel.clicks == 1);

    // 커서가 창을 나가도 누름은 남고, 누르지 않았으면 hover만 지운다.
    input::InputEvent leave;
    leave.type = input::InputEventType::MouseLeave;
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    (void)bench.Send(leave);
    CHECK(bench.Send(input::InputEvent::MouseMove(50, 40)) == InputRoute::ToUi);
    CHECK(bench.Up(50, 40) == InputRoute::ToUi);
    CHECK(panel.clicks == 2);
    CHECK(bench.IsHovered(panel));
    (void)bench.Send(leave);
    CHECK(!bench.IsHovered(panel));

    // 창 focus를 잃으면 누름을 취소한다.
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    (void)bench.Send(input::InputEvent::FocusLost());
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == 2);
}

TEST(UiWorld_ViewportCaptureReleasesWorldWidgets) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakeHardwarePanel(0, panel));
    (void)bench.Send(input::InputEvent::MouseMove(50, 40));
    REQUIRE(bench.IsHovered(panel));
    // capture한 화면의 포인터는 게임 몫이다. 멈춘 마우스도 다시 가리키지 않는다.
    bench.viewport.CaptureNow();
    REQUIRE(bench.viewport.IsCaptured());
    CHECK(!bench.IsHovered(panel));
    REQUIRE(bench.widgets->PlaceScreenWidgets());
    CHECK(!bench.IsHovered(panel));
    (void)bench.Down(50, 40);
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == 0);

    // 입력을 무시하기 시작하면 누름을 취소한다.
    bench.viewport.SetInputState({}, true);
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    ViewportInputState ignored;
    ignored.ignoreInput = true;
    bench.viewport.SetInputState(ignored, false);
    CHECK(!bench.IsHovered(panel));
    bench.viewport.SetInputState({}, false);
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == 0);
}

// 위젯 처리기는 입력이 오는 도중에 화면을 떼거나, focus를 지우거나, 플레이어를 지울 수 있다. 그
// 뒤에 누름이나 focus가 주인 없이 남지 않아야 한다.
TEST(UiWorld_WorldWidgetHandlersMayReleaseTheirInput) {
    enum class Action : uint8 {
        None,
        Detach,
        ClearFocus,
        RemovePlayer
    };
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakeHardwarePanel(0, panel));
    Action action = Action::None;
    const ObjectHandle player = bench.player;
    REQUIRE(bench.Edit<ButtonWidget>(panel.button, [&](ButtonWidget& button) noexcept {
        auto bound = button.OnPressed().TryAddLambda([&]() noexcept {
            switch (action) {
            case Action::None:
                break;
            case Action::Detach:
                bench.widgets->DetachViewport();
                break;
            case Action::ClearFocus:
                CHECK(bench.viewport.ClearUserFocus(player));
                break;
            case Action::RemovePlayer:
                CHECK(bench.viewport.RemovePlayerLayer(player));
                break;
            }
        });
        return bound ? Result<void>::Success() : Result<void>::Failure(bound.Error());
    }));
    // 위젯 창에 누름과 focus가 남았는지다.
    const auto isHeld = [&]() noexcept {
        bool held = true;
        CHECK(bench.Edit<WorldWidgetComponent>(
            panel.component, [&](WorldWidgetComponent& widget) noexcept {
                auto& app = widget.WindowApplication();
                held = app.HasPointerCapture(PointerSource::Mouse, 0, 0) || app.GetFocus(0);
                return Result<void>::Success();
            }));
        return held;
    };

    action = Action::ClearFocus;
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(!bench.widgets->HasFocus(0));
    CHECK(bench.Up(50, 40) == InputRoute::ToUi);
    CHECK(!isHeld());
    CHECK(panel.clicks == 1);

    action = Action::Detach;
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(!isHeld());
    CHECK(bench.Up(50, 40) == InputRoute::ToGame);
    CHECK(panel.clicks == 1);
    REQUIRE(bench.widgets->AttachViewport(bench.viewport));

    action = Action::RemovePlayer;
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(!isHeld());
    CHECK(bench.viewport.RouteInput(player, input::InputEvent::MouseMove(50, 40)).Error() ==
          ErrorCode::NotFound);

    // 다시 더한 플레이어는 처음부터 누른다.
    action = Action::None;
    REQUIRE(bench.viewport.AddPlayerLayer(player));
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(bench.Up(50, 40) == InputRoute::ToUi);
    CHECK(panel.clicks == 2);
}

TEST(UiWorld_GamepadsDriveTheFocusedWorldWidget) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakeHardwarePanel(0, panel));
    const auto pad = [&](bool south) noexcept {
        input::GamepadSnapshot state;
        state.connected = true;
        state.buttons = south ? 1u << static_cast<uint32>(input::GamepadButton::South) : 0;
        return bench.Send(input::InputEvent::Gamepad(0, state));
    };
    CHECK(pad(true) == InputRoute::ToGame);
    (void)bench.Down(50, 40);
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == 1);
    REQUIRE(bench.widgets->HasFocus(0));

    // focus를 얻기 전부터 누르고 있던 단추는 새 누름이 아니다.
    (void)pad(true);
    (void)pad(false);
    CHECK(panel.clicks == 1);
    CHECK(pad(true) == InputRoute::ToUi);
    (void)pad(false);
    CHECK(panel.clicks == 2);

    // 누른 채 focus를 잃으면 눌리지 않고, 다음 누름은 게임 몫이다.
    (void)pad(true);
    REQUIRE(bench.viewport.ClearUserFocus(bench.player));
    (void)pad(false);
    CHECK(panel.clicks == 2);
    CHECK(pad(true) == InputRoute::ToGame);
}

TEST(UiWorld_DisabledActorsHideTheirWorldWidgets) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel panel;
    REQUIRE(bench.MakeHardwarePanel(0, panel));
    ObjectHandle owner;
    REQUIRE(bench.Edit<WorldWidgetComponent>(panel.component,
                                             [&](WorldWidgetComponent& widget) noexcept {
                                                 owner = widget.GetOwner();
                                                 return Result<void>::Success();
                                             }));
    const auto enable = [&](bool enabled) noexcept {
        return bench.Edit<Actor>(owner, [&](Actor& actor) noexcept {
            return actor.SetEnabled(enabled);
        }) && bench.Step();
    };
    REQUIRE(enable(false));
    CHECK(bench.Down(50, 40) == InputRoute::ToGame);
    CHECK(bench.Up(50, 40) == InputRoute::ToGame);
    CHECK(panel.clicks == 0);
    REQUIRE(enable(true));
    CHECK(bench.Down(50, 40) == InputRoute::ToUi);
    CHECK(bench.Up(50, 40) == InputRoute::ToUi);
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

    // focus를 받지 않는 화면 단추를 눌러도 월드 위젯은 focus를 놓는다.
    REQUIRE(bench.viewport.App().SetFocus(0, SharedPtr<Element>{}));
    button->SetFocusable(false);
    (void)bench.Down(50, 40);
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == before + 1);
    REQUIRE(bench.widgets->HasFocus(0));
    (void)bench.Down(5, 5);
    (void)bench.Up(5, 5);
    CHECK(!bench.widgets->HasFocus(0));

    // focus를 받지 않는 위젯도 눌린다.
    REQUIRE(bench.Edit<WorldWidgetComponent>(panel.component,
                                             [](WorldWidgetComponent& widget) noexcept {
                                                 widget.SetWindowFocusable(false);
                                                 return Result<void>::Success();
                                             }));
    (void)bench.Down(50, 40);
    (void)bench.Up(50, 40);
    CHECK(panel.clicks == before + 2);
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

// 왼쪽 위젯 단추의 왼쪽 자리와 끌기 문턱을 넘는 이동이다(둘 다 단추 안).
constexpr float TouchHoverLeft = 21;
constexpr float TouchHoverSlide = 8;

// 손가락의 hover는 그 손가락이 가리키는 위젯에만 있다(Docs/Design/UiToolkit 20.18절).
TEST(UiWorld_TouchHoverMovesBetweenWorldWidgets) {
    HardwareBench bench;
    REQUIRE(bench.ready);
    InteractionBench::Panel left, right;
    REQUIRE(bench.MakeHardwarePanel(25, left) && bench.MakeHardwarePanel(-25, right));
    // Precise 단추는 문턱을 넘어 움직이면 누름을 놓는다. 그 뒤 이동은 손가락 아래 위젯으로 간다.
    REQUIRE(bench.Edit<ButtonWidget>(left.button, [](ButtonWidget& button) noexcept {
        return button.SetInputMethods(ButtonClickMethod::DownAndUp, ButtonClickMethod::Precise,
                                      ButtonPressMethod::DownAndUp);
    }));
    (void)bench.Send(input::InputEvent::TouchBegan(0, TouchHoverLeft, 40));
    CHECK(bench.IsHovered(left) && !bench.IsHovered(right));
    (void)bench.Send(input::InputEvent::TouchMoved(0, TouchHoverLeft + TouchHoverSlide, 40));
    CHECK(bench.IsHovered(left));
    (void)bench.Send(input::InputEvent::TouchMoved(0, 75, 40));
    CHECK(!bench.IsHovered(left) && bench.IsHovered(right));
    (void)bench.Send(input::InputEvent::TouchEnded(0, 75, 40));
    CHECK(!bench.IsHovered(left) && !bench.IsHovered(right) && left.clicks == 0);

    // 잡고 있는 동안 가리킬 수 없게 된 위젯이 누름을 놓으면 뗌이 오지 않는다. hover도 남지 않는다.
    (void)bench.Send(input::InputEvent::TouchBegan(0, TouchHoverLeft, 40));
    REQUIRE(bench.IsHovered(left));
    REQUIRE(
        bench.Edit<WorldWidgetComponent>(left.component, [](WorldWidgetComponent& widget) noexcept {
            widget.SetReceiveHardwareInput(false);
            return Result<void>::Success();
        }));
    (void)bench.Send(input::InputEvent::TouchMoved(0, TouchHoverLeft + TouchHoverSlide, 40));
    (void)bench.Send(input::InputEvent::TouchEnded(0, TouchHoverLeft + TouchHoverSlide, 40));
    CHECK(!bench.IsHovered(left));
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
