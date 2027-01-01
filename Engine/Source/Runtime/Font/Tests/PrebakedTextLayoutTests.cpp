#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Font/PrebakedFontData.h>
#include <Font/PrebakedFontMetrics.h>
#include <Font/PrebakedTextLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 미리 구운 글꼴의 문자 표로 글을 놓는 규칙이다(Docs/Design/Font 16.3·18.4절).
namespace prebaked_text_layout_tests_file {

using namespace rocks;

namespace {

const float Infinity = NumericLimits<float>::Max() * 2.0f;

// 줄바꿈 없는 한 줄이다(글꼴 편집기의 미리보기).
constexpr PrebakedTextOptions OneLine{.lineBreaks = PrebakedLineBreaks::None};

struct Table {
    explicit Table(Allocator& allocator) noexcept : data(allocator), metrics(allocator) {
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

    Result<void> Lay(StringView text, const PrebakedTextOptions& options,
                     PrebakedTextLayout& out) noexcept {
        if (auto assigned = metrics.Assign(data); !assigned) {
            return assigned;
        }

        return LayPrebakedText(metrics, text, options, out);
    }

    PrebakedFontData data;
    PrebakedFontMetrics metrics;
    bool ready = false;
};

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(PrebakedTextLayout_PlacesCharacters) {
    SystemAllocator allocator;
    Table table(allocator);
    PrebakedTextLayout line(allocator);
    REQUIRE(table.ready && table.Lay("AB", OneLine, line));
    REQUIRE(line.quads.Size() == 2);
    CHECK(line.quads[0].position.x == 1.0f && line.quads[0].position.y == 2.0f &&
          line.quads[0].size.x == 8.0f && line.quads[0].size.y == 10.0f);
    CHECK(line.quads[0].uv.min.x == 0.125f && line.quads[0].uv.min.y == 0.125f &&
          line.quads[0].uv.max.x == 0.25f);
    CHECK(line.quads[1].position.x == 8.0f && line.size.x == 16.0f);
    // 16화소로 구운 글꼴이다. 글꼴의 간격까지 넣은 줄은 18화소다.
    CHECK(table.metrics.EmSize() == 16.0f && table.metrics.Height() == 16.0f &&
          table.metrics.Leading() == 2.0f && line.size.y == 16.0f);
    PrebakedTextOptions spaced = OneLine;
    spaced.verticalSpacing = table.metrics.Leading();
    REQUIRE(table.Lay("AB", spaced, line));
    CHECK(line.size.y == 18.0f);
}

// 간격은 같은 줄의 둘째 글자부터, 공백이 아닌 글자의 앞에만 더한다.
TEST(PrebakedTextLayout_KerningSkipsSpaces) {
    SystemAllocator allocator;
    Table table(allocator);
    table.data.kerning = 1;
    PrebakedTextLayout line(allocator);
    const PrebakedTextOptions options{.horizontalSpacing = 2.0f};
    REQUIRE(table.ready && table.Lay("AB", options, line) && line.quads.Size() == 2);
    CHECK(line.quads[1].position.x == 11.0f && line.size.x == 19.0f);
    REQUIRE(table.Lay("A B", options, line) && line.quads.Size() == 2);
    // 9 + 4 + 3 - 1
    CHECK(line.quads[1].position.x == 15.0f && line.size.x == 23.0f);
    // 탭과 다른 공백류(U+2003, U+2028)도 같다.
    for (const uint32 space : {uint32{0x09}, uint32{0x2003}, uint32{0x2028}}) {
        REQUIRE(table.Add(space, {.advance = 4.0f}));
    }

    for (const StringView text : {StringView("A\tB"),
                                  StringView("A\xE2\x80\x83"
                                             "B"),
                                  StringView("A\xE2\x80\xA8"
                                             "B")}) {
        REQUIRE(table.Lay(text, options, line) && line.quads.Size() == 2);
        CHECK(line.quads[1].position.x == 15.0f && line.size.x == 23.0f);
    }

    // 새 줄의 첫 글자에는 더하지 않는다.
    REQUIRE(table.Lay("A\nB", options, line) && line.quads.Size() == 2);
    CHECK(line.quads[1].position.x == -1.0f && line.size.x == 9.0f);
}

TEST(PrebakedTextLayout_ReplacesMissingCharacters) {
    SystemAllocator allocator;
    Table table(allocator);
    table.data.kerning = 3;
    PrebakedTextLayout line(allocator);
    // 없는 문자는 U+007F의 칸이고, 없는 제어 문자와 서식 문자는 자리도 간격도 없다.
    REQUIRE(table.ready && table.Lay("\xC3\xA9", OneLine, line) && line.quads.Size() == 1);
    CHECK(line.quads[0].uv.min.x == 0.5f && line.size.x == 6.0f);
    REQUIRE(table.Lay("A\n\xE2\x80\x8D"
                      "B",
                      OneLine, line) &&
            line.quads.Size() == 2);
    CHECK(line.quads[1].position.x == 11.0f && line.lineCount == 1);
    CHECK(ErrorOf(table.Lay(StringView("\xFF", 1), OneLine, line)) == ErrorCode::InvalidArgument);
    // 대신할 칸도 없으면 건너뛴다.
    CHECK(table.data.codePointMap.Erase(uint32{0x7F}));
    REQUIRE(table.Lay("\xC3\xA9"
                      "A",
                      OneLine, line) &&
            line.quads.Size() == 1);
    CHECK(line.quads[0].position.x == 1.0f);
}

// 표가 비면 code point가 곧 번호다.
TEST(PrebakedTextLayout_DirectTable) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready);
    table.data.codePointMap.Clear();
    PrebakedTextLayout line(allocator);
    REQUIRE(table.Lay(StringView("\x01", 1), OneLine, line) && line.quads.Size() == 1);
    CHECK(line.quads[0].uv.min.x == 0.25f);
    REQUIRE(table.Lay("Z", OneLine, line));
    CHECK(line.quads.IsEmpty() && line.size.x == 0.0f);
}

// 잘못된 칸은 그리지 않고 높이에도 넣지 않으며, 뒤의 글자는 남는다.
TEST(PrebakedTextLayout_SkipsBrokenBoxes) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready);
    PrebakedTextLayout line(allocator);
    FontCharacter& broken = table.data.characters[0];
    const FontCharacter good = broken;
    const auto drawsOnlyB = [&]() noexcept {
        return table.Lay("AB", OneLine, line) && line.quads.Size() == 1 &&
               line.quads[0].position.x == 8.0f && line.size.y == 16.0f;
    };
    broken.pageIndex = 5;
    broken.sizeV = 30;
    CHECK(drawsOnlyB());
    broken = good;
    broken.startU = 60;
    CHECK(drawsOnlyB());
    broken = good;
    broken.startV = -1;
    CHECK(drawsOnlyB());
    broken = good;
    broken.startU = -1;
    CHECK(drawsOnlyB());
    broken = good;
    broken.startU = NumericLimits<int32>::Max();
    CHECK(drawsOnlyB());
    // 페이지는 32화소다: 23부터 10화소면 한 줄 넘친다.
    broken = good;
    broken.startV = 23;
    CHECK(drawsOnlyB());
    broken = good;
    broken.sizeU = 0;
    CHECK(drawsOnlyB());
    broken = good;
    broken.sizeV = -1;
    CHECK(drawsOnlyB());
    broken = good;
    broken.startU = 56;
    broken.startV = 22;
    REQUIRE(table.Lay("AB", OneLine, line));
    CHECK(line.quads.Size() == 2);

    broken = good;
    broken.advance = Infinity;
    REQUIRE(table.Lay("AB", OneLine, line) && line.quads.Size() == 2);
    CHECK(line.quads[1].position.x == -1.0f);

    // metric이 잘못이면 칸의 아래 끝이 높이다.
    table.data.emScale = 0.0f;
    REQUIRE(table.Lay("B", OneLine, line));
    CHECK(table.metrics.EmSize() == 0.0f && table.metrics.Leading() == 0.0f &&
          line.size.y == 12.0f);
}

