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

// 두 묶음이 같은 key 집합인지다(개수가 같고 a의 key를 b가 모두 담음 — 조회 규칙과 같다). 읽지
// 못하는 이름이 있으면 같지 않다.
bool InputIconSameKeys(const Array<String>& a, const Array<String>& b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (const String& name : a) {
        auto parsed = input::ParseInputKey(name.View());
        if (!parsed) {
            return false;
        }

        bool found = false;
        for (const String& other : b) {
            if (InputIconNameIs(other, parsed.Value())) {
                found = true;
                break;
            }
        }

        if (!found) {
            return false;
        }
    }

    return true;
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
            // UE는 그림 없는 항목을 저장 때 지운다 — 남아 있으면 건너뛰어 같은 key의 뒤 항목을
            // 쓴다.
            const InputKeyIcon& entry = keyIcons[index];
            if (InputIconHasImage(entry.icon) && InputIconNameIs(entry.key, keys[0])) {
                return &entry.icon;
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

        // 그림 있는 앞 항목에 같은 key가 있으면 이 항목은 쓰이지 않는다(조회는 그림 있는 첫
        // 항목이다). 그림 없는 항목은 조회가 건너뛰므로 MissingImage만 알린다.
        if (!InputIconHasImage(entry.icon)) {
            continue;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (InputIconHasImage(keyIcons[earlier].icon) &&
                InputIconNameIs(keyIcons[earlier].key, parsed.Value())) {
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

        // 그림 있는 앞 묶음이 같은 key를 모두 담으면(순서 무관) 이 묶음은 쓰이지 않는다.
        if (!InputIconHasImage(entry.icon) || entry.keys.Size() < MinKeySetSize) {
            continue;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            const InputKeySetIcon& before = keySetIcons[earlier];
            if (InputIconHasImage(before.icon) && InputIconSameKeys(before.keys, entry.keys)) {
                if (auto reported = InputIconReport(out, InputIconDiagnosticKind::DuplicateKeySet,
                                                    true, index, 0);
                    !reported) {
                    return reported;
                }

                break;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
