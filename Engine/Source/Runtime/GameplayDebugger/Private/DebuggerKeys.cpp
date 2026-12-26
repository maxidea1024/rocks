#include "DebuggerKeys.h"

#include <Core/Math/MathUtility.h>
#include <GameplayDebugger/GameplayDebuggerSettings.h>
#include <InputActions/InputKey.h>

namespace rocks::detail {

input::Key ParseDebuggerKey(StringView name, input::Key fallback) noexcept {
    if (name.IsEmpty()) {
        return fallback;
    }

    const auto key = input::ParseInputKey(name);
    return key && key.Value().kind == input::InputKeyKind::Keyboard
               ? static_cast<input::Key>(key.Value().code)
               : input::Key::None;
}

DebuggerKeys DebuggerKeys::From(const GameplayDebuggerSettings* settings) noexcept {
    DebuggerKeys keys;
    if (settings == nullptr) {
        return keys;
    }

    keys.activation = ParseDebuggerKey(settings->activationKey.View(), keys.activation);
    keys.nextRow = ParseDebuggerKey(settings->nextRowKey.View(), keys.nextRow);
    keys.previousRow = ParseDebuggerKey(settings->previousRowKey.View(), keys.previousRow);
    keys.camera = ParseDebuggerKey(settings->cameraKey.View(), keys.camera);
    keys.gameUi = ParseDebuggerKey(settings->gameUiKey.View(), keys.gameUi);
    const usize named = math::Min(settings->categoryKeys.Size(), DebuggerSlotsPerRow);
    for (usize index = 0; index < named; ++index) {
        keys.slots[index] =
            ParseDebuggerKey(settings->categoryKeys[index].View(), keys.slots[index]);
    }

    return keys;
}

bool DebuggerKeys::Contains(input::Key key) const noexcept {
    bool found =
        key == activation || key == nextRow || key == previousRow || key == camera || key == gameUi;
    for (const input::Key slot : slots) {
        found = found || key == slot;
    }

    return found;
}

input::Key DebuggerKeys::FindRepeated() const noexcept {
    constexpr usize Count = DebuggerSlotsPerRow + 5;
    input::Key all[Count] = {activation, nextRow, previousRow, camera, gameUi};
    for (usize slot = 0; slot < DebuggerSlotsPerRow; ++slot) {
        all[Count - DebuggerSlotsPerRow + slot] = slots[slot];
    }

    for (usize index = 1; index < Count; ++index) {
        for (usize before = 0; before < index; ++before) {
            if (all[index] == all[before] && all[index] != input::Key::None) {
                return all[index];
            }
        }
    }

    return input::Key::None;
}

} // namespace rocks::detail
