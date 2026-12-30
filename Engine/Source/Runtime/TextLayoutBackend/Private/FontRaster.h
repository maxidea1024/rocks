#pragma once

#include <Core/Result.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/FontTypes.h>
#include <TextLayout/GlyphRaster.h>
#include <freetype/freetype.h>

// FreeType 글리프 래스터다(Docs/Design/Font 6.5·6.8절 FT2d). FreeTypeBackend.cpp가 크기를 적용한 뒤
// 부른다.
namespace rocks::text::detail {

// 크기를 적용한 face의 글리프를 래스터해 out에 쓴다(UE FSlateFontRenderer::GetRenderData·
// GetRenderDataInternal과 같다). face의 변환은 끝나면 지운다. data는 face의 원본이다 — 읽기 오류로
// 실패한 글리프는 부른 쪽이 알리므로 로그를 남기지 않는다.
Result<void> RasterizeGlyph(FT_Library library, FT_Face face, const FontFaceData& data,
                            FontHinting hinting, const GlyphRasterRequest& request,
                            GlyphBitmap& out) noexcept;

} // namespace rocks::text::detail
