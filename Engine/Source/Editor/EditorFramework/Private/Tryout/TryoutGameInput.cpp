#include "TryoutGameInput.h"

#include "TryoutGameRunner.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiWorld/GameViewportDpiScale.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <World/World.h>

// Tryout 게임 화면의 입력이다(Docs/Design/RocksStrata 53.5절).
namespace rocks::editor {

namespace {

// 한 프레임에 받는 패드 이벤트 수다(패드마다 상태 하나면 충분하다).
constexpr usize TryoutPadQueueCapacity = 64;

// 초점을 얻은 누름 앞에 알리는 수정키다(UE FSceneViewport::ApplyModifierKeys).
constexpr input::Key TryoutModifierKeys[] = {input::Key::LeftAlt,     input::Key::RightAlt,
                                             input::Key::LeftControl, input::Key::RightControl,
                                             input::Key::LeftShift,   input::Key::RightShift};

// 셸 창이 활성 창인지다. 커서 서비스가 없는 창(시험)은 활성으로 본다.
bool IsTryoutWindowActive(const ui::Application& app) noexcept {
    const SharedPtr<ui::CursorService> cursor = app.GetCursorService();
    return !cursor || cursor->IsWindowActive();
}

} // namespace

TryoutGameInput::TryoutGameInput(Allocator& allocator, const TryoutGameInputArgs& args) noexcept
    : allocator_(allocator), args_(args), deferred_(allocator), toGame_(allocator),
      padQueue_(allocator) {
}

TryoutGameInput::~TryoutGameInput() noexcept {
    Close();
    Detach();
}

Result<void> TryoutGameInput::Attach(Engine& engine) noexcept {
    auto* viewports = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (viewports == nullptr || ui_) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<GameViewportUi>::TryMake(allocator_, allocator_,
                                                   static_cast<GameViewportHost&>(*this));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto text = SharedPtr<TryoutTextInput>::TryMake(allocator_);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    auto created = made.Value()->Create();
    if (created) {
        created = made.Value()->App().SetTextInputService(text.Value());
    }

    if (created) {
        created = viewports->Attach(*made.Value());
    }

    if (!created) {
        return created;
    }

    ui_ = Move(made.Value());
    text_ = Move(text.Value());
    viewports_ = viewports;
    // 게임 화면은 초점 없이 시작한다(STD356).
    ui_->SetWindowFocused(false, false);
    return Result<void>::Success();
}

void TryoutGameInput::Detach() noexcept {
    if (text_) {
        // 창과만 끊는다. 만들던 글자는 게임 UI를 지울 때 편집 칸이 초점을 잃으며 확정한다. 편집
        // 칸이 text_를 더 오래 쥐어도 창에는 닿지 않는다.
        text_->Disconnect(TryoutTextInput::Ending::Hold);
        text_->SetView({});
    }

    if (viewports_ != nullptr) {
        viewports_->Detach();
        viewports_ = nullptr;
    }

    // 미룬 해체 대기열이 게임 화면 객체를 붙잡으므로 Engine보다 먼저 지운다.
    ui_.Reset();
    text_.Reset();
    focusRequested_ = false;
}

void TryoutGameInput::Open(GameInstanceClient& client,
                           const SharedPtr<TryoutGameView>& view) noexcept {
    Close();
    client_ = &client;
    view_ = view;
    const auto attached =
        client.WithInstance([this](GameInstance& instance) noexcept -> Result<void> {
            return instance.LocalPlayerCount() != 0
                       ? instance.SetLocalPlayerInput(instance.LocalPlayerAt(0), &state_)
                       : Result<void>::Success();
        });
    if (!attached) {
        Log::Error(LogEditorFramework,
                   "The Tryout player could not take input from the game view ({Error})",
                   ErrorCodeName(attached.Error()));
    }

    if (view_) {
        if (text_) {
            text_->SetView(view_);
        }

        view_->SetInput(this);
    }

    if (args_.pollGamepads && !gamepads_) {
        auto made = platform::GamepadBackend::Create(allocator_);
        if (made && padQueue_.TryInitialize(TryoutPadQueueCapacity)) {
            gamepads_ = Move(made.Value());
        } else {
            // 패드가 없는 플랫폼은 키보드와 마우스만 쓴다.
            Log::Info(LogEditorFramework, "Gamepads are not available in Tryout");
        }
    }
}

void TryoutGameInput::Close() noexcept {
    ReleaseTextInput();
    if (view_) {
        // 초점과 잡기를 놓는 알림이 여기로 오지 않게 먼저 뗀다.
        view_->SetInput(nullptr);
        if (text_) {
            // 확정의 처리기가 초점을 되찾아 다시 이었을 수 있다.
            text_->Disconnect(TryoutTextInput::Ending::Hold);
            text_->SetView({});
        }

        if (ui::Application* app = App(); app != nullptr) {
            app->ReleasePointerCaptures(*view_);
            if (focused_) {
                (void)app->SetFocus(0, SharedPtr<ui::Element>{});
            }
        }
    }

    RestoreCursor();
    StopMotors();
    gamepads_.Reset();
    view_.Reset();
    client_ = nullptr;
    gameScreen_ = {};
    deferred_.Clear();
    toGame_.Clear();
    filter_.Reset();
    focused_ = false;
    hovered_ = false;
    shown_ = false;
    pressedButtons_ = 0;
    for (Optional<Vec2>& finger : fingers_) {
        finger = {};
    }
}

ui::Application* TryoutGameInput::App() const noexcept {
    return view_ ? ui::Application::Find(*view_) : nullptr;
}

// --- 게임 프레임 ---

void TryoutGameInput::Pump() noexcept {
    if (ui_) {
        ui_->BeginFrame();
        FitViewport();
    }

    if (client_ != nullptr) {
        PollGamepads();
        // 거르는 동안 생긴 이벤트는 다음 프레임의 것이다.
        Array<input::InputEvent> events = Move(deferred_);
        deferred_ = Array<input::InputEvent>(allocator_);
        Filter(events.View());
        CommitHeldText();
        SyncPlayers();
        UpdateMotors();
    }

    state_.BeginFrame(toGame_.View(), lost_);
    toGame_.Clear();
    lost_ = false;
}

void TryoutGameInput::FitViewport() noexcept {
    const IntVec2 size = view_ ? view_->PixelSize() : IntVec2();
    if (size.x <= 0 || size.y <= 0) {
        return;
    }

    const uint32 width = static_cast<uint32>(size.x);
    const uint32 height = static_cast<uint32>(size.y);
    (void)ui_->Resize(width, height, GameViewportDpiScale(width, height));
}

void TryoutGameInput::PollGamepads() noexcept {
    if (!gamepads_) {
        return;
    }

    gamepads_->Poll(padQueue_);
    const bool takes = TakesGamepads();
    const bool turned = tookPads_ != takes;
    tookPads_ = takes;
    bool changed[input::MaxGamepads]{};
    for (const input::InputEvent& event : padQueue_.Events()) {
        if (event.type == input::InputEventType::GamepadState &&
            event.gamepadIndex < input::MaxGamepads) {
            pads_[event.gamepadIndex] = event.gamepad;
            changed[event.gamepadIndex] = true;
        }
    }

    padQueue_.Clear();
    for (uint32 index = 0; index < input::MaxGamepads; ++index) {
        const bool sends = changed[index] && takes;
        if (!sends && !(turned && pads_[index].connected)) {
            continue;
        }

        input::GamepadSnapshot snapshot = pads_[index];
        if (!takes) {
            // 연결된 채 모두 놓은 상태다.
            snapshot = input::GamepadSnapshot{.connected = snapshot.connected};
        }

        Defer(input::InputEvent::Gamepad(static_cast<uint8>(index), snapshot));
    }
}

void TryoutGameInput::UpdateMotors() noexcept {
    if (!gamepads_) {
        return;
    }

    (void)client_->WithInstance([this](GameInstance& instance) noexcept {
        World* world = instance.CurrentWorld();
        for (uint32 index = 0; index < instance.LocalPlayerCount(); ++index) {
            ObjectHandle controller;
            int32 pad = -1;
            (void)instance.WithLocalPlayer(instance.LocalPlayerAt(index),
                                           [&controller, &pad](LocalPlayer& player) noexcept {
                                               controller = player.PlayerControllerHandle();
                                               pad = player.ControllerId();
                                           });
            if (pad < 0 || pad >= static_cast<int32>(input::MaxGamepads)) {
                continue;
            }

            input::MotorValues motors;
            // 멈춘 게임과 게임패드를 받지 않는 화면은 진동하지 않는다.
            if (TakesGamepads() && world != nullptr && !world->IsPaused() && !controller.IsNull()) {
                (void)world->With<PlayerController>(controller,
                                                    [&motors](PlayerController& player) noexcept {
                                                        motors = player.MotorOutput();
                                                    });
            }

            (void)gamepads_->SetMotors(static_cast<uint32>(pad), motors);
        }
    });
}

Result<void>
TryoutGameInput::SetGamepadSource(UniquePtr<platform::GamepadBackend> source) noexcept {
    // 화면을 열며 이미 만든 큐는 그대로 쓴다.
    if (!gamepads_) {
        if (auto made = padQueue_.TryInitialize(TryoutPadQueueCapacity); !made) {
            return made;
        }
    }

    gamepads_ = Move(source);
    return Result<void>::Success();
}

void TryoutGameInput::SetGamepads(TryoutGamepads gamepads) noexcept {
    const bool took = TakesGamepads();
    takesPads_ = gamepads;
    if (took && !TakesGamepads()) {
        StopMotors();
    }
}

void TryoutGameInput::StopMotors() noexcept {
    if (!gamepads_) {
        return;
    }

    for (uint32 index = 0; index < input::MaxGamepads; ++index) {
        (void)gamepads_->SetMotors(index, input::MotorValues{});
    }
}

void TryoutGameInput::Defer(const input::InputEvent& event) noexcept {
    if (!deferred_.TryPushBack(event)) {
        // 버린 이벤트가 손을 뗀 것일 수 있다.
        lost_ = true;
        filter_.NoteEventsLost();
    }
}

void TryoutGameInput::Route(const input::InputEvent& event) noexcept {
    // 멈춰 있거나 미뤄도 자리는 따라간다. 넣는 것은 다음 거르기다.
    gameScreen_.TrackMouse(event);
    // 오래 멈춰 있어도 이동이 쌓이지 않는다. 이어 간 뒤의 첫 이동이 자리를 다시 알린다.
    if (client_ == nullptr || (suspended_ && event.type == input::InputEventType::MouseMove)) {
        return;
    }

    // 앞에 미룬 이벤트가 있으면 차례를 지킨다.
    if (filtering_ || !deferred_.IsEmpty()) {
        Defer(event);
        return;
    }

    if (args_.session == nullptr) {
        Filter(Span<const input::InputEvent>(&event, 1));
        return;
    }

    const auto run = args_.session->RunInSession(Delegate<void(Engine&)>::CreateLambda(
        [this, &event](Engine&) noexcept { Filter(Span<const input::InputEvent>(&event, 1)); }));
    if (!run && run.Error() == ErrorCode::Busy) {
        Defer(event);
    }
}

void TryoutGameInput::ShareScreen() noexcept {
    if (client_ == nullptr) {
        return;
    }

    gameScreen_.size = view_ ? view_->PixelSize() : IntVec2();
    (void)client_->WithInstance(
        [this](GameInstance& instance) noexcept { (void)instance.SetGameScreen(gameScreen_); });
}

void TryoutGameInput::Filter(Span<const input::InputEvent> events) noexcept {
    ShareScreen();
    const usize before = toGame_.Size();
    if (!ui_) {
        for (const input::InputEvent& event : events) {
            lost_ = !toGame_.TryPushBack(event) || lost_;
        }
    } else {
        if (const auto filtered = FilterThroughUi(events); !filtered) {
            // 거르지 않고 주면 메뉴가 막아야 할 입력이 게임에 간다.
            Log::Warning(LogEditorFramework,
                         "The Tryout input could not be filtered ({Error}); it is dropped and held "
                         "keys are released",
                         ErrorCodeName(filtered.Error()));
            filter_.Reset();
            lost_ = true;
            (void)toGame_.TryRemoveAt(before, toGame_.Size() - before);

            return;
        }
    }

    if (focused_) {
        return;
    }

    // 초점이 없는 화면은 놓는 것만 게임에 준다(잃은 초점과 놓은 패드).
    usize kept = before;
    for (usize index = before; index < toGame_.Size(); ++index) {
        const input::InputEventType type = toGame_[index].type;
        if (type == input::InputEventType::FocusLost ||
            type == input::InputEventType::PointerCaptureLost ||
            type == input::InputEventType::MouseLeave ||
            type == input::InputEventType::GamepadState) {
            toGame_[kept++] = toGame_[index];
        }
    }

    (void)toGame_.TryRemoveAt(kept, toGame_.Size() - kept);
}

Result<void> TryoutGameInput::FilterThroughUi(Span<const input::InputEvent> events) noexcept {
    filtering_ = true;
    ROCKS_ON_SCOPE_EXIT {
        filtering_ = false;
    };

    for (usize from = 0; from < events.Size();) {
        usize to = from;
        while (to < events.Size() && events[to].type != input::InputEventType::FocusLost) {
            ++to;
        }

        const bool lost = to < events.Size();
        to += lost ? 1 : 0;
        if (auto routed = filter_.Route(*client_, *ui_, events.Slice(from, to - from), toGame_);
            !routed) {
            return routed;
        }

        // 거르기가 게임 UI의 초점을 껐다. 그 사이 되찾았으면 뒤의 누름이 잡을 수 있게 다시 켠다.
        if (lost && focused_) {
            ui_->SetWindowFocused(true, false);
        }

        from = to;
    }

    return Result<void>::Success();
}

void TryoutGameInput::SyncPlayers() noexcept {
    if (!ui_) {
        return;
    }

    filtering_ = true;
    const auto synced = filter_.SyncPlayers(*client_, *ui_, toGame_);
    filtering_ = false;
    if (!synced) {
        // 거르개가 다음 프레임에 터치 조작을 놓는다.
        lost_ = true;
        Log::Warning(LogEditorFramework, "The Tryout player screens could not be updated ({Error})",
                     ErrorCodeName(synced.Error()));
    }
}

// --- 셸 이벤트 ---

void TryoutGameInput::RouteStateBeforePress(const ui::PointerEvent& event, Vec2 pixel) noexcept {
    const ui::Application* app = App();
    for (const input::Key key : TryoutModifierKeys) {
        if (app != nullptr && app->IsModifierKeyDown(event.userId, key)) {
            Route(input::InputEvent::KeyDown(key));
        }
    }

    // InputState는 누름의 좌표를 읽지 않고, 초점이 없던 동안의 이동은 게임에 가지 않았다.
    if (event.source == ui::PointerSource::Mouse && !pointerLocked_) {
        Route(input::InputEvent::MouseMove(pixel.x, pixel.y));
    }
}

ui::PointerReply TryoutGameInput::OnViewPointer(const ui::PointerEvent& event, Vec2 pixel,
                                                Vec2 delta) noexcept {
    ui::PointerReply reply;
    reply.handled = true;
    // 멈춘 스크립트가 게임 UI를 처리하는 중일 수 있다. 크기는 이어 간 뒤에 맞춘다.
    if (ui_ && !suspended_) {
        FitViewport();
    }

    const uint8 finger = static_cast<uint8>(event.pointerId);
    const bool touch = event.source == ui::PointerSource::Touch;
    if (touch && event.pointerId >= input::MaxTouches) {
        return reply;
    }

    if (event.type == ui::PointerEventType::Down && !focused_) {
        // 누른 자리에서 바로 잡을 수 있게 초점을 먼저 얻는다(UiToolkit 51.5절).
        if (ui::Application* app = App(); app != nullptr) {
            (void)app->SetFocus(event.userId, *view_, ui::FocusCause::Pointer);
        }

        if (focused_) {
            RouteStateBeforePress(event, pixel);
        }
    }

    if (touch) {
        // 끝난 손가락은 뒤이은 capture 잃음 알림에서 다시 끝내지 않는다.
        const bool ended =
            event.type == ui::PointerEventType::Up || event.type == ui::PointerEventType::Cancel;
        fingers_[finger] = ended ? Optional<Vec2>{} : Optional<Vec2>(pixel);
    }

    const uint32 button = 1u << static_cast<uint32>(event.button);
    switch (event.type) {
    case ui::PointerEventType::Down:
        if (touch) {
            Route(input::InputEvent::TouchBegan(finger, pixel.x, pixel.y));
            break;
        }

        pressedButtons_ |= button;
        releasedEarly_ &= ~button;
        Route(input::InputEvent::MouseDown(event.button, pixel.x, pixel.y, event.clickCount));
        break;
    case ui::PointerEventType::Up:
        if (touch) {
            Route(input::InputEvent::TouchEnded(finger, pixel.x, pixel.y));
            break;
        }

        if ((releasedEarly_ & button) != 0) {
            releasedEarly_ &= ~button;
            break;
        }

        pressedButtons_ &= ~button;
        Route(input::InputEvent::MouseUp(event.button, pixel.x, pixel.y));
        break;
    case ui::PointerEventType::Move:
        if (touch) {
            Route(input::InputEvent::TouchMoved(finger, pixel.x, pixel.y));
        } else if (event.hasDelta) {
            Route(input::InputEvent::MouseMoveRelative(pixel.x, pixel.y, delta.x, delta.y));
        } else {
            Route(input::InputEvent::MouseMove(pixel.x, pixel.y));
        }

        break;
    case ui::PointerEventType::Wheel:
        Route(input::InputEvent::MouseWheel(event.wheel, pixel.x, pixel.y));
        break;
    case ui::PointerEventType::Cancel:
        if (touch) {
            Route(input::InputEvent::TouchEnded(finger, pixel.x, pixel.y, true));
        }

        break;
    }

    if (touch) {
        reply.capture = event.type == ui::PointerEventType::Down;
        return reply;
    }

    // 게임이 마우스를 잡았거나 누른 단추가 남았으면 셸도 쥔다. 놓음 응답이 다시 청해야 계속
    // 쥔다(PointerReply::capture).
    const bool isButton =
        event.type == ui::PointerEventType::Down || event.type == ui::PointerEventType::Up;
    if (!isButton) {
        return reply;
    }

    if (WantsCapture()) {
        reply.capture = true;
        reply.lockCursor = pointerLocked_;
    } else {
        reply.releaseCapture = true;
    }

    return reply;
}

bool TryoutGameInput::OnViewKey(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && args_.commands &&
        args_.commands->Process(key.chord, key.input.repeat)) {
        return true;
    }

