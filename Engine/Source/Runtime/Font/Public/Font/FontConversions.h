#pragma once

#include <Font/FontDistanceFieldSettings.h>
#include <Font/FontEnums.h>
#include <TextLayout/FontDistanceFieldSettings.h>
#include <TextLayout/FontTypes.h>
#include <TextLayout/GlyphGeometry.h>

// 에셋의 설정을 TextLayout의 값으로 바꾼다(Docs/Design/Font 4.1절). 값을 검사하지 않는다. 범위 밖
// 값은 범위 밖 값이 된다(ValidateFontFace).
//
// 사용 예:
//   text::FontFaceDesc desc;
//   desc.hinting = ToTextFont(face.hinting);
//   desc.distanceField = ToTextFont(face.distanceField);
namespace rocks {

ROCKS_FONT_API text::FontHinting ToTextFont(FontHinting hinting) noexcept;
ROCKS_FONT_API text::FontLayoutMethod ToTextFont(FontLayoutMethod method) noexcept;
ROCKS_FONT_API text::FontRasterMode ToTextFont(FontRasterMode mode) noexcept;
ROCKS_FONT_API text::FontDistanceFieldSettings
ToTextFont(const FontDistanceFieldSettings& settings) noexcept;

} // namespace rocks
