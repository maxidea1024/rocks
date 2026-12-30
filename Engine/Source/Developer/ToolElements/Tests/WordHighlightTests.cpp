#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Filtering/WordHighlight.h>

// 낱말 강조 구간 시험이다(Docs/Design/UiToolkit 35.4절): 대소문자, 되풀이, 여러 낱말, 빈 낱말, 끝에
// 닿은 구간, 할당 실패.
namespace rocks::ui {

namespace {

struct WordRangeCase {
    StringView text;
    StringView first;
    StringView second;
    usize count;
    TextByteRange ranges[3];
};

Array<String> HighlightTestWords(Allocator& allocator, StringView first,
                                 StringView second) noexcept {
    Array<String> words(allocator);
    for (const StringView word : {first, second}) {
        String copy(allocator);
        CHECK(copy.TryAssign(word) && words.TryPushBack(Move(copy)));
    }

    return words;
}

} // namespace

TEST(ToolElements_FindWordRangesFindsEveryMatch) {
    const WordRangeCase cases[] = {
        {"Left Shift", "shift", "", 1, {{5, 10}}},
        {"Left Shift", "LEFT", "ft", 3, {{0, 4}, {2, 4}, {8, 10}}},
        {"aaaa", "aa", "", 2, {{0, 2}, {2, 4}}},
        {"Space", "", "", 0, {}},
        {"Space", "spaces", "x", 0, {}},
        {"", "a", "b", 0, {}},
        {"\xEC\x99\xBC\xEC\xAA\xBD Shift", "\xEC\xAA\xBD", "", 1, {{3, 6}}},
    };
    SystemAllocator allocator;
    Array<TextByteRange> ranges(allocator);
    for (const WordRangeCase& expected : cases) {
        const Array<String> words = HighlightTestWords(allocator, expected.first, expected.second);
        REQUIRE(FindWordRanges(expected.text, words.View(), ranges));
        REQUIRE(ranges.Size() == expected.count);
        for (usize index = 0; index < expected.count; ++index) {
            CHECK(ranges[index].begin == expected.ranges[index].begin &&
                  ranges[index].end == expected.ranges[index].end);
        }
    }
}

TEST(ToolElements_FindWordRangesReportsAllocationFailure) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Array<TextByteRange> ranges(failing);
    const Array<String> words = HighlightTestWords(allocator, "a", "b");
    failing.FailFromAttempt(1);
    auto found = FindWordRanges("a b a b", words.View(), ranges);
    CHECK(!found && found.Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(FindWordRanges("a b a b", words.View(), ranges) && ranges.Size() == 4);
}

} // namespace rocks::ui
