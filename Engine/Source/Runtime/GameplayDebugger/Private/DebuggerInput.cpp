#include "DebuggerInput.h"

namespace rocks::detail {

namespace {

bool IsShiftDown(const input::InputState& input) noexcept {
    return input.IsDown(input::Key::LeftShift) || input.IsDown(input::Key::RightShift);
}

// key의 Shift, Ctrl, Alt가 지금 눌린 것과 같다.
bool HasModifiers(const input::InputState& input, const GameplayDebuggerKey& key) noexcept {
    const bool control =
        input.IsDown(input::Key::LeftControl) || input.IsDown(input::Key::RightControl);
    const bool alt = input.IsDown(input::Key::LeftAlt) || input.IsDown(input::Key::RightAlt);
    return key.shift == IsShiftDown(input) && key.control == control && key.alt == alt;
}

} // namespace

DebuggerInput::DebuggerInput(Allocator& allocator) noexcept
    : requests_(allocator), taken_(allocator) {
}

void DebuggerInput::Read(input::InputState& input, double now, double holdSeconds, bool isActive,
                         Span<const DebuggerKeyBinding> bindings) noexcept {
    ReadActivation(input, now, holdSeconds);
    if (isActive) {
        ReadRest(input, bindings);
    }

    for (usize index = taken_.Size(); index > 0; --index) {
        const input::Key key = taken_[index - 1];
        const bool isDown = input.IsDown(key);
        input.Hide(key);
        if (!isDown) {
            (void)taken_.TryRemoveAt(index - 1);
        }
    }
}

void DebuggerInput::ReadActivation(const input::InputState& input, double now,
                                   double holdSeconds) noexcept {
    if (Take(input, keys_.activation)) {
        holding_ = true;
        selecting_ = false;
        pressedAt_ = now;
    }

    if (!holding_) {
        return;
    }

    if (input.IsDown(keys_.activation)) {
        selecting_ = selecting_ || now - pressedAt_ >= holdSeconds;
        if (selecting_) {
            Push(IsShiftDown(input) ? DebuggerRequestKind::SelectOwn
                                    : DebuggerRequestKind::SelectViewed);
        }

        return;
    }

    holding_ = false;
    // 뗀 것이 아니라 입력이 끊겼으면(UI가 입력을 가져감) 아무 일도 하지 않는다.
    if (!selecting_ && input.WasReleased(keys_.activation)) {
        Push(IsShiftDown(input) ? DebuggerRequestKind::ToggleOwn : DebuggerRequestKind::Toggle);
    }
}

void DebuggerInput::ReadRest(const input::InputState& input,
                             Span<const DebuggerKeyBinding> bindings) noexcept {
    if (Take(input, keys_.nextRow)) {
        Push(DebuggerRequestKind::NextRow);
    }

    if (Take(input, keys_.previousRow)) {
        Push(DebuggerRequestKind::PreviousRow);
    }

    GameplayDebuggerKey camera;
    camera.key = keys_.camera;
    if (HasModifiers(input, camera) && Take(input, camera.key)) {
        Push(DebuggerRequestKind::ToggleCamera);
    }

    GameplayDebuggerKey gameUi;
    gameUi.key = keys_.gameUi;
    gameUi.control = true;
    if (HasModifiers(input, gameUi) && Take(input, gameUi.key)) {
        Push(DebuggerRequestKind::ToggleGameUi);
    }

    for (usize slot = 0; slot < DebuggerSlotsPerRow; ++slot) {
        if (Take(input, keys_.slots[slot])) {
            Push(DebuggerRequestKind::Slot, slot);
        }
    }

    for (usize index = 0; index < bindings.Size(); ++index) {
        const DebuggerKeyBinding& binding = bindings[index];
        if (binding.isEnabled && HasModifiers(input, binding.key) && Take(input, binding.key.key)) {
            Push(DebuggerRequestKind::CategoryKey, index);
        }
    }
}

bool DebuggerInput::Take(const input::InputState& input, input::Key key) noexcept {
    return input.WasPressed(key) && !taken_.Contains(key) && taken_.TryPushBack(key).IsOk();
}

void DebuggerInput::Push(DebuggerRequestKind kind, usize index) noexcept {
    // 메모리가 모자라면 그 누름을 버린다. 다시 누르면 된다.
    (void)requests_.TryPushBack(DebuggerRequest{kind, index});
}

} // namespace rocks::detail
