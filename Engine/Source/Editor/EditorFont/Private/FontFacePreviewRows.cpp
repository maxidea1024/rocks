#include "FontFacePreviewRows.h"

// Docs/Design/Font 17.8절.
namespace rocks::editor {

namespace {

namespace font_face_preview_rows_file {

struct RowInfo {
    text::FontRasterMode mode;
    // 해상도 표의 칸이다(비트맵은 null).
    uint32 text::FontDistanceFieldPpem::* ppem;
    TextLiteral label;
    TextLiteral menu;
    TextLiteral toolTip;
};

using Mode = text::FontRasterMode;
using Ppem = text::FontDistanceFieldPpem;

constexpr RowInfo Rows[] = {
    {Mode::Bitmap, nullptr, Loc("FontFaceEditor.Preview.Reference", "Reference"),
     Loc("FontFaceEditor.PreviewMenu.Reference", "Reference"),
     Loc("FontFaceEditor.PreviewMenu.ReferenceToolTip",
         "Displays the reference render of the preview text")},
    {Mode::SdfApproximation, &Ppem::low, Loc("FontFaceEditor.Preview.ApproximateLow", "ASDF Low"),
     Loc("FontFaceEditor.PreviewMenu.ApproximateLow", "Approximate SDF Low Quality"),
     Loc("FontFaceEditor.PreviewMenu.ApproximateLowToolTip",
         "Displays the preview text with a fast approximation of the low quality single-channel "
         "signed distance field")},
    {Mode::SdfApproximation, &Ppem::medium,
     Loc("FontFaceEditor.Preview.ApproximateMedium", "ASDF Medium"),
     Loc("FontFaceEditor.PreviewMenu.ApproximateMedium", "Approximate SDF Medium Quality"),
     Loc("FontFaceEditor.PreviewMenu.ApproximateMediumToolTip",
         "Displays the preview text with a fast approximation of the medium quality single-channel "
         "signed distance field")},
    {Mode::SdfApproximation, &Ppem::high,
     Loc("FontFaceEditor.Preview.ApproximateHigh", "ASDF High"),
     Loc("FontFaceEditor.PreviewMenu.ApproximateHigh", "Approximate SDF High Quality"),
     Loc("FontFaceEditor.PreviewMenu.ApproximateHighToolTip",
         "Displays the preview text with a fast approximation of the high quality single-channel "
         "signed distance field")},
    {Mode::Sdf, &Ppem::low, Loc("FontFaceEditor.Preview.SdfLow", "SDF Low"),
     Loc("FontFaceEditor.PreviewMenu.SdfLow", "SDF Low Quality"),
     Loc("FontFaceEditor.PreviewMenu.SdfLowToolTip",
         "Displays the preview text with the low quality single-channel signed distance field")},
    {Mode::Sdf, &Ppem::medium, Loc("FontFaceEditor.Preview.SdfMedium", "SDF Medium"),
     Loc("FontFaceEditor.PreviewMenu.SdfMedium", "SDF Medium Quality"),
     Loc("FontFaceEditor.PreviewMenu.SdfMediumToolTip",
         "Displays the preview text with the medium quality single-channel signed distance field")},
    {Mode::Sdf, &Ppem::high, Loc("FontFaceEditor.Preview.SdfHigh", "SDF High"),
     Loc("FontFaceEditor.PreviewMenu.SdfHigh", "SDF High Quality"),
     Loc("FontFaceEditor.PreviewMenu.SdfHighToolTip",
         "Displays the preview text with the high quality single-channel signed distance field")},
    {Mode::Msdf, &Ppem::low, Loc("FontFaceEditor.Preview.MsdfLow", "MSDF Low"),
     Loc("FontFaceEditor.PreviewMenu.MsdfLow", "MSDF Low Quality"),
     Loc("FontFaceEditor.PreviewMenu.MsdfLowToolTip",
         "Displays the preview text with the low quality multi-channel signed distance field")},
    {Mode::Msdf, &Ppem::medium, Loc("FontFaceEditor.Preview.MsdfMedium", "MSDF Medium"),
     Loc("FontFaceEditor.PreviewMenu.MsdfMedium", "MSDF Medium Quality"),
     Loc("FontFaceEditor.PreviewMenu.MsdfMediumToolTip",
         "Displays the preview text with the medium quality multi-channel signed distance field")},
    {Mode::Msdf, &Ppem::high, Loc("FontFaceEditor.Preview.MsdfHigh", "MSDF High"),
     Loc("FontFaceEditor.PreviewMenu.MsdfHigh", "MSDF High Quality"),
     Loc("FontFaceEditor.PreviewMenu.MsdfHighToolTip",
         "Displays the preview text with the high quality multi-channel signed distance field")},
};
static_assert(sizeof(Rows) / sizeof(Rows[0]) == FontFacePreviewRowCount);

constexpr TextLiteral LabelWithSizeText =
    Loc("FontFaceEditor.Preview.LabelWithSize", "{Name} ({Size} px/em)");

const RowInfo& InfoOf(FontFacePreviewRow row) noexcept {
    return Rows[static_cast<usize>(row)];
}

} // namespace font_face_preview_rows_file

} // namespace

using font_face_preview_rows_file::InfoOf;

text::FontFaceRaster
FontFacePreviewRaster(FontFacePreviewRow row,
                      const text::FontDistanceFieldSettings& settings) noexcept {
    const auto& info = InfoOf(row);
    if (info.ppem == nullptr) {
        return {};
    }

    const text::FontDistanceFieldPpem& sizes =
        info.mode == text::FontRasterMode::Msdf ? settings.msdfPpem : settings.sdfPpem;
    return {.mode = info.mode, .distanceFieldPpem = sizes.*info.ppem};
}

Text FontFacePreviewRowLabel(FontFacePreviewRow row, uint32 ppem) noexcept {
    const Text name(InfoOf(row).label);
    return ppem == 0 ? name.Clone()
                     : Text::Format(font_face_preview_rows_file::LabelWithSizeText,
                                    {{"Name", name}, {"Size", Text::Integer(ppem)}});
}

TextLiteral FontFacePreviewRowMenuText(FontFacePreviewRow row) noexcept {
    return InfoOf(row).menu;
}

TextLiteral FontFacePreviewRowToolTip(FontFacePreviewRow row) noexcept {
    return InfoOf(row).toolTip;
}

} // namespace rocks::editor