// 칸이 ascent + descent보다 아래로 넘치면 높이가 따라간다. 줄 높이는 그 글자가 없는 줄도 같다.
TEST(PrebakedTextLayout_HeightCoversTheDeepestBox) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready);
    table.data.characters[1].verticalOffset = 11;
    PrebakedTextLayout layout(allocator);
    REQUIRE(table.Lay("A\n \n\nA", {}, layout));
    CHECK(table.metrics.Height() == 21.0f && layout.lineHeight == 21.0f);
    CHECK(layout.lineCount == 4 && layout.size.y == 84.0f);
    REQUIRE(layout.quads.Size() == 2);
    CHECK(layout.quads[1].position.y == 65.0f);
}

TEST(PrebakedTextLayout_BreaksLines) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready);
    PrebakedTextLayout layout(allocator);
    const auto lines = [&](StringView text, PrebakedLineBreaks breaks) noexcept {
        return table.Lay(text, {.lineBreaks = breaks}, layout) ? layout.lineCount : usize{100};
    };
    using enum PrebakedLineBreaks;
    for (const StringView text : {StringView("A\nB"), StringView("A\r\nB"), StringView("A\rB")}) {
        CHECK(lines(text, NewLines) == 2 && layout.quads.Size() == 2 &&
              layout.quads[1].position.y == 18.0f && layout.size.y == 32.0f);
    }

    CHECK(lines("A<br>B", NewLinesAndBreakTag) == 2 && layout.quads.Size() == 2);
    // 태그를 읽지 않으면 네 문자가 그대로 남는다(표에 없어 U+007F의 칸이다).
    CHECK(lines("A<br>B", NewLines) == 1 && layout.quads.Size() == 6);
    CHECK(lines("A<BR>B", NewLinesAndBreakTag) == 1 && lines("A<br", NewLinesAndBreakTag) == 1);

    // 끝의 줄바꿈은 줄을 더하지 않고, 가운데의 빈 줄은 남는다.
    CHECK(lines("A\n", NewLines) == 1 && lines("A\r\n", NewLines) == 1);
    CHECK(lines("\n", NewLines) == 1 && lines("\n\r", NewLines) == 2);
    CHECK(lines("A\n\nB", NewLines) == 3 && lines("A<br><br>", NewLinesAndBreakTag) == 2);
    CHECK(lines("", NewLines) == 0 && layout.size.y == 0.0f);
    CHECK(lines("", None) == 1 && layout.size.y == 16.0f && lines("A\nB", None) == 1);
}