    input::InputEvent event = key.input;
    event.userId = 0;
    Route(event);
    // 게임이 쓰지 않은 키도 에디터의 명령이 되지 않는다(UE SLevelViewport::OnKeyDown).
    return true;
}

void TryoutGameInput::OnViewFocusChanged(bool focused) noexcept {
    if (focused_ == focused) {
        return;
    }

    focused_ = focused;
    if (ui_) {
        // 되찾은 초점으로 바로 잡지 않는다. 누름이 잡는다(GameViewportUi::SetWindowFocused).
        ui_->SetWindowFocused(focused, false);
    }

    if (!focused) {
        pressedButtons_ = 0;
        releasedEarly_ = 0;
        // FocusLost가 닿은 손가락도 모두 끝낸다.
        for (Optional<Vec2>& finger : fingers_) {
            finger = {};
        }

        ReleaseTextInput();
        Route(input::InputEvent::FocusLost());
        // 초점을 받을 다른 게임이 진동을 켜기 전에 끈다.
        if (!TakesGamepads()) {
            StopMotors();
        }
    } else if (text_) {
        text_->Connect();
    }
}

bool TryoutGameInput::OnViewTextInput(uint32 record) noexcept {
    if (!text_ || !text_->IsConnected()) {
        return false;
    }

    // 다른 입력과 같은 차례로, 세션 안에서 처리한다.
    Route(input::InputEvent::TextInputMethod(record));
    return true;
}

