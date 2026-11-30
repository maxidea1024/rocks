#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/EyeDropperButton.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogEyeDropper{"UiFramework.EyeDropper"};
// 글자(영어 — UE LOCTEXT와 같은 문구)다.
constexpr StringView EscapeCueText = "Esc";
constexpr StringView DropperToolTipText =
    "Activates the eye-dropper for selecting a colored pixel from any window.";
constexpr StringView DropperActiveToolTipText = "Hit Escape key to stop the eye dropper";
constexpr StringView DropperUnavailableText =
    "Screen color sampling is not available on this platform";

} // namespace

EyeDropperButton::EyeDropperButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Button(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

EyeDropperButton::~EyeDropperButton() noexcept = default;

Result<void> EyeDropperButton::Initialize(float fontSize) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(fontSize) || fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    auto icon = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto text = Text::Invariant(allocator_, EscapeCueText);
    if (!icon || !label || !row || !text) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 켜진 동안 아이콘 옆에 "Esc"를 보인다(UE는 아이콘 위에 겹친다 — 48 폭에 둘이 들어간다).
    auto ready = shaper_->Shape(*label.Value(), text.Value(), fontSize_);
    const StackPanel::SlotArgs slots[] = {
        {.align = StackAlignment::Center, .content = icon.Value()},
        {.align = StackAlignment::Center, .content = label.Value()}};
    if (ready) {
        ready = row.Value()->Construct({.slots = slots});
    }

    if (ready) {
        ready = Construct({.content = row.Value(),
                           .contentPadding = EyeDropperPadding,
                           .horizontalAlignment = StackAlignment::Center,
                           .verticalAlignment = StackAlignment::Center});
    }

    if (ready) {
        ready = SetToolTipFactory(
            Element::ToolTipFactory::CreateLambda([this]() noexcept { return MakeToolTip(); }));
    }

    if (!ready) {
        return ready;
    }

    icon_ = icon.Value();
    escape_ = label.Value();
    initialized_ = true;
    RefreshVisuals();
    return Result<void>::Success();
}

void EyeDropperButton::SetOnValueChanged(Delegate<void(LinearColor)>&& callback) noexcept {
    valueChanged_ = Move(callback);
}

void EyeDropperButton::SetOnBegin(Delegate<void()>&& callback) noexcept {
    begin_ = Move(callback);
}

void EyeDropperButton::SetOnComplete(Delegate<void(bool)>&& callback) noexcept {
    complete_ = Move(callback);
}

bool EyeDropperButton::IsActive() const noexcept {
    return active_;
}

bool EyeDropperButton::HasService() const noexcept {
    const UiHostServices* host = FindUiHostServices();
    return host && host->ScreenColor();
}

bool EyeDropperButton::Sampling() const noexcept {
    return active_ && left_ && !reentered_;
}

void EyeDropperButton::ApplyStyles(const UiHostServices& host) noexcept {
    Button::ApplyStyles(host);
    // 화면 색 서비스가 없으면 비활성이다(툴팁이 까닭을 말한다 — 조용히 무시하지 않는다).
    SetEnabled(static_cast<bool>(host.ScreenColor()));
}

