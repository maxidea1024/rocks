#include "GameConsoleKeys.h"

#include "GameConsoleLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <InputActions/InputKey.h>

namespace rocks::detail {

namespace {

constexpr input::Key DefaultKey = input::Key::F9;

} // namespace

GameConsoleKeys::GameConsoleKeys(Allocator& allocator) noexcept
    : allocator_(allocator), names_(allocator), keys_(allocator) {
}

bool GameConsoleKeys::IsSame(const Array<String>& names) const noexcept {
    if (!read_ || names.Size() != names_.Size()) {
        return false;
    }

    for (usize index = 0; index < names.Size(); ++index) {
        if (names[index].View() != names_[index].View()) {
            return false;
        }
    }

    return true;
}

Result<void> GameConsoleKeys::Read(const Array<String>& names) noexcept {
    if (IsSame(names)) {
        return Result<void>::Success();
    }

    Array<String> copies(allocator_);
    Array<input::Key> keys(allocator_);
    for (const String& name : names) {
        auto copy = name.TryClone(allocator_);
        auto kept =
            copy ? copies.TryPushBack(Move(copy.Value())) : Result<void>::Failure(copy.Error());
        const auto key = input::ParseInputKey(name.View());
        if (kept && key && key.Value().kind == input::InputKeyKind::Keyboard) {
            kept = keys.TryPushBack(static_cast<input::Key>(key.Value().code));
        } else if (kept) {
            Log::Warning(LogGameConsole, "GameConsole: \"{Key}\" is not a keyboard key",
                         name.View());
        }

        if (!kept) {
            return kept;
        }
    }

    if (names.IsEmpty()) {
        if (auto added = keys.TryPushBack(DefaultKey); !added) {
            return added;
        }
    }

    names_ = Move(copies);
    keys_ = Move(keys);
    read_ = true;
    return Result<void>::Success();
}

bool GameConsoleKeys::Contains(input::Key key) const noexcept {
    for (const input::Key known : keys_) {
        if (known == key) {
            return key != input::Key::None;
        }
    }

    return false;
}

} // namespace rocks::detail