void TryoutGameInput::OnViewArranged() noexcept {
    if (text_) {
        text_->NotifyViewArranged();
    }
}

void TryoutGameInput::ReleaseTextInput() noexcept {
    if (!text_) {
        return;
    }

    // 미룬 입력보다 먼저 확정하면 차례가 어긋난다.
    if (text_->IsConnected() && client_ != nullptr && !filtering_ && deferred_.IsEmpty()) {
        const auto commit = [this]() noexcept {
            // 처리기가 만든 입력은 미룬다.
            filtering_ = true;
            ui_->App().RunHoldingFocus(Delegate<void()>::CreateLambda(
                [this]() noexcept { text_->Disconnect(TryoutTextInput::Ending::Commit); }));
            filtering_ = false;
        };
        if (args_.session == nullptr) {
            commit();
            return;
        }

        const auto run = args_.session->RunInSession(
            Delegate<void(Engine&)>::CreateLambda([&commit](Engine&) noexcept { commit(); }));
        if (run) {
            return;
        }
    }

    text_->Disconnect(TryoutTextInput::Ending::Hold);
}

void TryoutGameInput::CommitHeldText() noexcept {
    if (!text_ || !text_->HasHeld()) {
        return;
    }

    const bool filtering = filtering_;
    filtering_ = true;
    ui_->App().RunHoldingFocus(
        Delegate<void()>::CreateLambda([this]() noexcept { text_->CommitHeld(); }));
    filtering_ = filtering;
}