Result<SharedPtr<Element>> EyeDropperButton::MakeToolTip() noexcept {
    const StringView value = !HasService() ? DropperUnavailableText
                             : active_     ? DropperActiveToolTipText
                                           : DropperToolTipText;
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto text = Text::Invariant(allocator_, value);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !text || !tip) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto shaped =
        shaper_->Shape(*label.Value(), text.Value(), DefaultToolTipStyle().text.font.size);
    if (shaped) {
        shaped = tip.Value()->Construct({.text = label.Value()});
    }

    if (!shaped) {
        return Result<SharedPtr<Element>>::Failure(shaped.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

void EyeDropperButton::RefreshVisuals() noexcept {
    if (!initialized_) {
        return;
    }

    // 켜진 동안 아이콘을 어둡게 하고 "Esc"를 보인다(UE
    // GetDropperImageColor·GetEscapeTextVisibility).
    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = icons::ColorPickerEyeDropper;
    brush.imageSize = EyeDropperIconSize;
    brush.tint = active_ ? EyeDropperActiveTint : LinearColor{1, 1, 1, 1};
    (void)icon_->SetBrush(brush);
    escape_->SetVisibility(active_ ? Visibility::HitTestInvisible : Visibility::Collapsed);
    InvalidateLayout();
}

void EyeDropperButton::OnActivated() noexcept {
    // 포인터 놓음의 활성화만 켠다(키보드는 capture할 포인터가 없다 — UE도 놓음에서만 켠다).
    if (pointerUp_ && !active_) {
        startedOnUp_ = true;
    }

    Button::OnActivated();
}

void EyeDropperButton::Start() noexcept {
    Application* app = Application::Find(*this);
    if (!app || !HasService()) {
        Log::Warning(LogEyeDropper,
                     "The eye dropper cannot start: no screen color service is attached");
        return;
    }

    // 프레임마다 읽는다(UE OnPreTick). 타이머가 있는 동안 앱은 프레임을 이어 간다. 타이머를 걸 수
    // 없으면 읽지 못하므로 켜지 않는다(켜진 채 아무것도 하지 않는 상태를 만들지 않는다).
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!self) {
        Log::Warning(LogEyeDropper,
                     "The eye dropper cannot start: the button has no owning parent for its frame "
                     "timer");
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { SampleFrame(); }));
    if (!timer) {
        Log::Warning(LogEyeDropper,
                     "The eye dropper cannot start: the frame timer failed ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    frameTimer_ = Move(timer.Value());
    active_ = true;
    left_ = false;
    reentered_ = false;
    lastCursor_.Reset();
    lastFailure_ = ErrorCode::None;

    // 팝업의 Esc 닫기보다 먼저 Esc를 받게 키보드 초점을 잡는다.
    (void)app->SetFocus(captureUser_, *this, FocusCause::Pointer);
    RefreshVisuals();
    begin_.ExecuteIfBound();
}

void EyeDropperButton::Finish(bool cancelled) noexcept {
    if (!active_) {
        return;
    }

    // capture를 놓는 동안 capture 잃음 통지가 다시 끝내지 않게 먼저 끈다.
    active_ = false;
    left_ = false;
    reentered_ = false;
    lastCursor_.Reset();
    frameTimer_.Reset();
    if (Application* app = Application::Find(*this)) {
        app->ReleasePointerCaptures(*this);
    }

    RefreshVisuals();
    complete_.ExecuteIfBound(cancelled);
}

void EyeDropperButton::Cancel() noexcept {
    Finish(true);
}

void EyeDropperButton::SampleFrame() noexcept {
    if (!Sampling()) {
        return;
    }

    // 켜진 동안 서비스를 떼면 읽지 않는다 — 한 번 남기고, 끝은 사용자의 놓음·Esc에 맡긴다(타이머
    // 콜백 안에서 타이머를 놓지 않는다).
    const UiHostServices* host = FindUiHostServices();
    if (!host || !host->ScreenColor()) {
        if (lastFailure_ != ErrorCode::NotFound) {
            lastFailure_ = ErrorCode::NotFound;
            Log::Warning(LogEyeDropper,
                         "The screen color service was detached; the eye dropper stops sampling");
        }

        return;
    }

    auto sample = host->ScreenColor()->ReadUnderCursor();
    if (!sample) {
        // 그 프레임은 색을 바꾸지 않는다. 실패 종류가 바뀔 때만 남긴다(프레임마다 쌓이지 않게).
        if (sample.Error() != lastFailure_) {
            lastFailure_ = sample.Error();
            Log::Debug(LogEyeDropper,
                       "The screen color under the cursor could not be read: {Error}",
                       ErrorCodeName(sample.Error()));
        }

        return;
    }

    lastFailure_ = ErrorCode::None;
    const ScreenColorSample& value = sample.Value();
    // 커서가 움직였을 때만 알린다(UE OnPreTick — 같은 자리면 다시 알리지 않는다).
    const bool moved = !lastCursor_ || lastCursor_.Value() != value.position;
    lastCursor_ = value.position;
    if (moved) {
        valueChanged_.ExecuteIfBound(value.color);
    }
}

PointerReply EyeDropperButton::OnPointerEvent(const PointerEvent& event) noexcept {
    if (active_) {
        switch (event.type) {
        case PointerEventType::Move:
            // 버튼을 벗어나면 읽기를 이어 가고, 벗어난 뒤 돌아오면 멈춘다(UE OnMouseMove).
            if (GetGeometry().Contains(event.position)) {
                if (left_) {
                    reentered_ = true;
                }
            } else {
                left_ = true;
                reentered_ = false;
            }

            return {.handled = true};
        case PointerEventType::Down:
            return {.handled = true};
        case PointerEventType::Up:
            // 켜진 뒤의 놓음은 어느 버튼이든 확정이다(UE OnMouseButtonUp).
            Finish(false);
            return {.handled = true, .releaseCapture = true};
        case PointerEventType::Cancel:
            Finish(true);
            return {.handled = true, .releaseCapture = true};
        default:
            return {.handled = true};
        }
    }

    // 놓음의 활성화로 켜지면 그 capture를 그대로 쥔다(UE Reply.CaptureMouse).
    pointerUp_ = event.type == PointerEventType::Up;
    startedOnUp_ = false;
    PointerReply reply = Button::OnPointerEvent(event);
    pointerUp_ = false;
    if (startedOnUp_) {
        startedOnUp_ = false;
        captureSource_ = event.source;
        captureUser_ = event.userId;
        capturePointer_ = event.pointerId;
        Start();
        if (active_) {
            reply.releaseCapture = false;
            reply.capture = true;
        }
    }

    return reply;
}

KeyReply EyeDropperButton::OnKeyEvent(const KeyEvent& key) noexcept {
    // 켜진 동안 Esc는 취소다(UE OnKeyDown).
    if (active_ && key.input.type == input::InputEventType::KeyDown &&
        key.input.key == input::Key::Escape) {
        Finish(true);
        return KeyReply::Handled();
    }

    return Button::OnKeyEvent(key);
}

void EyeDropperButton::OnPointerCaptureLost(PointerSource source, uint32 userId,
                                            uint32 pointerId) noexcept {
    Button::OnPointerCaptureLost(source, userId, pointerId);
    if (!active_ || source != captureSource_ || userId != captureUser_ ||
        pointerId != capturePointer_) {
        return;
    }

    // 버튼 밖(읽는 중)에서 잃으면 확정, 버튼 위에서 잃으면 취소다(Rocks 결정 — UE는 위에서 잃으면
    // 아무것도 하지 않아 켜진 채 남는다).
    Finish(!Sampling());
}

input::MouseCursor EyeDropperButton::QueryMouseCursor(Vec2 position) const noexcept {
    // 읽는 동안 스포이드 커서다(UE OnCursorQuery).
    if (Sampling()) {
        return input::MouseCursor::EyeDropper;
    }

    return Button::QueryMouseCursor(position);
}

} // namespace rocks::ui
