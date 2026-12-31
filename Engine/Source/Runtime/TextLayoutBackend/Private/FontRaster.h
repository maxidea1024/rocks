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

// FT_Render_Glyph가 만든 비트맵을 out에 옮긴다: 화소, 내용(Alpha나 Color), 크기, bearing이다. 회색
// 범위는 0–255로 늘린다. scale이 1보다 작으면 평균으로 줄인다(큰 strike를 쓸 때 — UE
// ResizeFontBitmap). 실행 중의 래스터와 미리 굽기(BakeFontGlyphs)가 함께 쓴다. 오류: OutOfMemory.
Result<void> ReadRenderedGlyph(FT_Library library, FT_GlyphSlot slot, float scale,
                               GlyphBitmap& out) noexcept;

} // namespace rocks::text::detail
