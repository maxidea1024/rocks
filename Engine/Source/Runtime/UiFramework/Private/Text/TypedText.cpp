#include <UiFramework/Text/TypedText.h>

namespace rocks::ui {

namespace {

constexpr uint32 FirstPrintableCodePoint = 0x20;
constexpr uint32 DeleteCodePoint = 0x7F;

// key가 [first, last] 안인지다(Key 값 순서 — InputTypes.h 열거 순서가 이어진 구간만 쓴다).
bool KeyInRange(input::Key key, input::Key first, input::Key last) noexcept {
    return static_cast<uint8>(key) >= static_cast<uint8>(first) &&
           static_cast<uint8>(key) <= static_cast<uint8>(last);
}

} // namespace

bool KeyTypesText(input::Key key) noexcept {
    using input::Key;
    return KeyInRange(key, Key::A, Key::Z) || KeyInRange(key, Key::Digit0, Key::Digit9) ||
           key == Key::Space || KeyInRange(key, Key::Minus, Key::Grave) ||
           KeyInRange(key, Key::Numpad0, Key::NumpadDecimal);
}

bool IsTypedCodePoint(uint32 codePoint) noexcept {
    return codePoint >= FirstPrintableCodePoint && codePoint != DeleteCodePoint;
}

} // namespace rocks::ui
