#pragma once

#include <Font/FontDistanceFieldSettings.h>
#include <Font/FontEnums.h>
#include <TextLayout/FontDistanceFieldSettings.h>
#include <TextLayout/FontTypes.h>
#include <TextLayout/GlyphGeometry.h>
#include <TextLayout/TextBackend.h>

// 에셋의 설정을 TextLayout의 값으로 바꾼다(Docs/Design/Font 4.1절). 값을 검사하지 않는다. 범위 밖
// 값은 범위 밖 값이 된다(ValidateFontFace).
//
// 사용 예:
//   text::FontFaceDesc desc;
//   desc.hinting = ToTextFont(face.hinting);
//   desc.distanceField = ToTextFont(face.distanceField);
namespace rocks {

class FontFace;

ROCKS_FONT_API text::FontHinting ToTextFont(FontHinting hinting) noexcept;
ROCKS_FONT_API text::FontLayoutMethod ToTextFont(FontLayoutMethod method) noexcept;
ROCKS_FONT_API text::FontRasterMode ToTextFont(FontRasterMode mode) noexcept;
ROCKS_FONT_API text::FontDistanceFieldSettings
ToTextFont(const FontDistanceFieldSettings& settings) noexcept;

// face의 설정과 원본 data로 글자 경로가 여는 face의 기술을 만든다. 에셋을 로드한 쪽
// (FontAssetProvider)과 열어 고치는 쪽(글꼴 편집기 — Docs/Design/Font 17.9절)이 함께 쓰므로 둘의
// 글자가 같다. useLineOverrides가 거짓이면 face의 ascent·descent 재정의를 쓰지 않는다(조합 글꼴의
// enableAscentDescentOverride).
//
//   text::FontFaceDesc desc = MakeFontFaceDesc(face, data, 0, true);
ROCKS_FONT_API text::FontFaceDesc MakeFontFaceDesc(const FontFace& face,
                                                   SharedPtr<const text::FontFaceData> data,
                                                   int32 subFaceIndex,
                                                   bool useLineOverrides) noexcept;

} // namespace rocks
