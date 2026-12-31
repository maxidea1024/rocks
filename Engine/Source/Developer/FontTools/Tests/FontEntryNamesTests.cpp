#include "../Private/FontEntryNames.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace font_entry_names_tests_file {

// 하위 face마다 만드는 entry 이름의 시험이다(Docs/Design/Font 14.4절).

namespace {

struct FaceRow {
    StringView family;
    StringView style;
};

template <usize Count>
bool NamesAre(const FaceRow (&rows)[Count], const StringView (&expected)[Count]) noexcept {
    SystemAllocator allocator;
    Array<text::FontFaceInfo> faces(allocator);
    for (const FaceRow& row : rows) {
        auto face = faces.TryEmplaceBack(allocator);
        if (!face || !face.Value()->family.TryAssign(row.family) ||
            !face.Value()->style.TryAssign(row.style)) {
            return false;
        }
    }

    Array<String> names(allocator);
    if (!MakeFontEntryNames(faces.View(), names) || names.Size() != Count) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        if (names[index].View() != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(FontEntryNames_Rules) {
    CHECK(NamesAre({{"Sans", "Regular"}, {"Sans", "Bold"}}, {"Regular", "Bold"}));
    // 하나라도 겹치면 모두 family를 붙인다. Name처럼 대소문자를 보지 않는다.
    CHECK(NamesAre({{"Sans", "Regular"}, {"Serif", "regular"}, {"Serif", "Bold"}},
                   {"Sans Regular", "Serif regular", "Serif Bold"}));
    // 그래도 겹치면 뒤의 것에 번호를 붙이고, 이미 있는 번호는 건너뛴다.
    CHECK(NamesAre({{"Sans", "Bold"}, {"Sans", "Bold 2"}, {"Sans", "Bold"}, {"Sans", "Bold"}},
                   {"Sans Bold", "Sans Bold 2", "Sans Bold 3", "Sans Bold 4"}));
    // 번호를 받은 이름이 뒤의 이름과 겹치면 뒤의 것이 번호를 받는다.
    CHECK(NamesAre({{"Sans", "Bold"}, {"Sans", "Bold"}, {"Sans", "Bold 2"}},
                   {"Sans Bold", "Sans Bold 2", "Sans Bold 2 2"}));
}

TEST(FontEntryNames_EmptyNames) {
    CHECK(NamesAre({{"", ""}}, {"Default"}));
    // "None"은 없는 이름이다.
    CHECK(NamesAre({{"Sans", "None"}, {"Sans", "Bold"}}, {"Default", "Bold"}));
    CHECK(NamesAre({{"", ""}, {"", ""}}, {"Default", "Default 2"}));
    CHECK(NamesAre({{"Sans", ""}, {"", ""}, {"", "Bold"}}, {"Sans", "Default", "Bold"}));
}

TEST(FontEntryNames_AllocationFailures) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    Array<text::FontFaceInfo> faces(backing);
    for (usize index = 0; index < 3; ++index) {
        auto face = faces.TryEmplaceBack(backing);
        REQUIRE(face &&
                face.Value()->family.TryAssign("A family name longer than a small string") &&
                face.Value()->style.TryAssign("A style name longer than a small string"));
    }

    uint64 attempt = 1;
    for (;; ++attempt) {
        Array<String> names(allocator);
        allocator.FailOnAttempt(attempt);
        auto named = MakeFontEntryNames(faces.View(), names);
        allocator.DisableFailure();
        if (named) {
            break;
        }

        CHECK(named.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(attempt > 1);
}

} // namespace font_entry_names_tests_file