void TryoutGameInput::SyncTextInput() noexcept {
    if (!text_ || !text_->NeedsReconnect()) {
        return;
    }

    ReleaseTextInput();
    if (focused_) {
        text_->Connect();
    }
}

void TryoutGameInput::OnViewPointerCaptureLost(ui::PointerSource source, uint32 pointer) noexcept {
    if (releasing_) {
        return;
    }

    if (source == ui::PointerSource::Touch) {
        if (pointer < input::MaxTouches && fingers_[pointer]) {
            const Vec2 at = fingers_[pointer].Value();
            fingers_[pointer] = {};
            Route(input::InputEvent::TouchEnded(static_cast<uint8>(pointer), at.x, at.y, true));
        }

        return;
    }

    // 놓음에서 스스로 푼 것이면 게임이 잡고 있지도, 누르고 있지도 않다.
    if (!WantsCapture()) {
        return;
    }

    // 잃은 단추의 놓음은 오지 않는다.
    ReleasePressedButtons();
    if (ui_) {
        ui_->ReleaseCapture();
    }

    Route(input::InputEvent::CaptureLost());
}

void TryoutGameInput::ReleasePressedButtons() noexcept {
    for (uint32 index = 0; index < static_cast<uint32>(input::MouseButton::Count); ++index) {
        if ((pressedButtons_ & (1u << index)) != 0) {
            Route(input::InputEvent::MouseUp(static_cast<input::MouseButton>(index)));
        }
    }

    pressedButtons_ = 0;
}

