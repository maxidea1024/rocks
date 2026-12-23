#include "../Private/Common/AccessibilityTextView.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <PlatformWindow/Accessibility/AccessibilityText.h>
#include <TestSupport/Test.h>

// 판독기가 글을 읽고 움직이는 계산이다(Docs/Design/UiToolkit 53.14.6절). 화면 없이 값만으로 본다.
namespace rocks::platform::accessibility_text_view_tests {

using enum AccessibilityTextUnit;

constexpr float CharacterWidth = 10.0f;
constexpr float LineHeight = 20.0f;

// 글자마다 폭이 같은 글이다. lineStarts는 화면 줄의 시작이고, 줄바꿈 글자는 폭이 없다.
void Fill(AccessibilityText& target, const char16_t* text, std::initializer_list<uint32> lineStarts,
          std::initializer_list<uint32> words) noexcept {
    for (const uint32 start : lineStarts) {
        const float top = static_cast<float>(target.lines.Size()) * LineHeight;
        CHECK(target.lines.TryPushBack({.begin = start, .top = top, .bottom = top + LineHeight}));
    }

    for (const uint32 word : words) {
        CHECK(target.words.TryPushBack(word));
    }

    usize line = 0;
    float x = 0;
    for (uint32 i = 0; text[i] != u'\0'; ++i) {
        if (line + 1 < target.lines.Size() && target.lines[line + 1].begin == i) {
            ++line;
            x = 0;
        }

        const float width = text[i] == u'\n' ? 0.0f : CharacterWidth;
        CHECK(target.text.TryPushBack(text[i]));
        CHECK(target.characters.TryPushBack({.begin = i, .left = x, .right = x + width}));
        x += width;
    }
}

// "ab "와 "cd"가 자동으로 나뉜 줄이고, 줄바꿈으로 끝나 빈 줄이 남는 글이다.
struct WrappedText {
    SystemAllocator allocator;
    AccessibilityText source{allocator};
    AccessibilityTextView view{};

