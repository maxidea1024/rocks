#include <Renderer/MiniFont.h>
#include <Renderer/PostCanvasText.h>
#include <TestSupport/Test.h>

// PP1e1 mini font 표·canvas 글자 목록 시험이다(Docs/Design/Renderer 51.4.5절).
using namespace rocks;

namespace post_canvas_text_tests_file {

namespace {

// 'E'(U+0045) 첫 행 0x7F — 열 0–6 켬, 열 7 끔이다.
constexpr int32 GlyphE = 'E';

} // namespace

TEST(Renderer_MiniFontTexels) {
    CHECK(render::MiniFontTextureWidth == 768);
    CHECK(render::MiniFontTexel(GlyphE, 0, 0));
    CHECK(render::MiniFontTexel(GlyphE, 6, 0));
    CHECK(!render::MiniFontTexel(GlyphE, 7, 0));
    CHECK(!render::MiniFontTexel(GlyphE, 0, 7));
    // 공백은 모두 끔, 칸 밖은 끔, 범위 밖 code는 자른다(UE clamp 32–127).
    for (int32 y = 0; y < render::MiniFontCharacterSize; ++y) {
        for (int32 x = 0; x < render::MiniFontCharacterSize; ++x) {
            CHECK(!render::MiniFontTexel(' ', x, y));
            CHECK(render::MiniFontTexel(10, x, y) == render::MiniFontTexel(' ', x, y));
            CHECK(render::MiniFontTexel(200, x, y) == render::MiniFontTexel(127, x, y));
        }
    }

    CHECK(!render::MiniFontTexel(GlyphE, -1, 0));
    CHECK(!render::MiniFontTexel(GlyphE, 0, 8));

    uint8 texels[render::MiniFontTextureWidth * render::MiniFontCharacterSize];
    REQUIRE(render::BuildMiniFontTexels(Span<uint8>(texels, sizeof(texels))));
    const int32 column = (GlyphE - render::MiniFontFirstCode) * render::MiniFontCharacterSize;
    CHECK(texels[column] == render::MiniFontTexelOn);
    CHECK(texels[column + 7] == 0);
    CHECK(texels[7 * render::MiniFontTextureWidth + column] == 0);
    uint8 small[16];
    CHECK(!render::BuildMiniFontTexels(Span<uint8>(small, sizeof(small))));
}

TEST(Renderer_PostCanvasTextCapacity) {
    render::PostCanvasText canvas;
    CHECK(!canvas.AddShadowedString(0, 0, StringView(""), LinearColor(1, 1, 1)));
    CHECK(!canvas.Dropped());
    REQUIRE(canvas.AddShadowedString(8, 20, StringView("EV100"), LinearColor(1, 1, 0)));
    REQUIRE(canvas.AddShadowedString(8, 34, StringView("Max"), LinearColor(1, 1, 1)));
    REQUIRE(canvas.Lines().Size() == 2);
    CHECK(canvas.Lines()[1].first == 5);
    CHECK(canvas.Lines()[1].count == 3);
    CHECK(canvas.Lines()[1].y == 34);
    CHECK(canvas.Chars().Size() == 8);
    CHECK(canvas.Chars()[5] == 'M');

    for (usize index = canvas.Lines().Size(); index < render::PostCanvasMaxLines; ++index) {
        REQUIRE(canvas.AddShadowedString(0, 0, StringView("x"), LinearColor(1, 1, 1)));
    }

    CHECK(!canvas.AddShadowedString(0, 0, StringView("over"), LinearColor(1, 1, 1)));
    CHECK(canvas.Dropped());
    CHECK(canvas.Lines().Size() == render::PostCanvasMaxLines);

    canvas.Clear();
    CHECK(!canvas.Dropped());
    CHECK(canvas.Lines().Size() == 0);
    char longText[render::PostCanvasMaxChars + 1];
    for (usize index = 0; index < render::PostCanvasMaxChars + 1; ++index) {
        longText[index] = 'a';
    }

    CHECK(!canvas.AddShadowedString(0, 0, StringView(longText, render::PostCanvasMaxChars + 1),
                                    LinearColor(1, 1, 1)));
    CHECK(canvas.Dropped());
    // 넘친 줄만 버리고 다음 줄은 받는다(용량 꼭 맞음).
    CHECK(canvas.AddShadowedString(0, 0, StringView(longText, render::PostCanvasMaxChars),
                                   LinearColor(1, 1, 1)));
    CHECK(!canvas.AddShadowedString(0, 0, StringView("a"), LinearColor(1, 1, 1)));
}

// 인쇄 가능 ASCII 밖 byte(UTF-8 다중 byte·제어 문자·DEL)는 '?'로 바뀐다.
TEST(Renderer_PostCanvasTextReplacesNonAscii) {
    render::PostCanvasText canvas;
    const char text[] = {'A', '\t', static_cast<char>(0xC3), static_cast<char>(0xA9), 127,
                         '~', ' '};
    REQUIRE(canvas.AddShadowedString(0, 0, StringView(text, sizeof(text)), LinearColor(1, 1, 1)));
    const uint8 expected[] = {'A', '?', '?', '?', '?', '~', ' '};
    REQUIRE(canvas.Chars().Size() == sizeof(expected));
    for (usize index = 0; index < sizeof(expected); ++index) {
        CHECK(canvas.Chars()[index] == expected[index]);
    }
}

} // namespace post_canvas_text_tests_file