TEST(PrebakedTextLayout_AlignsEachLine) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready);
    PrebakedTextLayout layout(allocator);
    // 첫 줄은 16화소, 둘째 줄은 9화소다. 배율 2를 곱한다.
    const PrebakedTextOptions options{.scale = {2.0f, 3.0f}};
    REQUIRE(table.Lay("AB\nA", options, layout) && layout.quads.Size() == 3);
    CHECK(layout.quads[2].position.x == 2.0f && layout.quads[2].position.y == 54.0f &&
          layout.quads[2].size.x == 16.0f && layout.quads[2].size.y == 30.0f);
    CHECK(layout.size.x == 32.0f && layout.size.y == 96.0f && layout.lineHeight == 48.0f);

    PrebakedTextOptions aligned = options;
    aligned.alignment = PrebakedTextAlignment::Center;
    REQUIRE(table.Lay("AB\nA", aligned, layout) && layout.quads.Size() == 3);
    CHECK(layout.quads[0].position.x == -14.0f && layout.quads[2].position.x == -7.0f);
    aligned.alignment = PrebakedTextAlignment::Right;
    REQUIRE(table.Lay("AB\nA", aligned, layout) && layout.quads.Size() == 3);
    CHECK(layout.quads[0].position.x == -30.0f && layout.quads[2].position.x == -16.0f);
    CHECK(layout.size.x == 32.0f);
}

TEST(PrebakedTextLayout_NegativeSpacing) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready);
    PrebakedTextLayout layout(allocator);
    // 펜이 뒤로 가도 폭은 가장 먼 자리다: A가 9까지 갔고 B는 -11에서 -4까지다.
    REQUIRE(table.Lay("AB", {.horizontalSpacing = -20.0f}, layout) && layout.quads.Size() == 2);
    CHECK(layout.quads[1].position.x == -12.0f && layout.size.x == 9.0f);
    REQUIRE(table.Lay("A\nA", {.verticalSpacing = -6.0f}, layout));
    CHECK(layout.lineHeight == 10.0f && layout.size.y == 20.0f);
    // 줄 높이는 0보다 작아지지 않는다.
    REQUIRE(table.Lay("A\nA", {.verticalSpacing = -100.0f}, layout) && layout.quads.Size() == 2);
    CHECK(layout.size.y == 0.0f && layout.quads[1].position.y == 2.0f);
}

TEST(PrebakedTextLayout_RejectsBadOptions) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready);
    PrebakedTextLayout layout(allocator);
    const auto refused = [&](const PrebakedTextOptions& options, ErrorCode error) noexcept {
        // 앞의 결과가 남지 않아야 한다.
        return table.Lay("A", {}, layout) && ErrorOf(table.Lay("A\nA", options, layout)) == error &&
               layout.quads.IsEmpty() && layout.lineCount == 0 && layout.size.x == 0.0f;
    };
    constexpr ErrorCode Invalid = ErrorCode::InvalidArgument;
    CHECK((refused({.scale = {0.0f, 1.0f}}, Invalid)));
    CHECK((refused({.scale = {1.0f, -1.0f}}, Invalid)));
    CHECK((refused({.scale = {Infinity, 1.0f}}, Invalid)));
    CHECK((refused({.horizontalSpacing = Infinity}, Invalid)));
    CHECK((refused({.verticalSpacing = -Infinity}, Invalid)));
    constexpr float Max = NumericLimits<float>::Max();
    CHECK((refused({.scale = {Max, 1.0f}}, ErrorCode::Overflow)));
    CHECK((refused({.scale = {1.0f, Max}}, ErrorCode::Overflow)));
    CHECK((refused({.scale = {1.0f, 2.0f}, .verticalSpacing = Max}, ErrorCode::Overflow)));
    // 그릴 칸이 없어도, 글이 없어도 넘침을 알린다.
    CHECK(ErrorOf(table.Lay("  ", {.scale = {Max, 1.0f}}, layout)) == ErrorCode::Overflow);
    CHECK(ErrorOf(table.Lay("", {.scale = {1.0f, Max}}, layout)) == ErrorCode::Overflow);
    CHECK(ErrorOf(table.Lay("ABA", {.horizontalSpacing = Max}, layout)) == ErrorCode::Overflow);
    // 앞줄을 놓은 뒤에 실패해도 비어 있다.
    CHECK(ErrorOf(table.Lay("A\n\xFF", {}, layout)) == Invalid);
    CHECK(layout.quads.IsEmpty() && layout.lineCount == 0 && layout.size.y == 0.0f);
}

