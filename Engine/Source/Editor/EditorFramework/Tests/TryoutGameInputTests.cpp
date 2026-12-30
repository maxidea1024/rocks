#include "../../../Runtime/UiWorld/Tests/FixedTextShaper.h"
#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "../Private/Shell/ShellCommandSets.h"
#include "../Private/Tryout/TryoutGameRunner.h"
#include "../Private/Tryout/TryoutGameScreen.h"

#include <Base/Compiler.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <PlatformWindow/Window.h>
#include <TestSupport/Test.h>
#include <UiCore/CursorService.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>
#include <World/World.h>

// Tryout 게임 화면 입력 시험이다(Docs/Design/RocksStrata 53.5절): 초점 없는 화면은 게임에 입력을
// 주지 않음, 누름·이동·놓음·키가 다음 게임 프레임에 감, 마지막 단추를 놓을 때까지 잡음, 게임 UI의
// 영구 capture가 커서를 잠그고 숨기고 가둠, Mouse Control이 모두 돌려줌, 게임 코드가 잡고 놓음을
// Sync가 옮김, 셸이 capture를 잃음, 세션이 바쁘면 차례를 지켜 미룸, 닫으면 커서가 돌아옴. 게임의
// 편집 칸은 화면이 초점을 가진 동안만 창의 IME와 이어진다(Docs/Design/UiToolkit 53.19절).
#if ROCKS_WITH_EDITOR_DATA

