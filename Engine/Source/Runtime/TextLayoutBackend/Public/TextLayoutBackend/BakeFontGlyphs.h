#pragma once

#include <TextLayout/FontGlyphBaker.h>

namespace rocks::text {

// 글꼴 파일의 글자를 FreeType으로 굽는다(FontGlyphBaker의 구현 — Docs/Design/Font 16.5절). 미리
// 구운 글꼴의 임포터에 넘긴다. InitializeTextLibraries를 부르지 않아도 된다. 부를 때마다
// 라이브러리를 만들고 부수므로 상태가 없고 어느 스레드에서나 부른다. bytes는 부르는 동안만 읽고,
// allocator는 FreeType의 할당에도 쓴다.
//
// 오류: FontBakeProblem의 까닭과 그 코드, pixelHeight가 범위 밖 InvalidArgument, 2GiB를 넘음
// CapacityExceeded, OutOfMemory, sink의 오류. 까닭의 자세한 내용은 Warning 로그로 남긴다.
//
// 사용 예:
//   importers.prebakedFont.SetBaker(&text::BakeFontGlyphs);
ROCKS_TEXTLAYOUTBACKEND_API Result<void>
BakeFontGlyphs(Allocator& allocator, Span<const uint8> bytes, const FontBakeRequest& request,
               FontBakeSink& sink, FontBakeFailure& failure) noexcept;

} // namespace rocks::text
