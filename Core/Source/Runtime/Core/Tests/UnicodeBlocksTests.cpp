#include "UcdTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/UnicodeBlocks.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace unicode_blocks_tests_file {

using namespace rocks::test::ucd;

TEST(UnicodeBlocks_MatchBlocksFile) {
    SystemAllocator allocator;
    Array<char> text(allocator);
    REQUIRE(ReadUcd("Blocks.txt", text));

    const Span<const UnicodeBlock> blocks = UnicodeBlocks();
    usize count = 0;
    usize mismatches = 0;
    ForEachLine(text, [&](StringView line, StringView) {
        uint32 first = 0;
        uint32 last = 0;
        ParseRange(Field(line, 0), first, last);
        if (count >= blocks.Size() || blocks[count].name != Field(line, 1) ||
            blocks[count].first != first || blocks[count].last != last) {
            ++mismatches;
        }

        ++count;
    });
    CHECK(mismatches == 0);
    CHECK(count == blocks.Size());
}

TEST(UnicodeBlocks_AreSortedAndFoundByBothEnds) {
    const Span<const UnicodeBlock> blocks = UnicodeBlocks();
    REQUIRE(blocks.Size() > 1);
    usize wrong = 0;
    for (usize index = 0; index < blocks.Size(); ++index) {
        const UnicodeBlock& block = blocks[index];
        if (block.first > block.last || (index != 0 && blocks[index - 1].last >= block.first)) {
            ++wrong;
        }

        if (FindUnicodeBlock(block.first, block.last) != &block) {
            ++wrong;
        }

        // 한쪽 끝만 같은 구간은 블록이 아니다.
        if (FindUnicodeBlock(block.first, block.last - 1) != nullptr ||
            FindUnicodeBlock(block.first + 1, block.last) != nullptr) {
            ++wrong;
        }
    }
    CHECK(wrong == 0);
}

TEST(UnicodeBlocks_KnownBlocks) {
    const UnicodeBlock* latin = FindUnicodeBlock(0x0000, 0x007F);
    REQUIRE(latin != nullptr);
    CHECK(latin->name == StringView("Basic Latin"));

    const UnicodeBlock* hangul = FindUnicodeBlock(0xAC00, 0xD7AF);
    REQUIRE(hangul != nullptr);
    CHECK(hangul->name == StringView("Hangul Syllables"));

    // U+FFFF 위의 블록도 있다.
    const UnicodeBlock* emoticons = FindUnicodeBlock(0x1F600, 0x1F64F);
    REQUIRE(emoticons != nullptr);
    CHECK(emoticons->name == StringView("Emoticons"));

    // 뒤집힌 구간, 두 블록에 걸친 구간, 범위 밖은 없다.
    CHECK(FindUnicodeBlock(0x007F, 0x0000) == nullptr);
    CHECK(FindUnicodeBlock(0x0000, 0x00FF) == nullptr);
    CHECK(FindUnicodeBlock(0x110000, 0x11FFFF) == nullptr);
    CHECK(FindUnicodeBlock(0xFFFFFFFF, 0xFFFFFFFF) == nullptr);
}

} // namespace unicode_blocks_tests_file