namespace tryout_game_input_tests_file {

using namespace rocks;
using namespace rocks::tryout_session_test;
using asset_test::AssetEnv;
using editor::ShellCommandSets;
using editor::TryoutGameInput;
using editor::TryoutGameInputArgs;
using editor::TryoutGamepads;
using editor::TryoutGameRunner;
using editor::TryoutGameScreen;
using editor::TryoutGameView;
using editor::TryoutSession;
using editor::TryoutStartArgs;
using editor::TryoutState;
using input::InputEvent;
using input::InputEventType;
using input::InputState;
using input::Key;
using input::MouseButton;
using ui::PointerEventType;

namespace {

constexpr uint32 GameInputSessionId = 5350;
constexpr Vec2 ViewSize{320.0f, 180.0f};
// 누르는 자리다.
constexpr Vec2 PressPoint{20.0f, 30.0f};
// 누른 채 옮겨 간 자리다.
constexpr Vec2 DragPoint{24.0f, 25.0f};
// 커서를 잠근 동안의 이동량이다.
constexpr Vec2 LockedDelta{5.0f, -3.0f};
constexpr uint32 TouchFinger = 1;

const EngineSubsystemType EngineTypes[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
const LocalPlayerSubsystemType PlayerTypes[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};

// 셸 창에 적용된 커서 상태를 적는다.
class CursorProbe final : public ui::CursorService {
public:
    Result<void> LockPointer(Vec2 at) noexcept override {
        locked = true;
        lockedAt = at;
        return Result<void>::Success();
    }

    void UnlockPointer(Vec2) noexcept override {
        locked = false;
    }

    Result<void> SetCursorVisible(bool value) noexcept override {
        visible = value;
        return Result<void>::Success();
    }

    Result<void> ConfinePointer(const Optional<IntRect>& value) noexcept override {
        area = value;
        return Result<void>::Success();
    }

    Result<void> MovePointer(Vec2 at) noexcept override {
        ++moves;
        movedTo = at;
        return Result<void>::Success();
    }

    bool IsWindowActive() const noexcept override {
        return active;
    }

    bool active = true;
    bool locked = false;
    Vec2 lockedAt{};
    bool visible = true;
    Optional<IntRect> area;
    uint32 moves = 0;
    Vec2 movedTo{};
};

// 시험이 누르는 게임패드다. 진동을 적는다.
struct PadRecord {
    input::GamepadSnapshot state{.connected = true};
    bool changed = true;
    uint32 stops = 0;
};

class PadProbe final : public platform::GamepadBackend {
public:
    explicit PadProbe(PadRecord& record) noexcept : record_(record) {
    }

    void Poll(input::InputQueue& queue) noexcept override {
        if (record_.changed) {
            CHECK(queue.Push(InputEvent::Gamepad(0, record_.state)));
            record_.changed = false;
        }
    }

    Result<void> SetMotors(uint32 index, const input::MotorValues& values) noexcept override {
        record_.stops += index == 0 && values == input::MotorValues{} ? 1 : 0;
        return Result<void>::Success();
    }

private:
    PadRecord& record_;
};

// 플레이어를 대신해 세션 안에서 돌리거나 바쁘다고 답한다.
class SessionProbe final : public TryoutGameRunner {
public:
    Result<void> RunInSession(const Delegate<void(Engine&)>& run) noexcept override {
        ++calls;
        if (busy || engine == nullptr) {
            return Result<void>::Failure(busy ? ErrorCode::Busy : ErrorCode::NotReady);
        }

        inside = true;
        run.Execute(*engine);
        inside = false;
        return Result<void>::Success();
    }

    Engine* engine = nullptr;
    bool busy = false;
    // RunInSession 안이다.
    bool inside = false;
    uint32 calls = 0;
};

// 세션 하나와 셸 창 하나에 놓인 게임 화면이다. 세션이 화면보다 먼저 부서진다(Engine이 hook을
// 가리킨다).
struct InputRig {
    explicit InputRig(const TryoutGameInputArgs& input = {}) noexcept
        : scene(env), screen(env.allocator, {.input = input}), app(env.allocator),
          session(env.allocator) {
    }

    ~InputRig() {
        screen.Close();
        if (session.State() == TryoutState::Running) {
            session.RequestStop();
            CHECK(session.Step().IsOk());
        }
    }

    // gameUi면 게임 화면 UI(capture와 커서를 정하는 쪽)를 단다.
    bool Start(bool gameUi) noexcept {
        if (!env.Ready() || !scene.ready || !group.held) {
            return false;
        }

        TryoutStartArgs args = SessionArgs(GameInputSessionId);
        args.hooks = &screen;
        if (gameUi) {
            args.subsystems = EngineTypes;
            args.game.localPlayerSubsystems = PlayerTypes;
        }

        TryoutLevelBody body(env.allocator);
        if (!scene.Copy(body) || !session.Start(Move(args), Move(body)) ||
            session.State() != TryoutState::Running) {
            return false;
        }

        // 게임의 BeginPlay는 화면을 열기 전이다.
        if (asksFocusFirst && screen.Input().Viewport() != nullptr) {
            screen.Input().Viewport()->FocusViewport();
            screen.Input().Viewport()->CaptureNow();
        }

        if (!screen.Open(*session.Client())) {
            return false;
        }

        view = screen.View();
        auto made = SharedPtr<CursorProbe>::TryMake(env.allocator);
        if (!made) {
            return false;
        }

        cursor = made.Value();
        app.SetRoot(view);
        return app.SetCursorService(cursor).IsOk() &&
               view->Arrange(ui::Geometry::Root(ViewSize, {})).IsOk() && Frame();
    }

    // 게임 프레임 하나와 그 뒤의 셸 갱신이다(ShellTryout::TickSession).
    bool Frame() noexcept {
        const bool stepped = session.Step().IsOk();
        screen.Update(*session.Client());
        return stepped;
    }

    bool Pointer(PointerEventType type, Vec2 at, MouseButton button = MouseButton::Left) noexcept {
        return app.RoutePointer({.type = type, .position = at, .button = button}).IsOk();
    }

    // 창이 커서를 잠근 동안의 이동이다.
    bool MoveBy(Vec2 at, Vec2 delta) noexcept {
        ui::PointerEvent moved{.type = PointerEventType::Move, .position = at};
        moved.delta = delta;
        moved.hasDelta = true;
        return app.RoutePointer(moved).IsOk();
    }

    bool SendKey(const InputEvent& event) noexcept {
        return app.RouteKey(0, event).IsOk();
    }

    bool Touch(PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent touched{.type = type, .position = at};
        touched.pointerId = TouchFinger;
        touched.source = ui::PointerSource::Touch;
        return app.RoutePointer(touched).IsOk();
    }

    bool HoldsMouse() const noexcept {
        return app.HasMouseCapture(*view, 0, 0);
    }

    TryoutGameInput& Input() noexcept {
        return screen.Input();
    }

    // 다음 프레임을 기다리는 type 이벤트의 수다.
    uint32 Waiting(InputEventType type) noexcept {
        uint32 count = 0;
        for (const InputEvent& event : screen.Input().EventsForGame()) {
            count += event.type == type ? 1 : 0;
        }

        return count;
    }

    const InputState& State() noexcept {
        return screen.Input().State();
    }

    AssetEnv env;
    EditScene scene;
    EngineGroupHold group;
    TryoutGameScreen screen;
    ui::Application app;
    TryoutSession session;
    SharedPtr<TryoutGameView> view;
    SharedPtr<CursorProbe> cursor;
    // 화면을 열기 전에 게임이 초점과 마우스를 청한다.
    bool asksFocusFirst = false;
};

} // namespace

TEST(TryoutGameInput_GivesInputOnlyToAFocusedView) {
    InputRig rig;
    REQUIRE(rig.Start(false));

    // 초점이 없다. 이동과 키는 게임에 가지 않는다.
    REQUIRE(rig.Pointer(PointerEventType::Move, PressPoint));
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::W)));
    REQUIRE(rig.Frame());
    CHECK(!rig.Input().IsFocused());
    CHECK(!rig.State().HasMousePosition());
    CHECK(!rig.State().IsDown(Key::W));

    // 누름이 초점을 얻고, 그 누름도 게임이 받는다. 게임은 다음 프레임에 본다.
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    CHECK(rig.Input().IsFocused());
    CHECK(rig.app.GetFocus(0).Get() == rig.view.Get());
    CHECK(!rig.State().IsDown(MouseButton::Left));
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::W)));
    REQUIRE(rig.Frame());
    CHECK(rig.State().WasPressed(MouseButton::Left));
    CHECK(rig.State().MouseX() == PressPoint.x && rig.State().MouseY() == PressPoint.y);
    CHECK(rig.State().WasPressed(Key::W));

    REQUIRE(rig.Pointer(PointerEventType::Move, DragPoint));
    REQUIRE(rig.Pointer(PointerEventType::Up, DragPoint));
    REQUIRE(rig.SendKey(InputEvent::KeyUp(Key::W)));
    REQUIRE(rig.Frame());
    CHECK(rig.State().MouseDeltaX() == DragPoint.x - PressPoint.x);
    CHECK(rig.State().MouseDeltaY() == DragPoint.y - PressPoint.y);
    CHECK(rig.State().WasReleased(MouseButton::Left) && rig.State().WasReleased(Key::W));

    // 한 프레임 안에 누르고 놓아도 둘 다 보인다.
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::Space)));
    REQUIRE(rig.SendKey(InputEvent::KeyUp(Key::Space)));
    REQUIRE(rig.Frame());
    CHECK(rig.State().WasPressed(Key::Space) && rig.State().WasReleased(Key::Space));
    CHECK(!rig.State().IsDown(Key::Space));

    // 초점을 잃으면 눌린 키를 놓는다.
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::D)));
    REQUIRE(rig.Frame());
    CHECK(rig.State().IsDown(Key::D));
    REQUIRE(rig.app.SetFocus(0, SharedPtr<ui::Element>{}));
    REQUIRE(rig.Frame());
    CHECK(!rig.Input().IsFocused() && !rig.State().IsDown(Key::D));
}