void TryoutGameInput::OnViewHoverChanged(bool hovered) noexcept {
    hovered_ = hovered;
    if (!hovered) {
        input::InputEvent leave;
        leave.type = input::InputEventType::MouseLeave;
        Route(leave);
        // 숨긴 커서로 에디터의 다른 곳을 누르게 하지 않는다.
        SyncCursor(App());
    }
}

void TryoutGameInput::ReleaseToEditor() noexcept {
    focusRequested_ = false;
    if (ui::Application* app = App(); app != nullptr && focused_) {
        (void)app->SetFocus(0, SharedPtr<ui::Element>{});
    }

    Sync();
}

void TryoutGameInput::SetSuspended(bool suspended) noexcept {
    if (suspended_ == suspended) {
        return;
    }

    suspended_ = suspended;
    if (!suspended) {
        // 멈추기 앞에 누른 단추의 놓음은 셸 창이 이어 간 뒤에 그 자리의 요소에 준다
        // (UiWindowSet::HoldFrames). 게임 화면 밖이면 게임이 받지 못하므로 여기서 놓고, 안이면 두
        // 번 놓지 않게 뒤따르는 것을 삼킨다.
        releasedEarly_ |= pressedButtons_;
        ReleasePressedButtons();
        return;
    }

    if (ui::Application* app = App(); app != nullptr) {
        releasing_ = true;
        app->ReleasePointerCaptures(*view_, ui::PointerSource::Mouse);
        releasing_ = false;
    }

    RestoreCursor();
    StopMotors();
}

