#pragma once

#include "PrebakedOptions.h"

#include <Core/Containers/Array.h>
#include <TextLayout/FontGlyphBaker.h>

// 구운 글리프를 페이지에 놓을 칸으로 만든다(Docs/Design/Font 16.6절 칸, 16.7절 거리장).
namespace rocks::prebaked_font {

// 모든 칸의 화소 합과 모든 페이지의 화소 합의 상한이다(RGBA8 페이지로 1GB).
inline constexpr int64 MaxPagePixels = int64{256} << 20;

// 문자 하나의 칸이다. 펜은 줄의 기준선 위에 있다.
struct GlyphCell {
    explicit GlyphCell(Allocator& allocator) noexcept : values(allocator) {
    }

    uint32 codePoint = 0;
    // 칸의 크기다(FontCharacter::sizeU·sizeV). 그릴 것이 없으면 둘 다 0이다.
    int32 width = 0;
    int32 height = 0;
    // 펜에서 칸 왼쪽까지, 줄 위쪽에서 칸 위쪽까지의 거리다.
    int32 horizontalOffset = 0;
    int32 verticalOffset = 0;
    float advance = 0.0f;
    // 글리프에 잉크가 있나다. 밑줄만 있는 공백은 거짓이다.
    bool hasInk = false;
    // 마스크나 거리장이다. 칸의 네 변에 BakeSettings::marginX·marginY를 더한 크기이고 행 사이
    // 간격이 없다. 크기가 0이면 비어 있다.
    Array<uint8> values;
};

// 줄의 치수(화소)다. 위의 둘은 기준선에서 잰 양수다.
struct LineMetrics {
    // 정수로 반올림했다. 칸의 verticalOffset이 이 줄 위쪽에서 잰 값이다.
    int32 ascent = 0;
    float descent = 0.0f;
    float leading = 0.0f;
};

// 굽기 함수가 넘기는 글리프를 칸으로 만들어 모은다.
//
// 사용 예:
//   GlyphCellBuilder builder(allocator, settings);
//   if (auto baked = baker(allocator, bytes, request, builder, failure); !baked) { ... }
//   if (auto finished = builder.Finish(); !finished) { ... }
//   for (const GlyphCell& cell : builder.Cells()) { ... }
class ROCKS_FONTTOOLS_API GlyphCellBuilder final : public text::FontBakeSink {
public:
    GlyphCellBuilder(Allocator& allocator, const BakeSettings& settings) noexcept;

    Result<void> Begin(const text::FontBakeMetrics& metrics) noexcept override;

    // 오류: 화소의 상한을 넘음 CapacityExceeded(까닭은 로그), 할당 실패.
    Result<void> Add(const text::BakedGlyph& glyph, text::GlyphBitmap& bitmap) noexcept override;

    // 모두 받은 뒤 한 번 부른다. 없는 문자를 그리는 칸(MissingCharacter)을 넣는다. 글꼴의 두
    // 글리프에 모두 잉크가 없으면 빈 네모를 그린다. 오류는 Add와 같다.
    Result<void> Finish() noexcept;

    // 구운 문자의 수다. MissingCharacter는 세지 않는다.
    usize BakedCount() const noexcept {
        return bakedCount_;
    }

    // code point 순이다. Finish 뒤에는 MissingCharacter가 하나 있다.
    Array<GlyphCell>& Cells() noexcept {
        return cells_;
    }

    const LineMetrics& Metrics() const noexcept {
        return metrics_;
    }

private:
    // 정한 크기로 셈한 밑줄의 띠다. 위쪽은 기준선에서 잰 거리(아래가 양수)다.
    struct UnderlineBand {
        int64 top = 0;
        int64 thickness = 0;
    };

    Result<void> Build(uint32 codePoint, float advance, const text::GlyphBitmap& bitmap,
                       GlyphCell& cell) noexcept;
    Result<void> BuildMask(const text::GlyphBitmap& bitmap, GlyphCell& cell) noexcept;
    Result<void> BuildDistanceField(const text::GlyphBitmap& bitmap, GlyphCell& cell) noexcept;
    // 칸이 가로 [left, right), 세로 [top, bottom)이면 크기와 위치를 적고 화소를 0으로 만든다.
    Result<void> Place(int64 left, int64 top, int64 right, int64 bottom, GlyphCell& cell) noexcept;
    Result<void> MakeMissingBox(text::GlyphBitmap& bitmap, float& advance) const noexcept;
    int64 UnderlineRight(const GlyphCell& cell) const noexcept;

    Allocator& allocator_;
    const BakeSettings& settings_;
    Array<GlyphCell> cells_;
    GlyphCell missing_;
    LineMetrics metrics_;
    UnderlineBand underline_;
    usize bakedCount_ = 0;
    int64 pixelCount_ = 0;
    // 거리장을 재는 버퍼다. 글리프마다 다시 쓴다.
    Array<float> coverage_;
    Array<float> distances_;
};

} // namespace rocks::prebaked_font