// 게임은 커서 자리와 화면 크기를 초점이 없어도, 게임 UI가 입력을 모두 가져가도 안다
// (Docs/Design/EngineRuntime 20.5절). 그동안 게임 입력에는 이동이 가지 않는다.
TEST(TryoutGameInput_TellsTheGameWhereTheMouseIs) {
    InputRig rig;
    REQUIRE(rig.Start(true));
    const auto knows = [&rig](IntVec2 size, const Optional<Vec2>& mouse) noexcept {
        bool matches = false;
        (void)rig.session.Client()->WithInstance([&](GameInstance& instance) noexcept {
            ObjectHandle controller;
            (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0), [&](LocalPlayer& player) {
                controller = player.PlayerControllerHandle();
            });
            World* const world = instance.CurrentWorld();
            if (world == nullptr) {
                return;
            }

            (void)world->With<PlayerController>(controller, [&](PlayerController& player) {
                IntVec2 seen;
                Vec2 at;
                player.GetViewportSize(seen.x, seen.y);
                const bool found = player.GetMousePosition(at.x, at.y);
                matches =
                    seen == size && found == mouse.HasValue() && (!found || at == mouse.Value());
            });
        });
        return matches;
    };
    constexpr IntVec2 Size(static_cast<int32>(ViewSize.x), static_cast<int32>(ViewSize.y));
    CHECK(knows(Size, {}));

    // 초점이 없다.
    REQUIRE(rig.Pointer(PointerEventType::Move, PressPoint));
    REQUIRE(rig.Frame());
    CHECK(!rig.Input().IsFocused() && !rig.State().HasMousePosition());
    CHECK(knows(Size, PressPoint));

    // 게임 UI가 입력을 모두 가져간다.
    REQUIRE(rig.app.SetFocus(0, rig.view));
    REQUIRE(rig.session.Client()->WithInstance([](GameInstance& instance) noexcept {
        return instance.WithLocalPlayer(
            instance.LocalPlayerAt(0), [](LocalPlayer& local) noexcept -> Result<void> {
                return local.GetSubsystem<PlayerScreenUi>()->SetInputMode(InputModeUiOnly{});
            });
    }));
    REQUIRE(rig.Pointer(PointerEventType::Move, DragPoint));
    REQUIRE(rig.Frame());
    CHECK(rig.Input().IsFocused() && !rig.State().HasMousePosition());
    CHECK(knows(Size, DragPoint));

    // 새 자리와 새 크기를 같은 프레임에 안다.
    REQUIRE(rig.view->Arrange(ui::Geometry::Root(ViewSize * 2.0f, {})).IsOk());
    REQUIRE(rig.Pointer(PointerEventType::Move, ViewSize));
    REQUIRE(rig.Frame());
    CHECK(knows(IntVec2(Size.x * 2, Size.y * 2), ViewSize));

    // 커서가 화면을 벗어났다.
    REQUIRE(rig.Pointer(PointerEventType::Move, ViewSize * 3.0f));
    REQUIRE(rig.Frame());
    CHECK(knows(IntVec2(Size.x * 2, Size.y * 2), {}));
}

// 게임패드는 초점을 따르거나, 초점과 상관없이 받거나, 받지 않는다(Docs/Design/RocksStrata 57.4절
// 7). 받지 않게 되면 누르던 단추를 놓고 진동을 끈다.
void CheckRoutedGamepads(bool gameUi) noexcept {
    using input::GamepadButton;
    PadRecord pad;
    InputRig rig;
    REQUIRE(rig.Start(gameUi));
    auto probe = UniquePtr<PadProbe>::TryMake(rig.env.allocator, pad);
    REQUIRE(probe);
    REQUIRE(rig.Input().SetGamepadSource(UniquePtr<platform::GamepadBackend>(Move(probe.Value()))));
    const auto press = [&pad](bool down) noexcept {
        pad.state.buttons = down ? 1u << static_cast<uint32>(GamepadButton::South) : 0u;
        pad.changed = true;
    };
    const auto isDown = [&rig]() noexcept { return rig.State().IsDown(0, GamepadButton::South); };

    // 초점이 없으면 받지 않는다. 초점을 얻으면 누르고 있던 것부터 안다.
    press(true);
    REQUIRE(rig.Frame());
    CHECK(!rig.Input().TakesGamepads() && !isDown());
    REQUIRE(rig.app.SetFocus(0, rig.view));
    REQUIRE(rig.Frame());
    CHECK(rig.Input().TakesGamepads() && isDown());

    // 다음 게임이 받는 동안은 초점이 있어도 받지 않는다.
    const uint32 stops = pad.stops;
    rig.Input().SetGamepads(TryoutGamepads::Never);
    CHECK(pad.stops == stops + 1);
    REQUIRE(rig.Frame());
    CHECK(!isDown() && rig.State().IsGamepadConnected(0));

    // 초점이 다른 게임에 있어도 받는다.
    REQUIRE(rig.app.SetFocus(0, SharedPtr<ui::Element>{}));
    rig.Input().SetGamepads(TryoutGamepads::Always);
    REQUIRE(rig.Frame());
    CHECK(isDown());
    press(false);
    REQUIRE(rig.Frame());
    CHECK(!isDown() && rig.State().WasReleased(0, GamepadButton::South));

    // 되돌리면 초점을 따른다.
    press(true);
    REQUIRE(rig.Frame());
    CHECK(isDown());
    rig.Input().SetGamepads(TryoutGamepads::WithFocus);
    REQUIRE(rig.Frame());
    CHECK(!isDown());
}

TEST(TryoutGameInput_TakesGamepadsAsRouted) {
    CheckRoutedGamepads(false);
    // 게임 UI가 걸러도 같다.
    CheckRoutedGamepads(true);
}

TEST(TryoutGameInput_HoldsTheMouseUntilTheLastButtonIsReleased) {
    InputRig rig;
    REQUIRE(rig.Start(false));
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint, MouseButton::Left));
    CHECK(rig.HoldsMouse());
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint, MouseButton::Right));
    REQUIRE(rig.Pointer(PointerEventType::Up, PressPoint, MouseButton::Left));
    CHECK(rig.HoldsMouse());
    REQUIRE(rig.Frame());
    CHECK(rig.HoldsMouse());
    CHECK(!rig.State().IsDown(MouseButton::Left) && rig.State().IsDown(MouseButton::Right));

    // 화면 밖에서 놓아도 받는다.
    REQUIRE(rig.Pointer(PointerEventType::Up, ViewSize * 2.0f, MouseButton::Right));
    CHECK(!rig.HoldsMouse());
    REQUIRE(rig.Frame());
    CHECK(rig.State().WasReleased(MouseButton::Right));
    CHECK(!rig.HoldsMouse());

    // 게임이 청하지 않았으면 커서는 그대로다.
    CHECK(!rig.cursor->locked && rig.cursor->visible && !rig.cursor->area);
}

