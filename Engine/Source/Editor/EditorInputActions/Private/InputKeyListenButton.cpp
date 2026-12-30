#include "InputKeyListenButton.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace input_key_listen_button_file {

namespace {

constexpr LogCategory LogInputKeyListen{"EditorInputActions.KeyListen"};

constexpr ui::ThemeSlot ListeningTint = ui::ThemeSlot::AccentOrange;

} // namespace

} // namespace input_key_listen_button_file

using namespace input_key_listen_button_file;

InputKeyListenButton::InputKeyListenButton(Allocator& allocator) noexcept
    : Button(allocator), allocator_(allocator) {
}

InputKeyListenButton::~InputKeyListenButton() noexcept {
    // 사라지는 중에는 아이콘을 다시 그리게 하지 않는다.
    image_.Reset();
    EndListening(State::Idle);
}

Result<void> InputKeyListenButton::Initialize(Args&& args) noexcept {
    if (image_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper || !args.onHeard.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!image) {
        return Result<void>::Failure(image.Error());
    }

    image.Value()->SetDesiredSize(ui::icons::Icon16);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    // 빈 brush라 실패하지 않는다. ShowIcon까지 그림이 없다.
    (void)image.Value()->SetBrush(ui::StyleBrush::None().Resolve(ui::DefaultThemeColors(), {}));
    auto built = Construct({.content = image.Value(),
                            .horizontalAlignment = ui::StackAlignment::Center,
                            .verticalAlignment = ui::StackAlignment::Center});
    if (built) {
        built = SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        args_ = Move(args);
        image_ = Move(image.Value());
    }

    return built;
}

Result<void> InputKeyListenButton::ShowIcon(ui::VectorImageKey icon, ui::ThemeSlot tint,
                                            const Text& toolTip) noexcept {
    if (!image_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto set = ui::SetTextToolTip(*this, allocator_, args_.shaper, toolTip); !set) {
        return set;
    }

    icon_ = icon;
    tint_ = tint;
    RefreshIcon();
    return Result<void>::Success();
}

void InputKeyListenButton::RefreshIcon() noexcept {
    if (image_ && !icon_.IsNull()) {
        const ui::ThemeSlot tint = IsListening() ? ListeningTint : tint_;
        // 크기와 색이 상수라 실패하지 않는다.
        (void)image_->SetStyleBrush(ui::StyleBrush::Svg(icon_, ui::icons::Icon16, tint));
    }
}

// ---- 시작과 끝 ----

void InputKeyListenButton::OnActivated() noexcept {
    if (IsListening()) {
        StopListening();
    } else {
        Listen(ActivatingUser(), ActivatingCause());
    }
}

void InputKeyListenButton::Listen(uint32 user, ui::FocusCause cause) noexcept {
    ui::Application* const app = ui::Application::Find(*this);
    if (app == nullptr || !image_) {
        return;
    }

    // 초점을 잃으면 그만두므로 먼저 초점을 가진다. 다른 듣기 단추는 이때 그만둔다.
    EndListening(State::Idle);
    auto ready = app->SetFocus(user, *this, cause);
    if (ready && (app->GetFocus(user).Get() != this || !CanHear())) {
        // 초점을 잃은 칸이 값을 쓰면서 이 단추를 끄거나 뗐다. 듣기를 끝낼 신호가 더 오지 않는다.
        return;
    }

    if (ready) {
        ready = Hook(*app);
    }

    if (!ready) {
        Log::Warning(LogInputKeyListen, "The key button could not start listening: {Error}",
                     ErrorCodeName(ready.Error()));
        return;
    }

    user_ = user;
    state_ = State::Listening;
    listener_.Start();
    OpenGamepads(*app);
    RefreshIcon();
}

Result<void> InputKeyListenButton::Hook(ui::Application& app) noexcept {
    auto context = app.WeakContext();
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    auto added = app.AddInputPreprocessor(
        ui::Application::InputPreprocessor::CreateRaw(this, &InputKeyListenButton::Preview),
        {.stage = ui::InputPreprocessorStage::Editor});
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    hookApp_ = Move(context.Value());
    hook_ = added.Value();
    return Result<void>::Success();
}

void InputKeyListenButton::Unhook() noexcept {
    if (const auto app = hookApp_.Lock(); app && *app) {
        (*app)->RemoveInputPreprocessor(hook_);
    }

    hookApp_.Reset();
    hook_ = 0;
}

void InputKeyListenButton::OpenGamepads(ui::Application& app) noexcept {
    const SharedPtr<ui::Element> self = Parent() != nullptr ? Parent()->FindChild(this) : nullptr;
    if (!args_.gamepads || !self) {
        return;
    }

    auto opened = args_.gamepads->Open();
    gamepadsOpen_ = static_cast<bool>(opened);
    if (opened) {
        auto timer = app.StartFrameTimer(self, Delegate<void(double)>::CreateLambda(
                                                   [this](double) noexcept { PollGamepads(); }));
        if (timer) {
            gamepadTimer_ = Move(timer.Value());
            return;
        }

        opened = Result<void>::Failure(timer.Error());
        args_.gamepads->Close();
        gamepadsOpen_ = false;
    }

    // 패드가 없는 플랫폼도 여기로 온다. 키보드와 마우스는 그대로 듣는다.
    Log::Info(LogInputKeyListen, "Listening for a key without gamepads: {Error}",
              ErrorCodeName(opened.Error()));
}

