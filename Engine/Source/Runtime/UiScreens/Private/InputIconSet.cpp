#include <UiScreens/InputIconSet.h>

namespace rocks::ui {

namespace {

// UE FCommonInputKeySetBrushConfiguration이 쓰이는 최소 원소 수다(CommonInputBaseTypes.cpp 52행).
constexpr usize MinKeySetSize = 2;

// name이 key인지다(읽지 못하는 이름은 어느 key와도 맞지 않는다).
bool InputIconNameIs(const String& name, input::InputKey key) noexcept {
    auto parsed = input::ParseInputKey(name.View());
    return parsed && parsed.Value() == key;
}

bool InputIconHasImage(const InputIconBrush& brush) noexcept {
    return !brush.image.Handle().IsNull();
}

Result<void> InputIconReport(Array<InputIconDiagnostic>& out, InputIconDiagnosticKind kind,
                             bool keySet, usize index, usize keyIndex) noexcept {
    InputIconDiagnostic diagnostic;
    diagnostic.kind = kind;
    diagnostic.keySet = keySet;
    diagnostic.index = static_cast<uint32>(index);
    diagnostic.keyIndex = static_cast<uint32>(keyIndex);
    return out.TryPushBack(diagnostic);
}

} // namespace

const InputIconBrush* InputIconSet::FindIcon(Span<const input::InputKey> keys) const noexcept {
    if (keys.IsEmpty()) {
        return nullptr;
    }

    if (keys.Size() == 1) {
        for (usize index = 0; index < keyIcons.Size(); ++index) {
            const InputKeyIcon& entry = keyIcons[index];
            if (InputIconNameIs(entry.key, keys[0])) {
                // UE는 그림 없는 항목을 저장 때 지운다 — 남아 있으면 맞지 않는 것으로 본다.
                return InputIconHasImage(entry.icon) ? &entry.icon : nullptr;
            }
        }

        return nullptr;
    }

    for (usize index = 0; index < keySetIcons.Size(); ++index) {
        const InputKeySetIcon& entry = keySetIcons[index];
        if (entry.keys.Size() < MinKeySetSize || entry.keys.Size() != keys.Size() ||
            !InputIconHasImage(entry.icon)) {
            continue;
        }

        bool containsAll = true;
        for (const input::InputKey& key : keys) {
            bool found = false;
            for (const String& name : entry.keys) {
                if (InputIconNameIs(name, key)) {
                    found = true;
                    break;
                }
            }

            if (!found) {
                containsAll = false;
                break;
            }
        }

        if (containsAll) {
            return &entry.icon;
        }
    }

    return nullptr;
}

Result<void> InputIconSet::Diagnose(Array<InputIconDiagnostic>& out) const noexcept {
    if (device != ScreenInputDevice::Gamepad && !gamepadName.IsEmpty()) {
        if (auto reported =
                InputIconReport(out, InputIconDiagnosticKind::GamepadNameOnNonGamepad, false, 0, 0);
            !reported) {
            return reported;
        }
    }

    for (usize index = 0; index < keyIcons.Size(); ++index) {
        const InputKeyIcon& entry = keyIcons[index];
        if (!InputIconHasImage(entry.icon)) {
            if (auto reported =
                    InputIconReport(out, InputIconDiagnosticKind::MissingImage, false, index, 0);
                !reported) {
                return reported;
            }
        }

        auto parsed = input::ParseInputKey(entry.key.View());
        if (!parsed) {
            if (auto reported =
                    InputIconReport(out, InputIconDiagnosticKind::UnknownKey, false, index, 0);
                !reported) {
                return reported;
            }

            continue;
        }

        // 앞 항목에 같은 key가 있으면 이 항목은 쓰이지 않는다(조회는 첫 항목이다).
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (InputIconNameIs(keyIcons[earlier].key, parsed.Value())) {
                if (auto reported = InputIconReport(out, InputIconDiagnosticKind::DuplicateKey,
                                                    false, index, 0);
                    !reported) {
                    return reported;
                }

                break;
            }
        }
    }

    for (usize index = 0; index < keySetIcons.Size(); ++index) {
        const InputKeySetIcon& entry = keySetIcons[index];
        if (!InputIconHasImage(entry.icon)) {
            if (auto reported =
                    InputIconReport(out, InputIconDiagnosticKind::MissingImage, true, index, 0);
                !reported) {
                return reported;
            }
        }

        if (entry.keys.Size() < MinKeySetSize) {
            if (auto reported =
                    InputIconReport(out, InputIconDiagnosticKind::ShortKeySet, true, index, 0);
                !reported) {
                return reported;
            }
        }

        for (usize keyIndex = 0; keyIndex < entry.keys.Size(); ++keyIndex) {
            auto parsed = input::ParseInputKey(entry.keys[keyIndex].View());
            if (!parsed) {
                if (auto reported = InputIconReport(out, InputIconDiagnosticKind::UnknownKey, true,
                                                    index, keyIndex);
                    !reported) {
                    return reported;
                }

                continue;
            }

            // 묶음 안에 같은 key가 두 번이면 개수 비교가 어긋나 그 묶음은 맞지 않을 수 있다.
            for (usize earlier = 0; earlier < keyIndex; ++earlier) {
                if (InputIconNameIs(entry.keys[earlier], parsed.Value())) {
                    if (auto reported = InputIconReport(out, InputIconDiagnosticKind::DuplicateKey,
                                                        true, index, keyIndex);
                        !reported) {
                        return reported;
                    }

                    break;
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