TEST(TryoutGameInput_GameGetsMouseControlFocusesWithoutCapture) {
    InputRig rig;
    REQUIRE(rig.Start(true));
    CHECK(!rig.Input().IsFocused());
    // 설정이 켜져 있으면 시작할 때 키보드만 준다. 마우스는 누를 때 잡는다.
    rig.Input().FocusGameWhenShown();
    REQUIRE(rig.Frame());
    CHECK(rig.Input().IsFocused() && !rig.Input().IsMouseCaptured() && !rig.HoldsMouse());
    CHECK(rig.Input().Viewport()->IsPlayerCursorHidden());
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    CHECK(rig.Input().IsMouseCaptured());

    // 게임이 먼저 청한 초점은 마우스도 잡는다.
    InputRig asked;
    asked.asksFocusFirst = true;
    REQUIRE(asked.Start(true));
    asked.Input().FocusGameWhenShown();
    REQUIRE(asked.Frame());
    CHECK(asked.Input().IsFocused() && asked.Input().IsMouseCaptured());
}

TEST(TryoutGameInput_MouseControlReturnsTheMouseToTheEditor) {
    AssetEnv env;
    editor::EditorCommands commands(env.allocator);
    ShellCommandSets sets(env.allocator);
    REQUIRE(sets.Register(commands));
    auto list = SharedPtr<ui::CommandList>::TryMake(env.allocator, env.allocator, sets.PlayWorld(),
                                                    commands.Bindings());
    REQUIRE(list);

    InputRig rig({.commands = list.Value()});
    TryoutGameInput* input = &rig.Input();
    REQUIRE(list.Value()->Map(editor::PlayWorldMouseControlCommand,
                              {.execute = Delegate<void()>::CreateLambda(
                                   [input]() noexcept { input->ReleaseToEditor(); })}));
    REQUIRE(rig.Start(true));
    REQUIRE(rig.Input().Viewport() != nullptr);
    CHECK(!rig.Input().IsMouseCaptured());

    // 플레이어가 커서를 숨긴 게임은 누름에서 영구히 잡는다. 누른 그 응답에서 잠근다.
    REQUIRE(rig.Pointer(PointerEventType::Move, PressPoint));
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    CHECK(rig.Input().IsMouseCaptured() && rig.HoldsMouse());
    CHECK(rig.cursor->locked && rig.cursor->lockedAt == PressPoint);
    REQUIRE(rig.Pointer(PointerEventType::Up, PressPoint));
    CHECK(rig.Input().IsMouseCaptured() && rig.HoldsMouse());
    REQUIRE(rig.Frame());
    CHECK(rig.State().WasPressed(MouseButton::Left));
    CHECK(rig.cursor->locked && !rig.cursor->visible);
    REQUIRE(rig.cursor->area.HasValue());
    CHECK(rig.cursor->area.Value() ==
          IntRect({0, 0}, {static_cast<int32>(ViewSize.x), static_cast<int32>(ViewSize.y)}));

    // 잠근 동안은 이동량이 간다.
    REQUIRE(rig.MoveBy(PressPoint, LockedDelta));
    REQUIRE(rig.Frame());
    CHECK(rig.State().MouseDeltaX() == LockedDelta.x && rig.State().MouseDeltaY() == LockedDelta.y);

    // Shift+F1은 게임에 가지 않고 마우스와 키보드를 에디터에 돌려준다.
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::LeftShift)));
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::F1)));
    CHECK(!rig.Input().IsFocused() && !rig.Input().IsMouseCaptured());
    CHECK(!rig.HoldsMouse());
    CHECK(!rig.cursor->locked && rig.cursor->visible && !rig.cursor->area);
    REQUIRE(rig.Frame());
    CHECK(!rig.State().WasPressed(Key::F1) && !rig.State().IsDown(Key::LeftShift));

    // 다시 누르면 다시 잡는다.
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    CHECK(rig.Input().IsMouseCaptured() && rig.cursor->locked);
}

TEST(TryoutGameInput_MovesTheGameCaptureToTheShell) {
    InputRig rig;
    REQUIRE(rig.Start(true));
    REQUIRE(rig.app.SetFocus(0, *rig.view));
    REQUIRE(rig.Input().Viewport() != nullptr);
    CHECK(!rig.HoldsMouse());

    // 이벤트 없이 게임 코드가 잡는다. 셸에는 그 프레임 뒤에 옮긴다.
    rig.Input().Viewport()->CaptureNow();
    CHECK(rig.Input().IsMouseCaptured() && !rig.HoldsMouse());
    REQUIRE(rig.Frame());
    CHECK(rig.HoldsMouse() && rig.cursor->locked);
    rig.Input().Viewport()->ReleaseCapture();
    REQUIRE(rig.Frame());
    CHECK(!rig.HoldsMouse() && !rig.cursor->locked && !rig.cursor->area);

    // 셸이 capture를 잃으면 게임의 capture와 눌린 단추도 풀린다.
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    REQUIRE(rig.Frame());
    CHECK(rig.State().IsDown(MouseButton::Left) && rig.HoldsMouse());
    rig.app.ReleasePointerCaptures(*rig.view);
    CHECK(!rig.Input().IsMouseCaptured());
    REQUIRE(rig.Frame());
    CHECK(!rig.State().IsDown(MouseButton::Left) && !rig.HoldsMouse());
}

TEST(TryoutGameInput_DefersWhileTheSessionIsBusy) {
    SessionProbe host;
    InputRig rig({.session = &host});
    REQUIRE(rig.Start(false));
    host.engine = rig.session.GetEngine();
    REQUIRE(rig.app.SetFocus(0, *rig.view));

    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::Space)));
    CHECK(host.calls == 1);
    REQUIRE(rig.Frame());
    CHECK(rig.State().IsDown(Key::Space));

    // 게임 프레임 안에서 온 것은 미루고, 그 뒤에 온 것도 차례를 지킨다.
    host.busy = true;
    REQUIRE(rig.SendKey(InputEvent::KeyUp(Key::Space)));
    CHECK(host.calls == 2);
    host.busy = false;
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::Space)));
    CHECK(host.calls == 2);
    REQUIRE(rig.Frame());
    CHECK(rig.State().WasReleased(Key::Space) && rig.State().IsDown(Key::Space));

    // 미룬 것이 없으면 다시 바로 거른다.
    REQUIRE(rig.SendKey(InputEvent::KeyUp(Key::Space)));
    CHECK(host.calls == 3);
    REQUIRE(rig.Frame());
    CHECK(!rig.State().IsDown(Key::Space));
}

