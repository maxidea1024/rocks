#include "../Private/PrebakedTextLine.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Font/PrebakedFontData.h>
#include <TestSupport/Test.h>

// 미리 구운 글꼴의 문자 표로 글을 놓는 규칙이다(Docs/Design/Font 16.3절).
namespace prebaked_text_line_tests_file {

using namespace rocks;
using editor::LayPrebakedText;
using editor::PrebakedTextLine;

namespace {

struct Table {
    explicit Table(Allocator& allocator) noexcept : data(allocator) {
        data.emScale = 1024.0f / 16.0f;
        data.ascent = 768.0f;
        data.descent = 256.0f;
        data.leading = 128.0f;
        ready =
            static_cast<bool>(data.pageInfos.TryPushBack(FontPageInfo{.width = 64, .height = 32}));
        // A, B, 빈칸, U+007F의 차례다.
        ready = ready && Add('A', {.startU = 8,
                                   .startV = 4,
                                   .sizeU = 8,
                                   .sizeV = 10,
                                   .horizontalOffset = 1,
                                   .verticalOffset = 2,
                                   .advance = 9.0f});
        ready = ready && Add('B', {.startU = 16,
                                   .startV = 4,
                                   .sizeU = 6,
                                   .sizeV = 10,
                                   .horizontalOffset = -1,
                                   .verticalOffset = 2,
                                   .advance = 7.0f});
        ready = ready && Add(' ', {.advance = 4.0f});
        ready = ready &&
                Add(0x7F, {.startU = 32, .startV = 4, .sizeU = 5, .sizeV = 5, .advance = 6.0f});
    }

    bool Add(uint32 codePoint, const FontCharacter& character) noexcept {
        const uint16 index = static_cast<uint16>(data.characters.Size());
        return data.characters.TryPushBack(character) && data.codePointMap.Insert(codePoint, index);
    }

    PrebakedFontData data;
    bool ready = false;
};

} // namespace

TEST(PrebakedTextLine_PlacesCharacters) {
    SystemAllocator allocator;
    Table table(allocator);
    PrebakedTextLine line(allocator);
    REQUIRE(table.ready && LayPrebakedText(table.data, "AB", line));
    REQUIRE(line.quads.Size() == 2);
    CHECK(line.quads[0].position.x == 1.0f && line.quads[0].position.y == 2.0f &&
          line.quads[0].size.x == 8.0f && line.quads[0].size.y == 10.0f);
    CHECK(line.quads[0].uv.min.x == 0.125f && line.quads[0].uv.min.y == 0.125f &&
          line.quads[0].uv.max.x == 0.25f);
    CHECK(line.quads[1].position.x == 8.0f && line.size.x == 16.0f);
    // 16화소로 구운 글꼴의 줄 높이다.
    CHECK(editor::PrebakedEmSize(table.data) == 16.0f && line.size.y == 18.0f);
}

// 간격은 뒤의 문자가 공백이 아닐 때만 더한다.
TEST(PrebakedTextLine_KerningSkipsSpaces) {
    SystemAllocator allocator;
    Table table(allocator);
    table.data.kerning = 3;
    PrebakedTextLine line(allocator);
    REQUIRE(table.ready && LayPrebakedText(table.data, "AB", line));
    CHECK(line.quads[1].position.x == 11.0f && line.size.x == 19.0f);
    REQUIRE(LayPrebakedText(table.data, "A B", line) && line.quads.Size() == 2);
    // 9 + 4 + 3 - 1
    CHECK(line.quads[1].position.x == 15.0f && line.size.x == 23.0f);
}

TEST(PrebakedTextLine_ReplacesMissingCharacters) {
    SystemAllocator allocator;
    Table table(allocator);
    PrebakedTextLine line(allocator);
    // 없는 문자는 U+007F의 칸이고, 없는 제어 문자와 서식 문자는 자리도 없다.
    REQUIRE(table.ready && LayPrebakedText(table.data, "\xC3\xA9", line) && line.quads.Size() == 1);
    CHECK(line.quads[0].uv.min.x == 0.5f && line.size.x == 6.0f);
    REQUIRE(LayPrebakedText(table.data,
                            "A\n\xE2\x80\x8D"
                            "B",
                            line) &&
            line.quads.Size() == 2);
    CHECK(line.quads[1].position.x == 8.0f);
    REQUIRE(LayPrebakedText(table.data, "", line));
    CHECK(line.quads.IsEmpty() && line.size.x == 0.0f);
    CHECK(!LayPrebakedText(table.data, StringView("\xFF", 1), line));
}

// 잘못된 칸은 그리지 않고 뒤의 글자는 남는다.
TEST(PrebakedTextLine_SkipsBrokenBoxes) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready);
    table.data.characters[0].pageIndex = 5;
    PrebakedTextLine line(allocator);
    REQUIRE(LayPrebakedText(table.data, "AB", line) && line.quads.Size() == 1);
    CHECK(line.quads[0].position.x == 8.0f);
    table.data.emScale = 0.0f;
    REQUIRE(LayPrebakedText(table.data, "B", line));
    // metric이 잘못이면 칸의 아래 끝이 높이다.
    CHECK(editor::PrebakedEmSize(table.data) == 0.0f && line.size.y == 12.0f);
}

} // namespace prebaked_text_line_tests_file
