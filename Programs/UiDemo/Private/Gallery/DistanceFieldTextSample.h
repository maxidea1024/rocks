#pragma once

#include <TextLayout/CompositeFont.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiRender/VectorImageAtlas.h>

// 거리장 글자 견본 스냅샷이다(Docs/Design/UiToolkit 49.2절 UO1b4). 견본은 제 글꼴(FontText)을 써서
// 갤러리 창의 도구 글꼴과 정책을 건드리지 않는다: 도구 글꼴의 Roboto Regular face를 거리장 설정을
// 켜 Regular로(Msdf), 같은 face를 재정의 표 Msdf → Sdf로 Light에 두고(견본 안에서 Sdf 행은
// Typeface::Light) 정책은 켬·Msdf로 정한다. FontStyle이 조합 글꼴을 고를 수 있게 되면(글꼴 FT3)
// 갤러리 Text 탭 견본으로 옮긴다(49.6절).
namespace rocks::ui::gallery {

// 견본(Msdf, Sdf, 외곽선, 배율 층 2배, 회전 15도, 기울임 0.3)을 Saved/UiDemo/
// Gallery-DistanceFieldText.ppm으로 찍는다. toolFonts는 도구 글꼴 묶음 구성(ToolFontSet::Spec —
// 호출 동안만 읽는다)이고 Regular typeface가 있어야 한다(없으면 NotFound). 글꼴 준비·셰이핑·캡처
// 오류는 그 오류다(원인은 Error로 남긴다). 생성 작업은 캡처 전 FinishPendingDistanceFields가
// 끝낸다.
//
// 사용 예:
//   if (auto captured = CaptureDistanceFieldText(allocator, renderer, icons, fonts.Spec());
//       !captured) { ... }
Result<void> CaptureDistanceFieldText(Allocator& allocator, UiRenderer& renderer,
                                      VectorImageAtlas& icons,
                                      const text::CompositeFontSpec& toolFonts) noexcept;

} // namespace rocks::ui::gallery