TEST(TryoutGameInput_KeepsFocusRegainedWhileBusy) {
    SessionProbe host;
    InputRig rig({.session = &host});
    REQUIRE(rig.Start(true));
    host.engine = rig.session.GetEngine();
    REQUIRE(rig.app.SetFocus(0, *rig.view));

    // 바쁜 동안 초점을 잃었다가 되찾고 누른다. 미룬 잃음이 되찾은 초점을 끄지 않는다.
    host.busy = true;
    REQUIRE(rig.app.SetFocus(0, SharedPtr<ui::Element>{}));
    REQUIRE(rig.app.SetFocus(0, *rig.view));
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    CHECK(!rig.Input().IsMouseCaptured());
    host.busy = false;
    REQUIRE(rig.Frame());
    CHECK(rig.Input().IsFocused() && rig.Input().IsMouseCaptured());
    CHECK(rig.HoldsMouse() && rig.cursor->locked);
    CHECK(rig.State().WasPressed(MouseButton::Left));
}

TEST(TryoutGameInput_TellsTheGameModifiersHeldBeforeThePress) {
    InputRig rig;
    REQUIRE(rig.Start(false));
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::LeftControl)));
    REQUIRE(rig.Frame());
    CHECK(!rig.State().IsDown(Key::LeftControl));
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    REQUIRE(rig.Frame());
    CHECK(rig.State().IsDown(Key::LeftControl) && !rig.State().IsDown(Key::RightControl));
    REQUIRE(rig.SendKey(InputEvent::KeyUp(Key::LeftControl)));
    REQUIRE(rig.Frame());
    CHECK(!rig.State().IsDown(Key::LeftControl));
}

TEST(TryoutGameInput_EndsATouchOnceWhereItIs) {
    InputRig rig;
    REQUIRE(rig.Start(false));
    REQUIRE(rig.Touch(PointerEventType::Down, PressPoint));
    CHECK(rig.Input().IsFocused());
    REQUIRE(rig.Frame());
    // 마우스 잡기를 맞추는 프레임이 지나도 닿은 채다.
    REQUIRE(rig.Frame());
    CHECK(rig.State().IsTouchDown(TouchFinger));
    REQUIRE(rig.Touch(PointerEventType::Up, DragPoint));
    REQUIRE(rig.Frame());
    CHECK(!rig.State().IsTouchDown(TouchFinger));
    CHECK(!rig.State().WasTouchCancelled(TouchFinger));

    // 셸이 capture를 잃으면 마지막 자리에서 취소한다.
    REQUIRE(rig.Touch(PointerEventType::Down, PressPoint));
    REQUIRE(rig.Touch(PointerEventType::Move, DragPoint));
    REQUIRE(rig.Frame());
    rig.app.ReleasePointerCaptures(*rig.view);
    REQUIRE(rig.Frame());
    CHECK(!rig.State().IsTouchDown(TouchFinger) && rig.State().WasTouchCancelled(TouchFinger));
    CHECK(rig.State().TouchX(TouchFinger) == DragPoint.x);
    CHECK(rig.State().TouchY(TouchFinger) == DragPoint.y);
}

TEST(TryoutGameInput_GivesTheFocusAskedBeforeTheViewOpens) {
    InputRig rig;
    rig.asksFocusFirst = true;
    REQUIRE(rig.Start(true));
    CHECK(rig.Input().IsFocused() && rig.Input().IsMouseCaptured());
    CHECK(rig.HoldsMouse() && rig.cursor->locked);
    CHECK(rig.cursor->lockedAt == ViewSize * 0.5f);

    // 돌려준 뒤에는 다시 가져가지 않는다. 이어하기는 키보드만 준다.
    rig.Input().ReleaseToEditor();
    REQUIRE(rig.Frame());
    CHECK(!rig.Input().IsFocused() && !rig.HoldsMouse());
    rig.Input().FocusGame();
    REQUIRE(rig.Frame());
    CHECK(rig.Input().IsFocused() && !rig.HoldsMouse());
}

TEST(TryoutGameInput_WaitsForTheWindowToBecomeActive) {
    InputRig rig;
    REQUIRE(rig.Start(true));
    rig.cursor->active = false;
    rig.Input().Viewport()->FocusViewport();
    REQUIRE(rig.Frame());
    CHECK(!rig.Input().IsFocused() && !rig.HoldsMouse());
    rig.cursor->active = true;
    REQUIRE(rig.Frame());
    CHECK(rig.Input().IsFocused() && rig.Input().IsMouseCaptured() && rig.HoldsMouse());
}

// 스크립트가 디버거에 멈춘 동안이다(STD368): 마우스와 커서가 에디터로 돌아가고, 이동은 쌓이지 않고,
// 이어 가면 누른 단추를 놓은 채 게임이 잡던 마우스를 다시 잡는다.
TEST(TryoutGameInput_AStoppedScriptLendsTheMouseToTheEditor) {
    InputRig rig;
    REQUIRE(rig.Start(true));
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Input().IsMouseCaptured() && rig.HoldsMouse());
    CHECK(rig.cursor->locked && !rig.cursor->visible);
    CHECK(rig.State().IsDown(MouseButton::Left));

    rig.Input().SetSuspended(true);
    CHECK(!rig.HoldsMouse() && !rig.cursor->locked);
    CHECK(rig.cursor->visible && !rig.cursor->area);
    // 게임이 청한 capture와 키보드 초점은 그대로다.
    CHECK(rig.Input().IsMouseCaptured() && rig.Input().IsFocused());

    // 멈춘 동안의 hover는 커서를 다시 숨기거나 가두지 않는다.
    REQUIRE(rig.Pointer(PointerEventType::Move, DragPoint));
    REQUIRE(rig.Pointer(PointerEventType::Move, ViewSize * 2.0f));
    CHECK(rig.cursor->visible && !rig.cursor->area && !rig.HoldsMouse());
    // 이동은 게임에 쌓이지 않는다.
    CHECK(rig.Waiting(InputEventType::MouseMove) == 0);

    rig.Input().SetSuspended(false);
    CHECK(rig.Waiting(InputEventType::MouseUp) == 1);
    // 셸이 미뤄 둔 놓음이 뒤따라도 게임은 한 번만 놓는다.
    REQUIRE(rig.Pointer(PointerEventType::Up, PressPoint));
    CHECK(rig.Waiting(InputEventType::MouseUp) == 1);
    REQUIRE(rig.Frame());
    CHECK(rig.State().WasReleased(MouseButton::Left));
    CHECK(rig.HoldsMouse() && rig.cursor->locked && !rig.cursor->visible);

    // 다음 누름의 놓음은 게임에 간다.
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    REQUIRE(rig.Pointer(PointerEventType::Up, PressPoint));
    CHECK(rig.Waiting(InputEventType::MouseUp) == 1);
}

