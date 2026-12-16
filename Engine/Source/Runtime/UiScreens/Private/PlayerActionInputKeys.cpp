#include <UiScreens/PlayerActionInputKeys.h>

namespace rocks::ui {

namespace {

bool PlayerActionKeysContain(const Array<input::InputKey>& keys, usize from,
                             const input::InputKey& key) noexcept {
    for (usize index = from; index < keys.Size(); ++index) {
        if (keys[index] == key) {
            return true;
        }
    }

    return false;
}

} // namespace

PlayerActionInputKeys::PlayerActionInputKeys(const input::PlayerActionInput& input) noexcept
    : input_(input) {
}

Result<void> PlayerActionInputKeys::KeysFor(const Guid& action,
                                            Array<input::InputKey>& keys) const noexcept {
    const usize from = keys.Size();
    for (usize index = 0; index < input_.BindingCount(); ++index) {
        const input::InputBindingView binding = input_.Binding(index);
        if (binding.action != action || !binding.key.IsValid() ||
            PlayerActionKeysContain(keys, from, binding.key)) {
            continue;
        }

        if (auto pushed = keys.TryPushBack(binding.key); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
