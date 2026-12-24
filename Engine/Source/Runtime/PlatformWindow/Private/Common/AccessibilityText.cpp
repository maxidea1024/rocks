#include <PlatformWindow/Accessibility/AccessibilityText.h>

#include <Core/Math/MathUtility.h>

namespace rocks::platform {

namespace {

// 0에서 시작해 늘기만 하고 last를 넘지 않는지다. 비어 있으면 거짓이다.
template <class Item, class BeginOf>
bool IsAscending(const Array<Item>& items, usize last, BeginOf&& beginOf) noexcept {
    if (items.IsEmpty() || beginOf(items[0]) != 0) {
        return false;
    }

    for (usize i = 1; i < items.Size(); ++i) {
        if (beginOf(items[i]) <= beginOf(items[i - 1])) {
            return false;
        }
    }

    return beginOf(items[items.Size() - 1]) <= last;
}

} // namespace

AccessibilityText::AccessibilityText(Allocator& allocator) noexcept
    : text(allocator), characters(allocator), words(allocator), lines(allocator) {
}

bool AccessibilityText::IsValid() const noexcept {
    const usize length = text.Size();
    if (anchor > length || caret > length) {
        return false;
    }

    const auto characterBegin = [](const AccessibilityTextCharacter& item) noexcept {
        return item.begin;
    };
    const auto lineBegin = [](const AccessibilityTextLine& item) noexcept { return item.begin; };
    const auto wordBegin = [](uint32 item) noexcept { return item; };
    const bool charactersFit =
        length == 0 ? characters.IsEmpty() : IsAscending(characters, length - 1, characterBegin);
    if (!charactersFit || !IsAscending(words, length, wordBegin) ||
        !IsAscending(lines, length, lineBegin)) {
        return false;
    }

    for (const AccessibilityTextCharacter& item : characters) {
        if (!math::IsFinite(item.left) || !math::IsFinite(item.right) || item.left > item.right) {
            return false;
        }
    }

    for (const AccessibilityTextLine& item : lines) {
        if (!math::IsFinite(item.top) || !math::IsFinite(item.bottom) || item.top > item.bottom) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::platform