// 미뤄 둔 놓음이 게임 화면에 오지 않으면 다음 누름이 새로 시작한다.
TEST(TryoutGameInput_APressAfterAStopIsReleasedOnce) {
    InputRig rig;
    REQUIRE(rig.Start(false));
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    REQUIRE(rig.Frame());
    rig.Input().SetSuspended(true);
    rig.Input().SetSuspended(false);
    REQUIRE(rig.Frame());
    CHECK(!rig.State().IsDown(MouseButton::Left));

    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    REQUIRE(rig.Frame());
    CHECK(rig.State().IsDown(MouseButton::Left));
    REQUIRE(rig.Pointer(PointerEventType::Up, PressPoint));
    REQUIRE(rig.Frame());
    CHECK(rig.State().WasReleased(MouseButton::Left));
}

TEST(TryoutGameInput_ClosingReturnsTheCursor) {
    InputRig rig;
    REQUIRE(rig.Start(true));
    REQUIRE(rig.Pointer(PointerEventType::Move, PressPoint));
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    REQUIRE(rig.Frame());
    REQUIRE(rig.cursor->locked && !rig.cursor->visible && rig.cursor->area.HasValue());

    rig.screen.Close();
    CHECK(!rig.HoldsMouse());
    CHECK(!rig.cursor->locked && rig.cursor->visible && !rig.cursor->area);
    CHECK(!rig.app.GetFocus(0));

    // 뗀 화면이 받은 입력은 아무 데도 가지 않는다.
    REQUIRE(rig.Pointer(PointerEventType::Down, PressPoint));
    CHECK(!rig.HoldsMouse());
    rig.screen.Close();
}

// --- 게임 편집 칸의 IME ---

namespace {

constexpr float GameFontSize = 12.0f;
// 창의 IME 기록이다. 하나는 글자를 만들기 시작하고, 하나는 글자를 확정한다.
constexpr uint32 ComposeRecord = 1;
constexpr uint32 CommitRecord = 2;
constexpr char16_t ComposedCharacter = u'x';
constexpr char16_t CommittedCharacter = u'k';

// 셸 창의 IME 서비스를 대신한다. 창처럼 끄면 만들던 글자를 확정한다.
class WindowTextProbe final : public ui::TextInputService {
public:
    void Activate(ui::TextInputContext& context) noexcept override {
        active = &context;
        ++activations;
    }

    void Deactivate(ui::TextInputContext& context) noexcept override {
        if (active != &context) {
            return;
        }

        if (context.IsComposing()) {
            context.EndComposition();
        }

        active = nullptr;
        ++deactivations;
    }

    void CancelComposition(ui::TextInputContext&) noexcept override {
    }

    void NotifyLayoutChanged(ui::TextInputContext&) noexcept override {
        ++layoutChanges;
    }

    void Process(uint32 record) noexcept override {
        ++processed;
        if (active == nullptr) {
            return;
        }

        ui::TextInputContext& context = *active;
        uint32 begin = 0;
        uint32 length = 0;
        context.GetSelection(begin, length);
        context.BeginComposition();
        const char16_t* character =
            record == ComposeRecord ? &ComposedCharacter : &CommittedCharacter;
        context.SetText(begin, length, Span<const char16_t>(character, 1));
        context.UpdateCompositionRange(begin, 1);
        // 실제 창처럼 caret을 넣은 글자 뒤에 둔다.
        context.SetSelection(begin + 1, 0);
        if (record == CommitRecord) {
            context.EndComposition();
        }
    }

    ui::TextInputContext* active = nullptr;
    uint32 activations = 0;
    uint32 deactivations = 0;
    uint32 layoutChanges = 0;
    uint32 processed = 0;
};

// 게임 화면 전체를 덮는 편집 칸이 게임 UI의 초점을 쥔 Tryout이다. 셸 초점은 아직 없다.
struct TextRig : InputRig {
    explicit TextRig(const TryoutGameInputArgs& input = {}) noexcept : InputRig(input) {
    }

    ~TextRig() {
        RemoveEditor();
    }

    bool StartText(StringView text = {}) noexcept {
        if (!Start(true)) {
            return false;
        }

        auto madeWindow = SharedPtr<WindowTextProbe>::TryMake(env.allocator);
        auto madeShaper = SharedPtr<ui::FixedTextShaper>::TryMake(env.allocator, env.allocator);
        if (!madeWindow || !madeShaper) {
            return false;
        }

        window = madeWindow.Value();
        auto made = SharedPtr<ui::EditableText>::TryMake(env.allocator, env.allocator,
                                                         madeShaper.Value(), ui::Platform{}, false);
        if (!app.SetTextInputService(window) || !made ||
            !made.Value()->Initialize(text, GameFontSize)) {
            return false;
        }

        editor = made.Value();
        ui::CanvasSlot slot;
        slot.offset = Vec4(0.0f, 0.0f, ViewSize.x, ViewSize.y);
        GameViewportUi& game = *Input().Viewport();
        if (!game.FullScreenLayer()->TryAddSlot(editor, slot) ||
            !game.App().UpdatePaintCache(ui::Geometry::Root(ViewSize, {}), 1.0f)) {
            return false;
        }

        return FocusEditor() && Frame();
    }

