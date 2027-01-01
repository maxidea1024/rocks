#include "../Private/FontFacePreviewRows.h"
#include "FontFaceTestBench.h"

#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// FontFace 미리보기 줄의 규칙이다(Docs/Design/Font 17.8절): 줄마다의 방식과 해상도, 처음 고른 줄,
// 거리장을 쓸 수 없을 때의 한 줄, 이름.
#if ROCKS_WITH_EDITOR_DATA

namespace font_face_preview_rows_tests_file {

using namespace rocks;
using editor::FontFacePreviewRow;
using editor::FontFacePreviewRowBit;
using font_face_test::ShowsText;

namespace {

constexpr uint32 AllRows = (1u << editor::FontFacePreviewRowCount) - 1u;

} // namespace

TEST(FontFacePreviewRows_ModeAndResolution) {
    text::FontDistanceFieldSettings settings;
    settings.sdfPpem = {10, 20, 30};
    settings.msdfPpem = {40, 50, 60};
    struct Expected {
        FontFacePreviewRow row;
        text::FontRasterMode mode;
        uint32 ppem;
        StringView label;
    };
    const Expected expected[] = {
        {FontFacePreviewRow::Reference, text::FontRasterMode::Bitmap, 0, "Reference"},
        {FontFacePreviewRow::ApproximateSdfLow, text::FontRasterMode::SdfApproximation, 10,
         "ASDF Low (10 px/em)"},
        {FontFacePreviewRow::ApproximateSdfMedium, text::FontRasterMode::SdfApproximation, 20,
         "ASDF Medium (20 px/em)"},
        {FontFacePreviewRow::ApproximateSdfHigh, text::FontRasterMode::SdfApproximation, 30,
         "ASDF High (30 px/em)"},
        {FontFacePreviewRow::SdfLow, text::FontRasterMode::Sdf, 10, "SDF Low (10 px/em)"},
        {FontFacePreviewRow::SdfMedium, text::FontRasterMode::Sdf, 20, "SDF Medium (20 px/em)"},
        {FontFacePreviewRow::SdfHigh, text::FontRasterMode::Sdf, 30, "SDF High (30 px/em)"},
        {FontFacePreviewRow::MsdfLow, text::FontRasterMode::Msdf, 40, "MSDF Low (40 px/em)"},
        {FontFacePreviewRow::MsdfMedium, text::FontRasterMode::Msdf, 50, "MSDF Medium (50 px/em)"},
        {FontFacePreviewRow::MsdfHigh, text::FontRasterMode::Msdf, 60, "MSDF High (60 px/em)"}};
    static_assert(sizeof(expected) / sizeof(expected[0]) == editor::FontFacePreviewRowCount);

    for (const Expected& at : expected) {
        const text::FontFaceRaster raster = editor::FontFacePreviewRaster(at.row, settings);
        CHECK((raster == text::FontFaceRaster{at.mode, at.ppem}));
        CHECK(
            ShowsText(editor::FontFacePreviewRowLabel(at.row, raster.distanceFieldPpem), at.label));
        CHECK(!Text(editor::FontFacePreviewRowMenuText(at.row)).IsEmpty());
        CHECK(!Text(editor::FontFacePreviewRowToolTip(at.row)).IsEmpty());
        // 줄이 고르는 값은 글자 경로가 받는 값이다.
        text::FontDistanceFieldSettings fixed = settings;
        fixed.isFixed = true;
        fixed.fixedRaster = raster;
        CHECK(text::IsValidFontDistanceFieldSettings(fixed));
        CHECK((text::ResolveFontFaceRaster(fixed, {.enabled = false}) == raster));
    }
}

TEST(FontFacePreviewRows_ShownRows) {
    // 근사 셋은 꺼진 채로 연다.
    CHECK(editor::InitialFontFacePreviewRows ==
          (AllRows & ~(FontFacePreviewRowBit(FontFacePreviewRow::ApproximateSdfLow) |
                       FontFacePreviewRowBit(FontFacePreviewRow::ApproximateSdfMedium) |
                       FontFacePreviewRowBit(FontFacePreviewRow::ApproximateSdfHigh))));

    const uint32 chosen = FontFacePreviewRowBit(FontFacePreviewRow::MsdfHigh);
    const uint32 reference = FontFacePreviewRowBit(FontFacePreviewRow::Reference);
    // 셋이 모두 참일 때만 방식을 견준다.
    for (uint32 bits = 0; bits < 8; ++bits) {
        const editor::FontFacePreviewConditions conditions{.isFaceEnabled = (bits & 1) != 0,
                                                           .isProjectEnabled = (bits & 2) != 0,
                                                           .isScalable = (bits & 4) != 0};
        CHECK(conditions.ComparesModes() == (bits == 7));
        CHECK(editor::ShownFontFacePreviewRows(conditions, chosen) ==
              (bits == 7 ? chosen : reference));
        CHECK(editor::ShownFontFacePreviewRows(conditions, 0) == (bits == 7 ? 0u : reference));
    }
}

} // namespace font_face_preview_rows_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
