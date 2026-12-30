#include <UiFramework/Controls/InputKeySelector.h>
#include <Localization/Loc.h>

namespace rocks::ui {

namespace {

// UE SInputKeySelector 기본 문구다(DefaultKeySelectionText "..."·DefaultEmptyText "Empty").
constexpr TextLiteral KeySelectorSelectingText =
    Loc("InputKeySelector.Selecting", "...",
        {.note = "Shown in a key selector while it waits for a key press."});
constexpr TextLiteral KeySelectorEmptyText =
    Loc("InputKeySelector.Empty", "Empty", {.note = "Shown in a key selector with no key."});

} // namespace

Result<void> InputKeySelector::Construct(Args&& args) noexcept {
    // 모양은 UE SInputKeySelector처럼 핵심 스타일 "Button"이다. 크기는 내용에서 나온다(고정 크기
    // 없음 — 23.4절).
    auto result = Button::Construct({.content = args.content, .color = Move(args.color)});
    if (result) {
        result = SetMargin(args.margin);
    }

    if (result) {
        result = SetSelectedKey(args.selectedKey);
    }

    if (result) {
        result = SetCaption(Move(args.caption));
    }

    if (result) {
        SetAllowModifiers(args.allowModifiers);
        SetAllowGamepad(args.allowGamepad);
        SetOnSelected(Move(args.onSelected));
    }

    return result;
}

InputKeySelector::InputKeySelector(Allocator& allocator) noexcept
    : Button(allocator) {
    // 키 이름은 가운데다(UE SInputKeySelector의 ETextJustify::Center).
    SetContentAlignment(StackAlignment::Center, StackAlignment::Center);
}

Result<void> InputKeySelector::RefreshCaption(KeyChord chord, bool selecting) noexcept {
    if (!caption_) {
        return Result<void>::Success();
    }

    if (selecting) {
        return caption_.Execute(KeySelectorSelectingText);
    }

    if (chord == KeyChord{}) {
        return caption_.Execute(KeySelectorEmptyText);
    }

    auto label = KeyChordText(chord);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    return caption_.Execute(label.Value());
}

Result<void> InputKeySelector::SetSelectedKey(KeyChord chord) noexcept {
    if (!chord.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto result = RefreshCaption(chord, false);
    if (result) {
        selected_ = chord;
        selecting_ = false;
    }

    return result;
}

KeyChord InputKeySelector::SelectedKey() const noexcept {
    return selected_;
}

bool InputKeySelector::IsSelecting() const noexcept {
    return selecting_;
}

void InputKeySelector::SetAllowModifiers(bool enabled) noexcept {
    allowModifiers_ = enabled;
}

Result<void> InputKeySelector::SetMargin(Vec4 margin) noexcept {
    return SetContentPadding(margin);
}

Vec4 InputKeySelector::GetMargin() const noexcept {
    return GetContentPadding();
}

void InputKeySelector::SetAllowGamepad(bool enabled) noexcept {
    allowGamepad_ = enabled;
}

void InputKeySelector::SetOnSelected(Delegate<void(KeyChord)>&& callback) noexcept {
    selectedEvent_ = Move(callback);
}

Result<void> InputKeySelector::SetCaption(Delegate<Result<void>(const Text&)>&& callback) noexcept {
    caption_ = Move(callback);
    return RefreshCaption(selected_, selecting_);
}

void InputKeySelector::OnActivated() noexcept {
    if (RefreshCaption(selected_, true)) {
        selecting_ = true;
        selectingUser_ = activationUser_;
    }
}

void InputKeySelector::Cancel() noexcept {
    if (selecting_) {
        selecting_ = false;
        (void)RefreshCaption(selected_, false);
    }
}

bool InputKeySelector::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                         KeyChord chord) noexcept {
    if (!selecting_ || selectingUser_ != user) {
        return false;
    }

    // 패드 버튼은 키가 없는 키 이벤트로 온다(20.8절) — 그 버튼을 고른다.
    if (chord.gamepad != input::GamepadButton::Count) {
        return HandleGamepadButton(user, chord.gamepad);
    }

    if (event.repeat || event.key == input::Key::None || KeyModifierBit(event.key)) {
        return true;
    }

    if (event.key == input::Key::Escape) {
        Cancel();
        return true;
    }

    if (!allowModifiers_) {
        chord = {event.key};
    }

    Select(chord);
    return true;
}

void InputKeySelector::Select(KeyChord chord) noexcept {
    if (SetSelectedKey(chord)) {
        selectedEvent_.ExecuteIfBound(chord);
    }
}

PointerReply InputKeySelector::OnPreviewPointerDown(const PointerEvent& event) noexcept {
    if (selecting_ && selectingUser_ == event.userId && event.source == PointerSource::Mouse &&
        event.button < input::MouseButton::Count) {
        Select({.mouse = event.button});
        return {.handled = true};
    }

    return {};
}

PointerReply InputKeySelector::OnPointerEvent(const PointerEvent& event) noexcept {
    if (selecting_) {
        return {};
    }

    if (event.source == PointerSource::Mouse && event.type == PointerEventType::Down &&
        event.button == input::MouseButton::Right && selected_ != KeyChord{}) {
        Select({});
        return {.handled = true};
    }

    activationUser_ = event.userId;
    return Button::OnPointerEvent(event);
}

bool InputKeySelector::HandleGamepadButton(uint32 user, input::GamepadButton button) noexcept {
    if (selecting_ && user == selectingUser_) {
        if (allowGamepad_) {
            Select({.gamepad = button});
        }

        return true;
    }

    if (!selecting_ && allowGamepad_ && button == input::GamepadButton::West &&
        selected_ != KeyChord{}) {
        Select({});
        return true;
    }

    return false;
}

KeyReply InputKeySelector::OnKeyEvent(const KeyEvent& key) noexcept {
    const uint32 user = key.user;
    // 패드 버튼은 키 경로로 온다(20.8절). 선택 중이면 그 버튼을 고른다.
    if (key.chord.gamepad != input::GamepadButton::Count &&
        key.input.type == input::InputEventType::KeyDown &&
        HandleGamepadButton(user, key.chord.gamepad)) {
        return KeyReply::Handled();
    }

    if (selecting_) {
        return KeyReply::Handled();
    }

    activationUser_ = user;
    return Button::OnKeyEvent(key);
}

void InputKeySelector::OnFocusLost(uint32 user) noexcept {
    Button::OnFocusLost(user);
    if (user == selectingUser_) {
        Cancel();
    }
}

} // namespace rocks::ui
