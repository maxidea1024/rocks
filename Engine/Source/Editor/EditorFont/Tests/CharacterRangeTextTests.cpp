#include "../Private/CharacterBlockChoices.h"
#include "../Private/CharacterRangeText.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 문자 구간 칸의 글이다(Docs/Design/Font 17.5절): 글자와 16진 수를 쓰고 읽는다. 어느 문자인지 모를
// 글은 읽지 않는다. 블록 목록은 이름순이고, 두 끝이 모두 같을 때만 블록이다.
#if ROCKS_WITH_EDITOR_DATA

namespace character_range_text_tests_file {

using namespace rocks;
using editor::CharacterBlockChoices;
using editor::ReadCodePointCharacter;
using editor::ReadCodePointHex;

TEST(FontCharacterRange_WritesCodePoints) {
    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(editor::WriteCodePointCharacter(0x41, text));
    CHECK(text.View() == "A");
    REQUIRE(editor::WriteCodePointCharacter(0x1F600, text));
    CHECK(text.View() == "\xF0\x9F\x98\x80");
    // 보일 것이 없는 자리다: 제어 문자, 짝 없는 surrogate, 범위 밖.
    for (const uint32 hidden : {0x0u, 0x1Fu, 0x7Fu, 0xD800u, 0x110000u}) {
        REQUIRE(editor::WriteCodePointCharacter(hidden, text));
        CHECK(text.IsEmpty());
    }

    REQUIRE(editor::WriteCodePointHex(0x41, text));
    CHECK(text.View() == "0x0041");
    REQUIRE(editor::WriteCodePointHex(0x10FFFF, text));
    CHECK(text.View() == "0x10ffff");
}

TEST(FontCharacterRange_ReadsCodePoints) {
    CHECK(ReadCodePointCharacter("A") == Optional<uint32>(0x41));
    CHECK(ReadCodePointCharacter("\xF0\x9F\x98\x80") == Optional<uint32>(0x1F600));
    // 빈 글, 글자 둘, e와 결합 악센트다.
    for (const StringView unknown : {StringView(), StringView("AB"), StringView("e\xCC\x81")}) {
        CHECK(!ReadCodePointCharacter(unknown));
    }

    for (const StringView same :
         {StringView("AC00"), StringView("0xac00"), StringView("U+AC00"), StringView("0XAC00"),
          StringView("u+ac00"), StringView("  0xAC00 ")}) {
        CHECK(ReadCodePointHex(same) == Optional<uint32>(0xAC00));
    }

    CHECK(ReadCodePointHex("0x10FFFF") == Optional<uint32>(0x10FFFF));
    for (const StringView bad : {StringView(), StringView("0x"), StringView("0x110000"),
                                 StringView("G1"), StringView("FFFFFFFFFFFFFFFFFF")}) {
        CHECK(!ReadCodePointHex(bad));
    }
}

TEST(FontCharacterRange_ListsBlocksByName) {
    SystemAllocator allocator;
    CharacterBlockChoices blocks(allocator);
    REQUIRE(blocks.Build());
    const Span<const StringView> names = blocks.Names();
    REQUIRE(names.Size() > 300);
    for (usize index = 1; index < names.Size(); ++index) {
        CHECK(StringView::CompareBytes(names[index - 1], names[index]) < 0);
    }

    const int32 hangul = blocks.IndexOf({0xAC00, 0xD7AF});
    REQUIRE(hangul >= 0);
    CHECK((names[static_cast<usize>(hangul)] == "Hangul Syllables" &&
           blocks.RangeAt(static_cast<usize>(hangul)) == FontCodePointRange{0xAC00, 0xD7AF}));
    CHECK(blocks.IndexOf({0xAC00, 0xD7AE}) == -1 && blocks.IndexOf({0, 0}) == -1);

    String toolTip(allocator);
    REQUIRE(editor::WriteCharacterRangeToolTip("Hangul Syllables", {0xAC00, 0xD7AF}, toolTip));
    CHECK(toolTip.View() == "Hangul Syllables (0xac00 - 0xd7af)");
}

} // namespace character_range_text_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