void TryoutGameInput::FocusGame() noexcept {
    if (ui::Application* app = App(); app != nullptr && !focused_) {
        (void)app->SetFocus(0, *view_);
    }
}

void TryoutGameInput::FocusGameWhenShown() noexcept {
    if (!focusRequested_ && !focused_) {
        focusRequested_ = true;
        captureWithFocus_ = false;
    }
}

// --- 게임이 청한 창 기능 ---

Result<void> TryoutGameInput::SetCursorVisible(bool visible) noexcept {
    cursorHidden_ = !visible;
    return Result<void>::Success();
}

Result<void> TryoutGameInput::SetMouseLocked(bool locked) noexcept {
    mouseConfined_ = locked;
    return Result<void>::Success();
}

Result<void> TryoutGameInput::LockPointer(float x, float y) noexcept {
    pointerLocked_ = true;
    lockPixel_ = Vec2(x, y);
    return Result<void>::Success();
}

void TryoutGameInput::UnlockPointer() noexcept {
    pointerLocked_ = false;
}

Result<void> TryoutGameInput::FocusViewport() noexcept {
    captureWithFocus_ = true;
    ui::Application* app = App();
    if (app == nullptr) {
        // 아직 열지 않은 화면(BeginPlay)이면 놓인 뒤에 준다. 탭 뒤에 숨은 화면은 나중에 보일 때
        // 초점을 가로채지 않게 버린다.
        focusRequested_ = !shown_;
        return Result<void>::Success();
    }

    if (!IsTryoutWindowActive(*app)) {
        focusRequested_ = true;
        return Result<void>::Success();
    }

    focusRequested_ = false;
    return focused_ ? Result<void>::Success() : app->SetFocus(0, *view_);
}