    // 게임이 편집 칸에 초점을 준다.
    bool FocusEditor() noexcept {
        GameViewportUi& game = *Input().Viewport();
        ObjectHandle player;
        const auto mode =
            session.Client()->WithInstance([&player](GameInstance& instance) noexcept {
                player = instance.LocalPlayerAt(0);
                return instance.WithLocalPlayer(player, [](LocalPlayer& local) noexcept {
                    return local.GetSubsystem<PlayerScreenUi>()->SetInputMode(InputModeGameAndUi{});
                });
            });
        const auto user = game.PlayerUser(player);
        return mode && user && game.App().SetFocus(user.Value(), editor).IsOk();
    }

    void RemoveEditor() noexcept {
        if (editor && Input().Viewport() != nullptr) {
            (void)Input().Viewport()->FullScreenLayer()->RemoveChild(*editor);
        }

        editor = {};
    }

    bool FocusView() noexcept {
        return app.SetFocus(0, *view).IsOk();
    }

    bool LeaveView() noexcept {
        return app.SetFocus(0, SharedPtr<ui::Element>{}).IsOk();
    }

    SharedPtr<WindowTextProbe> window;
    SharedPtr<ui::EditableText> editor;
};

} // namespace

// 게임의 편집 칸은 화면이 셸 초점을 가진 동안만 창과 이어진다. 화면이 초점을 잃으면 만들던 글자를
// 확정한다.
TEST(TryoutGameInput_TextFollowsTheFocusOfTheView) {
    TextRig rig;
    REQUIRE(rig.StartText());
    // 게임이 먼저 초점을 주었다. 에디터의 글자가 게임에 들어가지 않는다.
    CHECK(rig.window->activations == 0 && rig.window->active == nullptr);
    REQUIRE(rig.app.ProcessTextInput(CommitRecord));
    CHECK(rig.editor->GetText() == "" && rig.window->processed == 1);

    REQUIRE(rig.FocusView());
    CHECK(rig.window->activations == 1 && rig.window->active != nullptr);
    CHECK(rig.window->active != rig.editor.Get());
    REQUIRE(rig.app.ProcessTextInput(ComposeRecord));
    CHECK(rig.editor->IsComposing() && rig.window->processed == 2);

    REQUIRE(rig.LeaveView());
    CHECK(!rig.editor->IsComposing() && rig.editor->GetText() == "x");
    CHECK(rig.window->deactivations == 1 && rig.window->active == nullptr);

    // 잃은 초점은 게임의 편집 칸도 놓는다. 되찾은 화면에서 게임이 다시 주면 잇는다.
    REQUIRE(rig.FocusView());
    CHECK(rig.window->activations == 1 && rig.window->active == nullptr);
    REQUIRE(rig.FocusEditor());
    CHECK(rig.window->activations == 2);
    REQUIRE(rig.app.ProcessTextInput(CommitRecord));
    CHECK(rig.editor->GetText() == "xk");

    // 게임이 편집 칸의 초점을 놓으면 화면이 초점을 가졌어도 끊는다.
    rig.RemoveEditor();
    CHECK(rig.window->active == nullptr);
}

// 글자 자리는 게임 화면 픽셀에서 창 좌표로, 점은 거꾸로 옮긴다.
TEST(TryoutGameInput_TextBoundsAreInWindowSpace) {
    constexpr float LayoutScale = 2.0f;
    constexpr Vec2 Offset{40.0f, 60.0f};
    TextRig rig;
    REQUIRE(rig.StartText("abc"));
    REQUIRE(rig.FocusView());
    REQUIRE(rig.window->active != nullptr);

    // 화면 픽셀은 배치 단위의 두 배이고, 화면은 창의 Offset에 배치 단위 그대로 그려진다.
    ui::Geometry area = ui::Geometry::Root(ViewSize, {});
    area.layout.m00 = LayoutScale;
    area.layout.m11 = LayoutScale;
    area.render.tx = Offset.x;
    area.render.ty = Offset.y;
    const uint32 before = rig.window->layoutChanges;
    REQUIRE(rig.view->Arrange(area));
    CHECK(rig.window->layoutChanges > before);

    Box2<float> pixels;
    Box2<float> moved;
    REQUIRE(rig.editor->GetTextBounds(1, 1, pixels));
    REQUIRE(rig.window->active->GetTextBounds(1, 1, moved));
    CHECK(moved.min.Equals(pixels.min / LayoutScale + Offset, 0.01f));
    CHECK(moved.max.Equals(pixels.max / LayoutScale + Offset, 0.01f));
    REQUIRE(rig.editor->GetScreenBounds(pixels));
    REQUIRE(rig.window->active->GetScreenBounds(moved));
    CHECK(moved.max.Equals(pixels.max / LayoutScale + Offset, 0.01f));

    REQUIRE(rig.editor->GetTextBounds(2, 1, pixels));
    const Vec2 inside = pixels.min + Vec2(1.0f, 1.0f);
    const auto expected = rig.editor->GetCharacterIndexFromPoint(inside);
    const auto found =
        rig.window->active->GetCharacterIndexFromPoint(inside / LayoutScale + Offset);
    REQUIRE(expected && found);
    CHECK(found.Value() == expected.Value());
}

// 기록은 다른 입력과 같은 차례로 세션 안에서 처리된다.
TEST(TryoutGameInput_TextKeepsOrderInsideTheSession) {
    SessionProbe host;
    uint32 changes = 0;
    bool inSession = false;
    TextRig rig({.session = &host});
    REQUIRE(rig.StartText());
    host.engine = rig.session.GetEngine();
    REQUIRE(rig.FocusView());
    rig.editor->SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [&host, &changes, &inSession](StringView) noexcept {
            ++changes;
            inSession = host.inside;
        }));
    REQUIRE(rig.app.ProcessTextInput(CommitRecord));
    CHECK(changes == 1 && inSession && rig.editor->GetText() == "k");

    // 바쁘면 뒤따르는 키와 함께 미룬다. Left가 먼저 처리되면 caret이 1에서 끝난다.
    host.busy = true;
    REQUIRE(rig.app.ProcessTextInput(CommitRecord));
    REQUIRE(rig.SendKey(InputEvent::KeyDown(Key::Left)));
    CHECK(changes == 1 && rig.window->processed == 1);
    host.busy = false;
    REQUIRE(rig.Frame());
    CHECK(changes == 2 && rig.window->processed == 2 && rig.editor->GetText() == "kk");
    uint32 begin = 0;
    uint32 length = 0;
    rig.editor->GetSelection(begin, length);
    CHECK(begin == 1 && length == 0);
    rig.RemoveEditor();
}