// 그릴 글자가 없는 글꼴도 놓을 수 있다. 높이가 0이라 크기의 기준으로는 쓸 수 없다.
TEST(PrebakedTextLayout_EmptyFont) {
    SystemAllocator allocator;
    PrebakedFontData data(allocator);
    PrebakedFontMetrics metrics(allocator);
    PrebakedTextLayout layout(allocator);
    REQUIRE(metrics.Assign(data) && LayPrebakedText(metrics, "A\nB", {}, layout));
    CHECK(metrics.Height() == 0.0f && metrics.PageCount() == 0);
    CHECK(layout.quads.IsEmpty() && layout.lineCount == 0 && layout.size.y == 0.0f);

    // 칸이 줄 위쪽보다 위에만 있고 metric이 없으면 높이가 0이다. 나아가는 값이 있어도 비어 있다.
    Table table(allocator);
    REQUIRE(table.ready);
    table.data.emScale = 0.0f;
    for (FontCharacter& character : table.data.characters) {
        character.verticalOffset = -10;
    }

    REQUIRE(table.Lay("AB", {}, layout));
    CHECK(table.metrics.Height() == 0.0f && layout.quads.IsEmpty() && layout.lineCount == 0 &&
          layout.size.x == 0.0f);
}

// 할당이 어디서 실패해도 오류이고 앞의 결과가 남지 않는다.
TEST(PrebakedTextLayout_AllocationFailure) {
    SystemAllocator allocator;
    Table table(allocator);
    REQUIRE(table.ready && table.metrics.Assign(table.data));
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 16 && !finished; ++attempt) {
        test::NFailAllocator failing(allocator);
        PrebakedTextLayout layout(failing);
        failing.FailOnAttempt(attempt);
        const auto laid = LayPrebakedText(table.metrics, "ABABAB\nABABABABABAB", {}, layout);
        failing.DisableFailure();
        finished = static_cast<bool>(laid);
        failures += finished ? 0 : 1;
        CHECK(finished ? layout.quads.Size() == 18
                       : laid.Error() == ErrorCode::OutOfMemory && layout.quads.IsEmpty() &&
                             layout.lineCount == 0);
    }

    CHECK(finished && failures > 0);
}

TEST(PrebakedFontMetrics_KeepsTheOldValuesOnFailure) {
    SystemAllocator allocator;
    Table table(allocator);
    Table other(allocator);
    REQUIRE(table.ready && other.ready);
    // 모든 값이 다른 글꼴이다.
    other.data.ascent = 1024.0f;
    other.data.leading = 256.0f;
    other.data.kerning = 5;
    other.data.characters[1].advance = 11.0f;
    REQUIRE(other.data.pageInfos.TryPushBack(FontPageInfo{.width = 16, .height = 16}) &&
            other.Add('C', {.advance = 3.0f}));
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 16 && !finished; ++attempt) {
        test::NFailAllocator failing(allocator);
        PrebakedFontMetrics metrics(failing);
        REQUIRE(metrics.Assign(table.data));
        failing.FailOnAttempt(attempt);
        finished = static_cast<bool>(metrics.Assign(other.data));
        failing.DisableFailure();
        failures += finished ? 0 : 1;
        const FontCharacter* const b = metrics.Find('B');
        // C는 새 글꼴에만 있다. 앞 글꼴에서는 U+007F의 칸이다.
        const FontCharacter* const c = metrics.Find('C');
        REQUIRE(b != nullptr && c != nullptr);
        CHECK(b->advance == (finished ? 11.0f : 7.0f) && c->advance == (finished ? 3.0f : 6.0f));
        CHECK(metrics.PageCount() == (finished ? usize{2} : usize{1}));
        CHECK(metrics.Height() == (finished ? 20.0f : 16.0f));
        CHECK(metrics.Leading() == (finished ? 4.0f : 2.0f));
        CHECK(metrics.Kerning() == (finished ? 5 : 0));
    }

    CHECK(finished && failures > 0);
}

} // namespace prebaked_text_layout_tests_file
