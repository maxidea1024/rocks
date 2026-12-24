#include "AccessibilityTextView.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <PlatformWindow/Accessibility/AccessibilityText.h>

namespace rocks::platform {

namespace {

uint32 BeginOf(uint32 word) noexcept {
    return word;
}

uint32 BeginOf(const AccessibilityTextCharacter& character) noexcept {
    return character.begin;
}

uint32 BeginOf(const AccessibilityTextLine& line) noexcept {
    return line.begin;
}

// offset보다 뒤에서 시작하는 첫 항목의 번째다. 없으면 항목 수다.
template <class Item>
usize FirstAfter(Span<const Item> items, uint32 offset) noexcept {
    usize low = 0;
    usize high = items.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (BeginOf(items[middle]) <= offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

template <class Item>
uint32 FloorIn(Span<const Item> items, uint32 offset) noexcept {
    const usize after = FirstAfter(items, offset);
    return after == 0 ? 0 : BeginOf(items[after - 1]);
}

template <class Item>
Optional<uint32> NextIn(Span<const Item> items, uint32 offset) noexcept {
    const usize after = FirstAfter(items, offset);
    return after < items.Size() ? Optional<uint32>(BeginOf(items[after])) : Optional<uint32>{};
}

int32 Compare(uint64 left, uint64 right) noexcept {
    return left < right ? -1 : left > right ? 1 : 0;
}

} // namespace

AccessibilityTextView AccessibilityTextView::Of(const AccessibilityText& text) noexcept {
    AccessibilityTextView view;
    view.text = text.text.View();
    view.characters = text.characters.View();
    view.words = text.words.View();
    view.lines = text.lines.View();
    view.firstLine = text.firstLine;
    return view;
}

uint32 AccessibilityTextView::Length() const noexcept {
    return static_cast<uint32>(text.Size());
}

bool AccessibilityTextView::IsAfterBreak(uint32 offset) const noexcept {
    if (offset == 0) {
        return false;
    }

    const char16_t before = text[offset - 1];
    return before == u'\n' || (before == u'\r' && (offset == text.Size() || text[offset] != u'\n'));
}

uint32 AccessibilityTextView::StartOf(AccessibilityTextUnit unit, uint32 offset) const noexcept {
    switch (unit) {
    case AccessibilityTextUnit::Character:
        return offset >= Length() ? Length() : FloorIn(characters, offset);
    case AccessibilityTextUnit::Word:
        return FloorIn(words, offset);
    case AccessibilityTextUnit::Line:
        return FloorIn(lines, offset);
    case AccessibilityTextUnit::Paragraph: {
        uint32 start = offset;
        while (start > 0 && !IsAfterBreak(start)) {
            --start;
        }

        return start;
    }
    case AccessibilityTextUnit::Document:
        break;
    }

    return 0;
}

Optional<uint32> AccessibilityTextView::NextStart(AccessibilityTextUnit unit,
                                                  uint32 offset) const noexcept {
    switch (unit) {
    case AccessibilityTextUnit::Character:
        return NextIn(characters, offset);
    case AccessibilityTextUnit::Word:
        return NextIn(words, offset);
    case AccessibilityTextUnit::Line:
        return NextIn(lines, offset);
    case AccessibilityTextUnit::Paragraph:
        for (uint32 next = offset + 1; next <= Length(); ++next) {
            if (IsAfterBreak(next)) {
                return next;
            }
        }

        break;
    case AccessibilityTextUnit::Document:
        break;
    }

    return {};
}

Optional<uint32> AccessibilityTextView::PreviousStart(AccessibilityTextUnit unit,
                                                      uint32 offset) const noexcept {
    return offset == 0 ? Optional<uint32>{} : Optional<uint32>(StartOf(unit, offset - 1));
}

AccessibilityTextRange AccessibilityTextView::Expand(AccessibilityTextUnit unit,
                                                     uint32 offset) const noexcept {
    const uint32 begin = StartOf(unit, offset);
    const Optional<uint32> next = NextStart(unit, begin);
    return {begin, next ? *next : Length()};
}

uint32 AccessibilityTextView::MoveOffset(AccessibilityTextUnit unit, uint32 offset, int32 count,
                                         int32& moved) const noexcept {
    moved = 0;
    while (moved < count && offset < Length()) {
        const Optional<uint32> next = NextStart(unit, offset);
        offset = next ? *next : Length();
        ++moved;
    }

    while (moved > count && offset > 0) {
        offset = *PreviousStart(unit, offset);
        --moved;
    }

    return offset;
}

AccessibilityTextRange AccessibilityTextView::MoveRange(AccessibilityTextUnit unit,
                                                        AccessibilityTextRange range, int32 count,
                                                        int32& moved) const noexcept {
    if (range.begin == range.end) {
        const uint32 at = MoveOffset(unit, range.begin, count, moved);
        return {at, at};
    }

    moved = 0;
    uint32 start = StartOf(unit, range.begin);
    while (moved < count) {
        // 마지막 단위 뒤에는 더 갈 단위가 없다(글의 끝은 단위가 아니다).
        const Optional<uint32> next = NextStart(unit, start);
        if (!next) {
            break;
        }

        start = *next;
        ++moved;
    }

    while (moved > count && start > 0) {
        start = *PreviousStart(unit, start);
        --moved;
    }

    return moved == 0 ? range : Expand(unit, start);
}

usize AccessibilityTextView::LineIndex(uint32 offset) const noexcept {
    const usize after = FirstAfter(lines, offset);
    return after == 0 ? 0 : after - 1;
}

uint32 AccessibilityTextView::LineEnd(usize line) const noexcept {
    return line + 1 < lines.Size() ? lines[line + 1].begin : Length();
}

Optional<Box2<float>> AccessibilityTextView::LineBox(usize line,
                                                     AccessibilityTextRange range) const noexcept {
    const uint32 begin = math::Max(range.begin, lines[line].begin);
    const uint32 end = math::Min(range.end, LineEnd(line));
    if (begin >= end) {
        return {};
    }

    float left = NumericLimits<float>::Max();
    float right = NumericLimits<float>::Lowest();
    const usize first = FirstAfter(characters, begin);
    for (usize i = first == 0 ? 0 : first - 1; i < characters.Size() && characters[i].begin < end;
         ++i) {
        left = math::Min(left, characters[i].left);
        right = math::Max(right, characters[i].right);
    }

    if (left > right) {
        return {};
    }

    return Box2<float>{{left, lines[line].top}, {right, lines[line].bottom}};
}

uint32 AccessibilityTextView::OffsetAt(Vec2 point) const noexcept {
    usize line = 0;
    while (line + 1 < lines.Size() && point.y >= lines[line].bottom) {
        ++line;
    }

    const uint32 begin = lines[line].begin;
    const uint32 end = LineEnd(line);
    const usize first = FirstAfter(characters, begin);
    uint32 nearest = begin;
    float nearestRight = NumericLimits<float>::Max();
    float distance = NumericLimits<float>::Max();
    for (usize i = first == 0 ? 0 : first - 1; i < characters.Size() && characters[i].begin < end;
         ++i) {
        const AccessibilityTextCharacter& item = characters[i];
        // 줄바꿈으로 끝난 글의 빈 줄에는 글자가 없다. 앞 줄의 글자는 이 줄의 것이 아니다.
        if (item.begin < begin) {
            continue;
        }

        const float away = math::Max(0.0f, math::Max(item.left - point.x, point.x - item.right));
        // 줄 끝의 오른쪽에서는 폭이 없는 줄바꿈 글자와 거리가 같다. 뒤의 것(줄의 끝)을 고른다. 글자
        // 사이의 경계는 오른쪽 글자다.
        if (away <= distance) {
            distance = away;
            nearest = item.begin;
            nearestRight = item.right;
        }
    }

    const bool pastText = line + 1 == lines.Size() && point.x >= nearestRight &&
                          Expand(AccessibilityTextUnit::Character, nearest).end == Length();
    return pastText ? Length() : nearest;
}

uint32 ConvertTextOffset(const AccessibilityTextView& from, uint32 offset,
                         const AccessibilityTextView& to) noexcept {
    if (from.firstLine == to.firstLine) {
        return math::Min(offset, to.Length());
    }

    const usize fromLine = from.LineIndex(offset);
    const uint64 documentLine = static_cast<uint64>(from.firstLine) + fromLine;
    if (documentLine < to.firstLine) {
        return 0;
    }

    const uint64 line = documentLine - to.firstLine;
    if (line >= to.lines.Size()) {
        return to.Length();
    }

    const usize place = static_cast<usize>(line);
    return math::Min(to.lines[place].begin + (offset - from.lines[fromLine].begin),
                     to.LineEnd(place));
}

int32 CompareTextOffsets(const AccessibilityTextView& left, uint32 leftOffset,
                         const AccessibilityTextView& right, uint32 rightOffset) noexcept {
    if (left.firstLine == right.firstLine) {
        return Compare(leftOffset, rightOffset);
    }

    const usize leftLine = left.LineIndex(leftOffset);
    const usize rightLine = right.LineIndex(rightOffset);
    const int32 lines = Compare(static_cast<uint64>(left.firstLine) + leftLine,
                                static_cast<uint64>(right.firstLine) + rightLine);
    return lines != 0 ? lines
                      : Compare(leftOffset - left.lines[leftLine].begin,
                                rightOffset - right.lines[rightLine].begin);
}

} // namespace rocks::platform
