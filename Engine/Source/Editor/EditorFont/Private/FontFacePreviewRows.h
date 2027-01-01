#pragma once

#include <Base/Types.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <TextLayout/FontDistanceFieldSettings.h>

namespace rocks::editor {

// FontFace 미리보기의 줄이다(Docs/Design/Font 17.8절 — UE FFontFaceEditor::EPreviewRow와 같은
// 차례). 비트맵 한 줄과, 거리장 방식 셋을 해상도 셋으로 나눈 아홉 줄이다.
enum class FontFacePreviewRow : uint8 {
    Reference,
    ApproximateSdfLow,
    ApproximateSdfMedium,
    ApproximateSdfHigh,
    SdfLow,
    SdfMedium,
    SdfHigh,
    MsdfLow,
    MsdfMedium,
    MsdfHigh,
};

inline constexpr usize FontFacePreviewRowCount = 10;

// 줄의 묶음이다(줄 번호의 bit).
constexpr uint32 FontFacePreviewRowBit(FontFacePreviewRow row) noexcept {
    return 1u << static_cast<uint32>(row);
}

// 창을 열 때 고른 줄이다. 근사는 꺼져 있다(UE와 같다).
inline constexpr uint32 InitialFontFacePreviewRows =
    ((1u << FontFacePreviewRowCount) - 1u) &
    ~(FontFacePreviewRowBit(FontFacePreviewRow::ApproximateSdfLow) |
      FontFacePreviewRowBit(FontFacePreviewRow::ApproximateSdfMedium) |
      FontFacePreviewRowBit(FontFacePreviewRow::ApproximateSdfHigh));

// 거리장 줄을 보일 수 있는 조건이다.
struct FontFacePreviewConditions {
    // face가 거리장을 켰다.
    bool isFaceEnabled = false;
    // 프로젝트가 거리장을 켰다(ui.font.distance_field_enable).
    bool isProjectEnabled = false;
    // 윤곽이 있는 face다(비트맵뿐인 글꼴은 거리장을 만들 수 없다).
    bool isScalable = false;

    // 방식을 견주는 줄들이 보이는가다. 아니면 비트맵 글 한 줄이다.
    constexpr bool ComparesModes() const noexcept {
        return isFaceEnabled && isProjectEnabled && isScalable;
    }
};

// 보일 줄의 묶음이다. 거리장을 쓸 수 없으면 고른 것과 상관없이 Reference 한 줄이다.
constexpr uint32 ShownFontFacePreviewRows(const FontFacePreviewConditions& conditions,
                                          uint32 chosen) noexcept {
    return conditions.ComparesModes() ? chosen
                                      : FontFacePreviewRowBit(FontFacePreviewRow::Reference);
}

// 그 줄을 그리는 방식이다. 해상도는 face의 설정에서 고른다.
text::FontFaceRaster
FontFacePreviewRaster(FontFacePreviewRow row,
                      const text::FontDistanceFieldSettings& settings) noexcept;

// 줄 앞의 이름이다("SDF Medium (48 px/em)", 비트맵은 "Reference").
Text FontFacePreviewRowLabel(FontFacePreviewRow row, uint32 ppem) noexcept;
// 줄을 고르는 메뉴의 이름과 도움말이다.
TextLiteral FontFacePreviewRowMenuText(FontFacePreviewRow row) noexcept;
TextLiteral FontFacePreviewRowToolTip(FontFacePreviewRow row) noexcept;

} // namespace rocks::editor
