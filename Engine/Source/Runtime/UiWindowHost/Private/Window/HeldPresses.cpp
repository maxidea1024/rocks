#include <UiWindowHost/Window/HeldPresses.h>

namespace rocks::ui {

void HeldPresses::Add(const input::InputEvent& event) noexcept {
    if (event.type == input::InputEventType::MouseDown) {
        buttons_ |= 1u << static_cast<uint32>(event.mouseButton);
    } else if (event.type == input::InputEventType::TouchBegan) {
        touches_ |= 1u << event.touchIndex;
    } else if (event.type == input::InputEventType::KeyDown) {
        const uint32 key = static_cast<uint32>(event.key);
        keys_[key / KeyWordBits] |= uint64(1) << (key % KeyWordBits);
    }
}

bool HeldPresses::Take(const input::InputEvent& event) noexcept {
    const auto take = [](auto& bits, auto bit) noexcept {
        const bool known = (bits & bit) != 0;
        bits &= ~bit;
        return known;
    };
    switch (event.type) {
    case input::InputEventType::MouseDown:
    case input::InputEventType::MouseUp:
        return take(buttons_, 1u << static_cast<uint32>(event.mouseButton)) &&
               event.type == input::InputEventType::MouseUp;
    case input::InputEventType::TouchBegan:
    case input::InputEventType::TouchEnded:
        return take(touches_, 1u << event.touchIndex) &&
               event.type == input::InputEventType::TouchEnded;
    case input::InputEventType::KeyUp: {
        const uint32 key = static_cast<uint32>(event.key);
        return take(keys_[key / KeyWordBits], uint64(1) << (key % KeyWordBits));
    }
    case input::InputEventType::KeyDown: {
        // 정지 중에 누른 키의 자동 반복은 그 누름에 딸린 것이다.
        const uint32 key = static_cast<uint32>(event.key);
        const uint64 bit = uint64(1) << (key % KeyWordBits);
        if (event.repeat) {
            return (keys_[key / KeyWordBits] & bit) != 0;
        }

        static_cast<void>(take(keys_[key / KeyWordBits], bit));
        return false;
    }
    case input::InputEventType::FocusLost:
        *this = HeldPresses();
        return false;
    default:
        return false;
    }
}

bool HeldPresses::IsEmpty() const noexcept {
    uint64 keys = 0;
    for (const uint64 word : keys_) {
        keys |= word;
    }

    return buttons_ == 0 && touches_ == 0 && keys == 0;
}

} // namespace rocks::ui