void TryoutGameInput::GiveRequestedFocus(ui::Application& app) noexcept {
    const IntVec2 size = view_->PixelSize();
    // 배치 전이면 잡을 자리(화면 가운데)를 모른다.
    if (!focusRequested_ || size.x <= 0 || size.y <= 0) {
        return;
    }

    focusRequested_ = false;
    if (ui_) {
        FitViewport();
    }

    if (auto given = app.SetFocus(0, *view_); !given) {
        Log::Warning(LogEditorFramework, "The Tryout view could not take the keyboard ({Error})",
                     ErrorCodeName(given.Error()));
        return;
    }

    // 초점을 청한 게임은 이어서 잡았지만 초점이 없어 듣지 않았다(PlayerScreenUi::SetInputMode).
    if (captureWithFocus_ && ui_ && ui::IsPermanentCapture(ui_->InputState().captureMode)) {
        ui_->CaptureNow();
    }
}

Result<void> TryoutGameInput::SetCursorPosition(float x, float y) noexcept {
    ui::Application* app = App();
    const SharedPtr<ui::CursorService> cursor =
        app != nullptr ? app->GetCursorService() : SharedPtr<ui::CursorService>{};
    // 초점 없는 화면은 에디터의 커서를 옮기지 않는다.
    if (!cursor || !focused_) {
        return Result<void>::Success();
    }

    return cursor->MovePointer(view_->WindowPointOf(Vec2(x, y)));
}

