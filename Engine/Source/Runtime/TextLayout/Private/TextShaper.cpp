// 조합 글꼴 shaping이다(Docs/Design/Font 6.4·6.8절). 규칙은 UE
// FSlateTextShaper(SlateTextShaper.cpp)와 같다.
#include "ShapeDirectionalRun.h"

#include <Core/Text/Unicode.h>
#include <TextLayout/LostFaceRetry.h>
#include <TextLayout/TextShaper.h>
#include <TextLayout/Utf8.h>

namespace rocks::text {

namespace {

// UE CharRequiresFullShaping의 구간 표다(SlateTextShaper.cpp 166–231행).
struct ShapingRange {
    char32_t first;
    char32_t last;
};

constexpr ShapingRange FullShapingRanges[] = {
    {0x0300, 0x036F}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF}, {0x20D0, 0x20FF},
    {0x3099, 0x309A}, {0x31C0, 0x31EF}, {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, // 결합 문자
    {0x0A00, 0x0A7F},                                                       // Gurmukhi
    {0x0900, 0x097F}, {0xA8E0, 0xA8FF}, {0x1CD0, 0x1CFF},                   // Devanagari
    {0x0980, 0x09FF},                                                       // Bengali
    {0x0A80, 0x0AFF},                                                       // Gujarati
    {0x0B00, 0x0B7F},                                                       // Odia
    {0x0B80, 0x0BFF},                                                       // Tamil
    {0x0C00, 0x0C7F},                                                       // Telugu
    {0x0C80, 0x0CFF},                                                       // Kannada
    {0x0D00, 0x0D7F},                                                       // Malayalam
    {0x0E00, 0x0E7F},                                                       // Thai
    {0x0F00, 0x0FFF},                                                       // Tibetan
    {0x1780, 0x17FF}, {0x19E0, 0x19FF},                                     // Khmer
    {0x0D80, 0x0DFF},                                                       // Sinhala
    {0x1900, 0x194F},                                                       // Limbu
    {0x1A20, 0x1AAF},                                                       // Tai Tham
    {0xAA80, 0xAADF},                                                       // Tai Viet
    {0x1BC0, 0x1BFF},                                                       // Batak
};

constexpr char32_t ZeroWidthJoiner = 0x200D;
constexpr char32_t AsciiLast = 0x7F;
constexpr char32_t BasicPlaneLast = 0xFFFF;

bool CharRequiresFullShaping(char32_t codePoint) noexcept {
    if (codePoint <= AsciiLast) {
        return false;
    }

    // UTF-16 대리 쌍이 되는 BMP 밖 code point(UE는 surrogate 쌍을 본다).
    if (codePoint > BasicPlaneLast || codePoint == ZeroWidthJoiner) {
        return true;
    }

    for (const ShapingRange& range : FullShapingRanges) {
        if (codePoint >= range.first && codePoint <= range.last) {
            return true;
        }
    }

    return false;
}

} // namespace

bool RequiresFullShaping(StringView utf8) noexcept {
    usize offset = 0;
    while (offset < utf8.ByteCount()) {
        char32_t codePoint = 0;
        const usize length = DecodeUtf8(utf8, offset, codePoint);
        if (length == 0) {
            return true;
        }

        if (CharRequiresFullShaping(codePoint)) {
            return true;
        }

        offset += length;
    }

    return false;
}

float MeasureWidth(Span<const ShapedGlyph> glyphs) noexcept {
    float width = 0;
    for (const ShapedGlyph& glyph : glyphs) {
        width += glyph.advance;
    }

    return width;
}

Result<void> ShapeText(TextBackend& backend, ResolvedCompositeFont& font, StringView utf8,
                       const ShapeOptions& options, Array<ShapedGlyph>& out) noexcept {
    out.Clear();
    if (!(options.size > 0.0f) || !(options.scale > 0.0f) || !utf8.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (utf8.ByteCount() == 0) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.GetAllocator();
    Array<BidiRun> bidiRuns(allocator);
    bool paragraphRightToLeft = false;
    if (auto resolved =
            backend.ResolveBidi(utf8, options.direction, bidiRuns, paragraphRightToLeft);
        !resolved) {
        return resolved;
    }

    Array<usize> graphemeEnds(allocator);
    if (auto found =
            backend.FindBoundaries(TextBoundaryKind::Grapheme, utf8, font.Culture(), graphemeEnds);
        !found) {
        return found;
    }

    return RetryLostFaces(font.Faces(), [&]() noexcept -> Result<void> {
        out.Clear();
        for (const BidiRun& bidi : bidiRuns.View()) {
            if (auto shaped = detail::ShapeDirectionalRun(
                    backend, font, utf8, bidi.start, bidi.start + bidi.length, bidi.rightToLeft,
                    graphemeEnds.View(), options, font.Culture(), false, out);
                !shaped) {
                return shaped;
            }
        }

        return Result<void>::Success();
    });
}

} // namespace rocks::text