// 세션이 바쁜 동안 초점을 잃으면 창과는 바로 끊고, 확정은 다음 게임 프레임에 한다.
TEST(TryoutGameInput_TextCommitWaitsForABusySession) {
    SessionProbe host;
    uint32 changes = 0;
    TextRig rig({.session = &host});
    REQUIRE(rig.StartText());
    host.engine = rig.session.GetEngine();
    REQUIRE(rig.FocusView());
    rig.editor->SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([&changes](StringView) noexcept { ++changes; }));
    REQUIRE(rig.app.ProcessTextInput(ComposeRecord));
    REQUIRE(rig.editor->IsComposing());

    host.busy = true;
    REQUIRE(rig.LeaveView());
    CHECK(rig.window->active == nullptr && rig.window->deactivations == 1);
    CHECK(changes == 0 && rig.editor->IsComposing());
    // 그사이 되찾은 초점은 확정하기 전에 잇지 않는다.
    REQUIRE(rig.FocusView());
    CHECK(rig.window->active == nullptr && rig.window->activations == 1);
    host.busy = false;
    REQUIRE(rig.Frame());
    CHECK(changes == 1 && !rig.editor->IsComposing() && rig.editor->GetText() == "x");
    REQUIRE(rig.FocusEditor());
    CHECK(rig.window->active != nullptr && rig.window->activations == 2);

    // 되찾지 않으면 확정만 한다.
    REQUIRE(rig.app.ProcessTextInput(ComposeRecord));
    host.busy = true;
    REQUIRE(rig.LeaveView());
    host.busy = false;
    REQUIRE(rig.Frame());
    CHECK(changes == 2 && rig.editor->GetText() == "xx" && rig.window->active == nullptr);
    rig.RemoveEditor();
}

// 초점을 잃으며 확정한 글자의 처리기가 편집 칸을 버려도 된다.
TEST(TryoutGameInput_TextHandlerMayReleaseTheEditor) {
    uint32 changes = 0;
    bool alive = false;
    TextRig rig;
    REQUIRE(rig.StartText());
    REQUIRE(rig.FocusView());
    const WeakPtr<ui::EditableText> watched(rig.editor);
    rig.editor->SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [&rig, &watched, &changes, &alive](StringView) noexcept {
            ++changes;
            rig.RemoveEditor();
            alive = static_cast<bool>(watched.Lock());
        }));
    REQUIRE(rig.app.ProcessTextInput(ComposeRecord));
    REQUIRE(rig.LeaveView());
    CHECK(changes == 1 && alive);
    CHECK(!watched.Lock() && rig.window->active == nullptr);
    REQUIRE(rig.FocusView());
    CHECK(rig.window->activations == 1);
}

// 바쁜 동안 창의 서비스가 바뀌면 다음 게임 프레임에 확정하고 새 서비스와 잇는다. 편집 칸은 초점을
// 그대로 쥔다.
TEST(TryoutGameInput_TextReconnectWaitsForABusySession) {
    SessionProbe host;
    TextRig rig({.session = &host});
    REQUIRE(rig.StartText());
    host.engine = rig.session.GetEngine();
    REQUIRE(rig.FocusView());
    REQUIRE(rig.app.ProcessTextInput(ComposeRecord));
    auto next = SharedPtr<WindowTextProbe>::TryMake(rig.env.allocator);
    REQUIRE(next);
    REQUIRE(rig.app.SetTextInputService(next.Value()));

    host.busy = true;
    rig.Input().Sync();
    CHECK(rig.window->active == nullptr && next.Value()->active == nullptr);
    CHECK(rig.editor->IsComposing());
    REQUIRE(rig.Frame());
    CHECK(!rig.editor->IsComposing() && rig.editor->GetText() == "x");
    CHECK(next.Value()->active != nullptr && next.Value()->activations == 1);
    host.busy = false;
    rig.RemoveEditor();
}

// 화면이 다른 창으로 옮겨 가면 그 창과 잇고, 닫으면 끊는다.
TEST(TryoutGameInput_TextFollowsTheWindowOfTheView) {
    TextRig rig;
    REQUIRE(rig.StartText());
    REQUIRE(rig.FocusView());
    REQUIRE(rig.app.ProcessTextInput(ComposeRecord));

    // 화면이 초점을 쥔 채 창의 서비스가 바뀌었다.
    auto next = SharedPtr<WindowTextProbe>::TryMake(rig.env.allocator);
    REQUIRE(next);
    REQUIRE(rig.app.SetTextInputService(next.Value()));
    REQUIRE(rig.Frame());
    CHECK(rig.window->active == nullptr && rig.window->deactivations == 1);
    CHECK(rig.editor->GetText() == "x");
    CHECK(next.Value()->active != nullptr && next.Value()->activations == 1);

    // 화면을 새 창으로 옮긴다.
    auto third = SharedPtr<WindowTextProbe>::TryMake(rig.env.allocator);
    REQUIRE(third);
    ui::Application other(rig.env.allocator);
    REQUIRE(other.SetTextInputService(third.Value()));
    rig.app.SetRoot({});
    CHECK(next.Value()->active == nullptr);
    other.SetRoot(rig.view);
    REQUIRE(rig.view->Arrange(ui::Geometry::Root(ViewSize, {})));
    REQUIRE(rig.Frame());
    CHECK(third.Value()->active == nullptr);
    REQUIRE(other.SetFocus(0, *rig.view));
    REQUIRE(rig.FocusEditor());
    CHECK(third.Value()->active != nullptr);
    REQUIRE(other.ProcessTextInput(ComposeRecord));

    rig.screen.Close();
    CHECK(third.Value()->active == nullptr && rig.editor->GetText() == "xx");
    other.SetRoot({});
}

} // namespace tryout_game_input_tests_file
#endif