    WrappedText() noexcept {
        Fill(source, u"ab cd\ne\n", {0, 3, 6, 8}, {0, 3, 5, 6, 7, 8});
        CHECK(source.IsValid());
        view = AccessibilityTextView::Of(source);
    }
};

TEST(PlatformWindow_AccessibilityTextExpandsToUnits) {
    const WrappedText text;
    const AccessibilityTextView& view = text.view;
    CHECK((view.Expand(Character, 4) == AccessibilityTextRange{4, 5}));
    // 단어는 뒤의 공백까지이고 줄바꿈은 따로다.
    CHECK((view.Expand(Word, 1) == AccessibilityTextRange{0, 3}));
    CHECK((view.Expand(Word, 4) == AccessibilityTextRange{3, 5}));
    CHECK((view.Expand(Word, 5) == AccessibilityTextRange{5, 6}));
    // 화면 줄과 문단은 다르다.
    CHECK((view.Expand(Line, 1) == AccessibilityTextRange{0, 3}));
    CHECK((view.Expand(Line, 5) == AccessibilityTextRange{3, 6}));
    CHECK((view.Expand(Paragraph, 4) == AccessibilityTextRange{0, 6}));
    CHECK((view.Expand(Paragraph, 6) == AccessibilityTextRange{6, 8}));
    CHECK((view.Expand(Document, 4) == AccessibilityTextRange{0, 8}));
    // 줄바꿈으로 끝난 글의 끝은 빈 줄이다.
    for (const AccessibilityTextUnit unit : {Character, Word, Line, Paragraph}) {
        CHECK((view.Expand(unit, 8) == AccessibilityTextRange{8, 8}));
    }

    SystemAllocator allocator;
    AccessibilityText plain(allocator);
    Fill(plain, u"ab cd", {0}, {0, 3});
    const AccessibilityTextView single = AccessibilityTextView::Of(plain);
    // 끝에서는 글자만 비어 있고 단어와 줄은 마지막 것이다.
    CHECK((single.Expand(Character, 5) == AccessibilityTextRange{5, 5}));
    CHECK((single.Expand(Word, 5) == AccessibilityTextRange{3, 5}));
    CHECK((single.Expand(Line, 5) == AccessibilityTextRange{0, 5}));
    AccessibilityText nothing(allocator);
    Fill(nothing, u"", {0}, {0});
    CHECK(nothing.IsValid());
    CHECK((AccessibilityTextView::Of(nothing).Expand(Line, 0) == AccessibilityTextRange{0, 0}));
}

TEST(PlatformWindow_AccessibilityTextMovesByUnits) {
    const WrappedText text;
    const AccessibilityTextView& view = text.view;
    int32 moved = 0;
    CHECK(view.MoveOffset(Word, 0, 2, moved) == 5 && moved == 2);
    CHECK(view.MoveOffset(Word, 4, -1, moved) == 3 && moved == -1);
    CHECK(view.MoveOffset(Character, 7, 5, moved) == 8 && moved == 1);
    CHECK(view.MoveOffset(Character, 8, 1, moved) == 8 && moved == 0);
    CHECK(view.MoveOffset(Paragraph, 0, 1, moved) == 6 && moved == 1);
    CHECK(view.MoveOffset(Document, 3, 1, moved) == 8 && moved == 1);
    CHECK(view.MoveOffset(Line, 8, -NumericLimits<int32>::Max(), moved) == 0 && moved == -3);
    // 비어 있지 않은 범위는 옮긴 자리의 단위 전체가 된다.
    CHECK((view.MoveRange(Word, {0, 3}, 1, moved) == AccessibilityTextRange{3, 5}) && moved == 1);
    CHECK((view.MoveRange(Word, {1, 2}, 100, moved) == AccessibilityTextRange{8, 8}) && moved == 5);
    CHECK((view.MoveRange(Line, {6, 8}, -1, moved) == AccessibilityTextRange{3, 6}) && moved == -1);
    // 옮기지 못하면 그대로다.
    CHECK((view.MoveRange(Character, {7, 8}, 1, moved) == AccessibilityTextRange{7, 8}) &&
          moved == 0);
    CHECK((view.MoveRange(Word, {1, 2}, 0, moved) == AccessibilityTextRange{1, 2}) && moved == 0);
    // 빈 범위는 비어 있는 채로 글의 끝까지 간다.
    CHECK((view.MoveRange(Line, {8, 8}, -1, moved) == AccessibilityTextRange{6, 6}) && moved == -1);
    CHECK((view.MoveRange(Character, {7, 7}, 1, moved) == AccessibilityTextRange{8, 8}) &&
          moved == 1);
}

TEST(PlatformWindow_AccessibilityTextMapsPlaces) {
    const WrappedText text;
    const AccessibilityTextView& view = text.view;
    CHECK((*view.LineBox(0, {1, 5}) == Box2<float>{{10, 0}, {30, 20}}));
    CHECK((*view.LineBox(1, {1, 4}) == Box2<float>{{0, 20}, {10, 40}}));
    CHECK(!view.LineBox(2, {0, 6}) && !view.LineBox(0, {2, 2}) && !view.LineBox(3, {0, 8}));
    CHECK(view.OffsetAt({12, 5}) == 1);
    // 두 글자의 경계는 오른쪽 글자다.
    CHECK(view.OffsetAt({10, 5}) == 1);
    // 줄의 오른쪽 빈 곳은 그 줄의 끝이고, 글 아래는 마지막 줄이다.
    CHECK(view.OffsetAt({500, 5}) == 2 && view.OffsetAt({500, 25}) == 5);
    CHECK(view.OffsetAt({-50, 45}) == 6 && view.OffsetAt({5, 500}) == 8);
    // 줄바꿈 뒤의 빈 줄은 앞 줄의 글자가 아니라 그 줄의 처음이다.
    CHECK(view.OffsetAt({5, 65}) == 8);
    SystemAllocator allocator;
    AccessibilityText plain(allocator);
    Fill(plain, u"ab", {0}, {0});
    CHECK(AccessibilityTextView::Of(plain).OffsetAt({500, 5}) == 2);
}

// 스크롤해 첫 줄이 달라진 글과도 문서 자리로 비교한다.
TEST(PlatformWindow_AccessibilityTextComparesAcrossScrolls) {
    SystemAllocator allocator;
    AccessibilityText above(allocator);
    AccessibilityText below(allocator);
    Fill(above, u"x\nyy", {0, 2}, {0, 1, 2});
    Fill(below, u"yy\nz", {0, 3}, {0, 2, 3});
    above.firstLine = 4;
    below.firstLine = 5;
    const AccessibilityTextView first = AccessibilityTextView::Of(above);
    const AccessibilityTextView second = AccessibilityTextView::Of(below);
    CHECK(CompareTextOffsets(first, 2, second, 0) == 0);
    CHECK(CompareTextOffsets(first, 4, second, 2) == 0);
    CHECK(CompareTextOffsets(first, 1, second, 0) < 0);
    CHECK(CompareTextOffsets(second, 3, first, 4) > 0);
    CHECK(CompareTextOffsets(first, 1, first, 3) < 0);
    // 옮긴 위치는 원래 위치와 같게 비교된다. 담지 않은 줄은 처음이나 끝이다.
    CHECK(ConvertTextOffset(first, 3, second) == 1 && ConvertTextOffset(second, 2, first) == 4);
    CHECK(CompareTextOffsets(second, ConvertTextOffset(first, 3, second), first, 3) == 0);
    CHECK(ConvertTextOffset(first, 1, second) == 0 && ConvertTextOffset(second, 3, first) == 4);
    CHECK(ConvertTextOffset(first, 3, first) == 3);
}

TEST(PlatformWindow_AccessibilityTextRejectsBrokenPlaces) {
    SystemAllocator allocator;
    auto accepts = [&](auto&& breakIt) noexcept {
        AccessibilityText text(allocator);
        Fill(text, u"ab\nc", {0, 3}, {0, 2, 3});
        CHECK(text.IsValid());
        breakIt(text);
        return text.IsValid();
    };
    CHECK(!accepts([](AccessibilityText& text) noexcept { text.caret = 5; }));
    CHECK(!accepts([](AccessibilityText& text) noexcept { text.words.Clear(); }));
    CHECK(!accepts([](AccessibilityText& text) noexcept { text.words[1] = 0; }));
    CHECK(!accepts([](AccessibilityText& text) noexcept { text.lines[0].begin = 1; }));
    CHECK(!accepts([](AccessibilityText& text) noexcept { text.lines[1].begin = 5; }));
    CHECK(!accepts([](AccessibilityText& text) noexcept { text.lines[1].bottom = 0; }));
    CHECK(!accepts([](AccessibilityText& text) noexcept { text.characters.Clear(); }));
    CHECK(!accepts([](AccessibilityText& text) noexcept { text.characters[3].begin = 4; }));
    CHECK(!accepts([](AccessibilityText& text) noexcept {
        text.characters[0].right = NumericLimits<float>::Max() * 2.0f;
    }));
}

} // namespace rocks::platform::accessibility_text_view_tests
