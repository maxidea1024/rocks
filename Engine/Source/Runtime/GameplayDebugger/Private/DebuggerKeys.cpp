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
    const usize named = math::Min(settings->categoryKeys.Size(), DebuggerSlotsPerRow);
    for (usize index = 0; index < named; ++index) {
        keys.slots[index] =
            ParseDebuggerKey(settings->categoryKeys[index].View(), keys.slots[index]);
    }

    return keys;
}

bool DebuggerKeys::Contains(input::Key key) const noexcept {
    bool found = key == activation || key == nextRow || key == previousRow;
    for (const input::Key slot : slots) {
        found = found || key == slot;
    }

    return found;
}

} // namespace rocks::detail
