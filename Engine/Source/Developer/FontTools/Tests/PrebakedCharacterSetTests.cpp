#include "../Private/Prebaked/PrebakedCharacterSet.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace prebaked_character_set_tests_file {

// 구울 문자를 고르는 규칙이다(Docs/Design/Font 16.4절).

namespace {

using namespace rocks::prebaked_font;

struct SelectionRig {
    SelectionRig() noexcept : options(allocator), files(allocator), selected(allocator) {
    }

    void AddFile(StringView text) noexcept {
        AssetImportSource file;
        file.role = "characters:file";
        file.path = "Characters.txt";
        file.bytes = {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()};
        CHECK(files.TryPushBack(file));
    }

    void AddRange(uint32 first, uint32 last) noexcept {
        CHECK(options.unicodeRanges.TryPushBack({first, last}));
    }

    ErrorCode Select() noexcept {
        auto done = SelectCharacters(options, files.View(), selected);
        return done ? ErrorCode::None : done.Error();
    }

    // 고른 것이 expected와 U+007F뿐인지다. 순서대로 적는다.
    bool SelectsOnly(std::initializer_list<uint32> expected) noexcept {
        if (Select() != ErrorCode::None) {
            return false;
        }

        usize at = 0;
        for (const uint32 codePoint : selected.codePoints) {
            if (codePoint == MissingCharacter) {
                continue;
            }

            if (at == expected.size() || expected.begin()[at] != codePoint) {
                return false;
            }

            ++at;
        }

        return at == expected.size() && selected.codePoints.Contains(MissingCharacter);
    }