void TryoutGameInput::Sync() noexcept {
    ui::Application* app = App();
    // 떼인 화면은 창에서 뗀다.
    SyncTextInput();
    if (app == nullptr) {
        RestoreCursor();
        return;
    }

    shown_ = true;
    // 뒤에 있는 창은 초점과 마우스를 가져가지 않는다. 앞에 오면 준다.
    const bool active = IsTryoutWindowActive(*app);
    if (active) {
        GiveRequestedFocus(*app);
    }

    bool held = app->HasMouseCapture(*view_, 0, 0);
    const bool locked = held && app->IsCursorLocked(ui::PointerSource::Mouse, 0, 0);
    const bool wants = WantsCapture();
    if (held && (!wants || (locked && !pointerLocked_))) {
        releasing_ = true;
        app->ReleasePointerCaptures(*view_, ui::PointerSource::Mouse);
        releasing_ = false;
        held = false;
    }

    if (active && wants && (!held || (pointerLocked_ && !locked))) {
        // 커서를 잠그지 않으면 자리는 쓰이지 않는다.
        const auto captured =
            app->CapturePointer(*view_, view_->WindowPointOf(lockPixel_), pointerLocked_);
        if (captured) {
            reportedCapture_ = false;
        } else {
            if (!reportedCapture_) {
                reportedCapture_ = true;
                Log::Warning(LogEditorFramework,
                             "The Tryout view could not capture the mouse ({Error})",
                             ErrorCodeName(captured.Error()));
            }

            pressedButtons_ = 0;
            if (ui_) {
                ui_->ReleaseCapture();
            }
        }
    }

    SyncCursor(app);
}

void TryoutGameInput::SyncCursor(ui::Application* app) noexcept {
    if (suspended_) {
        return;
    }

    const SharedPtr<ui::CursorService> cursor =
        app != nullptr ? app->GetCursorService() : SharedPtr<ui::CursorService>{};
    if (cursor.Get() != cursor_.Get()) {
        // 화면이 다른 창으로 옮겨 갔다.
        RestoreCursor();
        cursor_ = cursor;
    }

    if (!cursor_) {
        return;
    }

    const bool hidden = cursorHidden_ && (hovered_ || app->HasMouseCapture(*view_, 0, 0));
    if (hidden != appliedHidden_) {
        // 지원하지 않는 창은 커서가 보인 채 돈다.
        (void)cursor_->SetCursorVisible(!hidden);
        appliedHidden_ = hidden;
    }

    Optional<IntRect> area;
    if (mouseConfined_ && focused_) {
        const IntVec2 size = view_->PixelSize();
        const Vec2 from = view_->WindowPointOf(Vec2());
        const Vec2 to =
            view_->WindowPointOf(Vec2(static_cast<float>(size.x), static_cast<float>(size.y)));
        area = IntRect({static_cast<int32>(math::Floor(from.x + 0.5f)),
                        static_cast<int32>(math::Floor(from.y + 0.5f))},
                       {static_cast<int32>(math::Floor(to.x + 0.5f)),
                        static_cast<int32>(math::Floor(to.y + 0.5f))});
    }

    const bool same = area.HasValue() == appliedArea_.HasValue() &&
                      (!area || area.Value() == appliedArea_.Value());
    if (!same) {
        (void)cursor_->ConfinePointer(area);
        appliedArea_ = area;
    }
}

void TryoutGameInput::RestoreCursor() noexcept {
    if (cursor_ && appliedArea_) {
        (void)cursor_->ConfinePointer({});
    }

    if (cursor_ && appliedHidden_) {
        (void)cursor_->SetCursorVisible(true);
    }

    appliedArea_ = {};
    appliedHidden_ = false;
    cursor_.Reset();
}

} // namespace rocks::editor
