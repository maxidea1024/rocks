#include "ToolFontSelfTest.h"

#include <Core/Diagnostics/Log.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/TextBackend.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogToolFontSelfTest{"UiDemo.ToolFontSelfTest"};
constexpr int ToolFontFallbackFailed = 294;
constexpr StringView RegularTypeface = "Regular";

// 글자 하나와 그 글자를 그려야 할 face의 family 이름이다.
struct ExpectedFace {
    uint32 codePoint;
    StringView family;
};

constexpr StringView FallbackFamily = "Droid Sans Fallback";
constexpr StringView HangulFamily = "NanumGothic";
constexpr StringView DefaultFamily = "Roboto";
constexpr ExpectedFace ExpectedFaces[] = {
    {0x4E2D, FallbackFamily}, // 中 — 대체 typeface
    {0x6C49, FallbackFamily}, // 汉(간체)
    {0x3042, FallbackFamily}, // あ
    {0x30A2, FallbackFamily}, // ア
    {0x2500, FallbackFamily}, // ─ — 박스 그리기 보조
    {0xFF21, FallbackFamily}, // Ａ — 전각 보조(Roboto에 있어도 구간이 이긴다)
    {0xD55C, HangulFamily},   // 한 — 한글 보조
    {'A', DefaultFamily},     // 기본 typeface
};

int Fail(StringView step) noexcept {
    Log::Error(LogToolFontSelfTest, "Tool font fallback self-test failed: {Step}", step);
    return ToolFontFallbackFailed;
}

} // namespace

int VerifyToolFontFallback(Allocator& allocator, const ToolFontSet& fonts) noexcept {
    auto backend = text::CreateTextBackend({.allocator = &allocator});
    if (!backend) {
        return Fail("text backend");
    }

    auto faces = text::FontFaceCache::TryCreate(allocator, Move(backend.Value()));
    if (!faces) {
        return Fail("face cache");
    }

    auto font = text::ResolvedCompositeFont::TryCreate(allocator, *faces.Value(), fonts.Spec());
    if (!font) {
        return Fail("composite font");
    }

    for (const ExpectedFace& expected : ExpectedFaces) {
        const text::FontSelection selection =
            font.Value()->Select(expected.codePoint, RegularTypeface, text::FontFallback::None);
        auto face = faces.Value()->Open(selection.face);
        text::FontFaceInfo info(allocator);
        const bool known = face && face.Value()->Info(info);
        if (!known || selection.glyphIndex == 0 || selection.codePoint != expected.codePoint ||
            info.family.View() != expected.family) {
            Log::Error(LogToolFontSelfTest,
                       "Code point {CodePoint} drew with glyph {Glyph} of '{Family}' (code point "
                       "{Selected}), expected '{Expected}'",
                       expected.codePoint, selection.glyphIndex,
                       known ? info.family.View() : StringView("none"), selection.codePoint,
                       expected.family);
            return Fail("a character draws with the wrong face");
        }
    }

    return 0;
}

} // namespace rocks::ui
