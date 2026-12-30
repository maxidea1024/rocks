#include "FreeTypeFaceInfo.h"

namespace rocks::text::detail {

Result<void> ReadFreeTypeFaceInfo(FT_Face face, FontFaceInfo& out) noexcept {
    if (auto family =
            out.family.TryAssign(StringView(face->family_name != nullptr ? face->family_name : ""));
        !family) {
        return family;
    }

    if (auto style =
            out.style.TryAssign(StringView(face->style_name != nullptr ? face->style_name : ""));
        !style) {
        return style;
    }

    out.glyphCount = static_cast<uint32>(face->num_glyphs);
    out.unitsPerEm = face->units_per_EM;
    out.scalable = FT_IS_SCALABLE(face) != 0;
    out.color = FT_HAS_COLOR(face) != 0;
    out.fixedSizeCount = face->num_fixed_sizes;
    out.bold = (face->style_flags & FT_STYLE_FLAG_BOLD) != 0;
    out.italic = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
    return Result<void>::Success();
}

} // namespace rocks::text::detail
