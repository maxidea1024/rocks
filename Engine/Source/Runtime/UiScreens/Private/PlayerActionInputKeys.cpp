#include <UiScreens/PlayerActionInputKeys.h>
#include <UiScreens/ScreenActionMetadata.generated.h>
#include <UiScreens/ScreenActionMetadata.h>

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

Result<bool> PlayerActionInputKeys::InfoFor(const Guid& action,
                                            ScreenActionInfo& out) const noexcept {
    const input::InputActionSettings* settings = input_.ActionSettings(action);
    if (settings == nullptr) {
        return Result<bool>::Success(false);
    }

    ScreenActionInfo info(out.keys.GetAllocator());
    if (auto keys = KeysFor(action, info.keys); !keys) {
        return Result<bool>::Failure(keys.Error());
    }

    ReadScreenActionInfo(*settings, info);
    out = Move(info);
    return Result<bool>::Success(true);
}

bool PlayerActionInputKeys::IsGenericAction(const Guid& action) const noexcept {
    const input::InputActionSettings* settings = input_.ActionSettings(action);
    return settings == nullptr || ScreenActionMetadataOf(*settings).isGenericInputAction;
}

} // namespace rocks::ui