    SystemAllocator allocator;
    PrebakedFontImportOptions options;
    Array<AssetImportSource> files;
    CharacterSet selected;
};

bool IsAscending(Span<const uint32> values) noexcept {
    for (usize index = 1; index < values.Size(); ++index) {
        if (values[index - 1] >= values[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PrebakedCharacterSet_DefaultRanges) {
    {
        SelectionRig rig;
        REQUIRE(rig.Select() == ErrorCode::None);
        CHECK(rig.selected.codePoints.Size() == 256 && rig.selected.codePoints[0] == 0 &&
              rig.selected.codePoints[255] == 0xFF && rig.selected.named.IsEmpty());
    }

    {
        SelectionRig rig;
        rig.options.characterSet = FontImportCharacterSet::Symbol;
        REQUIRE(rig.Select() == ErrorCode::None);
        CHECK(rig.selected.codePoints.Size() == 224 && rig.selected.codePoints[0] == 0x20);
    }

    // Windows-1252에 정의된 문자다. 0x80–0x9F의 C1 제어 문자는 없다.
    SelectionRig rig;
    rig.options.characterSet = FontImportCharacterSet::Ansi;
    REQUIRE(rig.Select() == ErrorCode::None);
    const Array<uint32>& chosen = rig.selected.codePoints;
    CHECK(chosen.Size() == 128 + 96 + 27 && IsAscending(chosen.View()));
    CHECK(chosen.Contains(0x20AC) && chosen.Contains(0x0178) && chosen.Contains(0x2122) &&
          chosen.Contains(0x7E) && chosen.Contains(0xA0));
    for (uint32 codePoint = 0x80; codePoint < 0xA0; ++codePoint) {
        CHECK(!chosen.Contains(codePoint));
    }
}

// characters를 주면 기본 구간을 넣지 않는다. 문자 파일이나 구간만 주면 includeAsciiRange를 따른다.
TEST(PrebakedCharacterSet_WhenTheDefaultRangeIsAdded) {
    {
        SelectionRig rig;
        REQUIRE(rig.options.characters.TryAssign("3120"));
        CHECK(rig.SelectsOnly({'0', '1', '2', '3'}) && rig.selected.named.Size() == 4);
    }

    {
        SelectionRig rig;
        rig.AddFile("\xEA\xB0\x80");
        REQUIRE(rig.Select() == ErrorCode::None);
        CHECK(rig.selected.codePoints.Size() == 257 && rig.selected.codePoints[256] == 0xAC00 &&
              rig.selected.named.Size() == 1);
        rig.options.includeAsciiRange = false;
        CHECK(rig.SelectsOnly({0xAC00}));
    }

    {
        SelectionRig rig;
        rig.AddRange(0x3041, 0x3043);
        REQUIRE(rig.Select() == ErrorCode::None);
        CHECK(rig.selected.codePoints.Size() == 259 && rig.selected.named.IsEmpty());
        rig.options.includeAsciiRange = false;
        CHECK(rig.SelectsOnly({0x3041, 0x3042, 0x3043}));
    }

    // 아무것도 고르지 않았으면 꺼도 기본 구간이다. 빈 파일은 고른 것이 아니다.
    SelectionRig rig;
    rig.options.includeAsciiRange = false;
    rig.AddFile("\xEF\xBB\xBF");
    REQUIRE(rig.Select() == ErrorCode::None);
    CHECK(rig.selected.codePoints.Size() == 256);
}

TEST(PrebakedCharacterSet_Union) {
    SelectionRig rig;
    REQUIRE(rig.options.characters.TryAssign("BA\xF0\x9F\x98\x80"));
    // BOM은 문자가 아니다. 가운데의 U+FEFF는 문자다.
    rig.AddFile("\xEF\xBB\xBF"
                "CB");
    rig.AddFile("D\xEF\xBB\xBF");
    rig.AddRange('D', 'F');
    rig.AddRange('E', 'G');
    CHECK(rig.SelectsOnly({'A', 'B', 'C', 'D', 'E', 'F', 'G', 0xFEFF, 0x1F600}));
    const uint32 named[] = {'A', 'B', 'C', 'D', 0xFEFF, 0x1F600};
    REQUIRE(rig.selected.named.Size() == 6);
    for (usize index = 0; index < 6; ++index) {
        CHECK(rig.selected.named[index] == named[index]);
    }

    // 다시 골라도 앞의 것이 남지 않는다.
    CHECK(rig.SelectsOnly({'A', 'B', 'C', 'D', 'E', 'F', 'G', 0xFEFF, 0x1F600}));
}

TEST(PrebakedCharacterSet_RangeEdges) {
    {
        SelectionRig rig;
        rig.options.includeAsciiRange = false;
        rig.AddRange(0x10FFFF, 0x10FFFF);
        rig.AddRange(0xD7FF, 0xE000);
        CHECK(rig.SelectsOnly({0xD7FF, 0xE000, 0x10FFFF}));
    }

    for (const FontCodePointRange& range : {
             FontCodePointRange{0x41, 0x40},
             FontCodePointRange{0x10FFFF, 0x110000},
             FontCodePointRange{0x110000, 0x110000},
             FontCodePointRange{0, 0xFFFFFFFF},
         }) {
        SelectionRig rig;
        rig.AddRange(range.first, range.last);
        CHECK(rig.Select() == ErrorCode::InvalidArgument);
    }
}

TEST(PrebakedCharacterSet_InvalidText) {
    // 잘린 글자, 대리 문자, 홀로 있는 이어지는 byte다.
    for (const StringView text : {StringView("A\xEA\xB0"), StringView("\xED\xA0\x80"),
                                  StringView("\x80"), StringView("\xFF\xFE\x41", 3)}) {
        SelectionRig rig;
        rig.AddFile("A");
        rig.AddFile(text);
        CHECK(rig.Select() == ErrorCode::CorruptData);
    }
}

// 제어·서식·줄 구분 문자와 정의되지 않은 문자를 뺀다. 아이콘 글꼴의 사용자 정의 영역과 공백은 둔다.
TEST(PrebakedCharacterSet_PrintableOnly) {
    SelectionRig rig;
    rig.options.printableOnly = true;
    rig.options.includeAsciiRange = false;
    REQUIRE(rig.options.characters.TryAssign("A\n\t \xC2\xAD\xE2\x80\xA8\xE2\x80\xA9\xE2\x80\x8B"
                                             "\xEE\x80\x80"));
    rig.AddRange(0x378, 0x37A);
    CHECK(rig.SelectsOnly({' ', 'A', 0x37A, 0xE000}));
    CHECK(rig.selected.named.Size() == 3);
}

TEST(PrebakedCharacterSet_Categories) {
    CHECK(IsExpectedInFont('A') && IsExpectedInFont(' ') && IsExpectedInFont(0xE000));
    CHECK(!IsExpectedInFont('\n') && !IsExpectedInFont(0x200B) && !IsExpectedInFont(0x7F));
    CHECK(MayBeBlank(' ') && MayBeBlank(0xA0) && MayBeBlank(0x2028) && MayBeBlank('\n') &&
          MayBeBlank(0x200D));
    CHECK(!MayBeBlank('A') && !MayBeBlank(0x1F600));
}

TEST(PrebakedCharacterSet_AllocationFailures) {
    SelectionRig rig;
    rig.AddFile("ABC");
    test::NFailAllocator failing(rig.allocator);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished; ++attempt) {
        CharacterSet out(failing);
        failing.FailOnAttempt(attempt);
        auto done = SelectCharacters(rig.options, rig.files.View(), out);
        finished = done.IsOk();
        failing.DisableFailure();
        CHECK(finished ? out.codePoints.Size() == 256 && out.named.Size() == 3
                       : done.Error() == ErrorCode::OutOfMemory);
        failures += finished ? 0 : 1;
    }

    CHECK(failures > 0);
}

} // namespace prebaked_character_set_tests_file