void InputKeyListenButton::EndListening(State next) noexcept {
    state_ = next;
    gamepadTimer_.Reset();
    if (gamepadsOpen_) {
        gamepadsOpen_ = false;
        args_.gamepads->Close();
    }

    if (next == State::Idle) {
        Unhook();
    }

    RefreshIcon();
}

bool InputKeyListenButton::CanHear() const noexcept {
    const ui::Application* const app = ui::Application::Find(*this);
    return app != nullptr && app->GetRoot() && IsInputPathActive(*app->GetRoot(), false);
}

void InputKeyListenButton::StopListening() noexcept {
    if (IsListening()) {
        EndListening(State::Idle);
    }
}

void InputKeyListenButton::Finish(input::InputKey key, State next) noexcept {
    // 받는 쪽이 이 단추를 떼도 부르는 동안은 살아 있게 한다.
    const SharedPtr<ui::Element> self = Parent() != nullptr ? Parent()->FindChild(this) : nullptr;
    EndListening(next);
    args_.onHeard.ExecuteIfBound(key);
}

void InputKeyListenButton::OnFocusLost(uint32 user) noexcept {
    Button::OnFocusLost(user);
    if (user == user_) {
        StopListening();
    }
}

void InputKeyListenButton::OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept {
    Button::OnFocusHolderEnabledChanged(user, enabled);
    if (user == user_ && !enabled) {
        StopListening();
    }
}

// ---- 입력 ----

bool InputKeyListenButton::Preview(const ui::InputPreview& input) noexcept {
    if (IsListening() && !CanHear()) {
        StopListening();
        return false;
    }

    if (input.user != user_) {
        return false;
    }

    switch (state_) {
    case State::Idle:
        return false;
    case State::AwaitingButtonRelease:
        return input.pointer != nullptr && PreviewButtonRelease(*input.pointer);
    case State::AwaitingKeyRelease:
        return input.key != nullptr && PreviewKeyRelease(*input.key);
    case State::Listening:
        break;
    }

    if (input.pointer != nullptr) {
        return PreviewPointer(*input.pointer);
    }

    return input.key != nullptr && PreviewKey(*input.key);
}

bool InputKeyListenButton::PreviewKey(const input::InputEvent& event) noexcept {
    if (const Optional<input::InputKey> key = listener_.HearKey(event); key.HasValue()) {
        awaitedKey_ = event.key;
        Finish(key.Value(), State::AwaitingKeyRelease);
        return true;
    }

    // 되풀이는 다른 요소의 단축키가 되지 않게 삼킨다. 뗌은 전에 누른 키의 것이라 그대로 보낸다.
    return event.type == input::InputEventType::KeyDown && event.repeat;
}

bool InputKeyListenButton::PreviewPointer(const ui::PointerEvent& event) noexcept {
    const bool down = event.type == ui::PointerEventType::Down;
    if (event.source == ui::PointerSource::Touch) {
        // 터치 키는 목록에서 고른다. 터치는 그만두기이고 닿은 요소로 그대로 간다. 이 단추에 닿은
        // 터치는 떼면서 단추를 누르므로 그때 그만둔다. 여기서 끝내면 그 뗌이 다시 시작한다.
        if (down && !GetGeometry().Contains(event.position)) {
            StopListening();
        }

        return false;
    }

    if (down && event.button == input::MouseButton::Left &&
        GetGeometry().Contains(event.position)) {
        awaitedButton_ = event.button;
        EndListening(State::AwaitingButtonRelease);
        return true;
    }

    const Optional<input::InputKey> key = listener_.HearPointer(event);
    if (!key.HasValue()) {
        return false;
    }

    awaitedButton_ = event.button;
    Finish(key.Value(), down ? State::AwaitingButtonRelease : State::Idle);
    return true;
}

bool InputKeyListenButton::PreviewButtonRelease(const ui::PointerEvent& event) noexcept {
    if (event.source != ui::PointerSource::Mouse || event.button != awaitedButton_) {
        return false;
    }

    const bool up = event.type == ui::PointerEventType::Up;
    if (up || event.type == ui::PointerEventType::Down ||
        event.type == ui::PointerEventType::Cancel) {
        // 새 누름이나 취소면 기다리던 뗌은 오지 않는다. 그 사건은 그대로 보낸다.
        EndListening(State::Idle);
    }

    return up;
}

bool InputKeyListenButton::PreviewKeyRelease(const input::InputEvent& event) noexcept {
    if (event.key != awaitedKey_) {
        return false;
    }

    if (event.type == input::InputEventType::KeyDown && event.repeat) {
        return true;
    }

    // 새 누름이면 기다리던 뗌은 오지 않는다(다른 창에서 뗐다). 그 누름은 그대로 보낸다.
    EndListening(State::Idle);
    return event.type == input::InputEventType::KeyUp;
}

void InputKeyListenButton::PollGamepads() noexcept {
    if (!IsListening() || !CanHear()) {
        StopListening();
        return;
    }

    if (const auto key = listener_.HearGamepads(args_.gamepads->Poll()); key.HasValue()) {
        Finish(key.Value(), State::Idle);
    }
}

} // namespace rocks::editor
