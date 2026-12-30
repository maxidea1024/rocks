#pragma once

#include <TextLayout/CompositeFont.h>
#include <UiCore/Styles/Typeface.h>

// 거리장 글자 견본 글꼴이다(Docs/Design/UiToolkit 49.2절 UO1b4·49.4절 UO3c). 갤러리 견본
// 스냅샷과 픽셀 비교 장면이 함께 쓴다. 도구 글꼴의 Roboto Regular face 하나를 세 typeface로 둔다:
// 거리장 설정을 켠 Msdf, 같은 face를 재정의 표 Msdf → Sdf로 바꾼 Sdf, 거리장 설정이 없는
// 비트맵. 정책은 켬·Msdf다(거리장 설정이 켜진 face만 거리장이다).
namespace rocks::ui {

class FontText;

// 견본 글꼴의 typeface다. FontStyle이 조합 글꼴을 고를 수 있게 되면(글꼴 FT3) 견본 조합 글꼴의
// 이름 있는 typeface로 바꾼다.
inline constexpr Typeface DistanceFieldMsdfTypeface = Typeface::Regular;
inline constexpr Typeface DistanceFieldSdfTypeface = Typeface::Light;
inline constexpr Typeface DistanceFieldBitmapTypeface = Typeface::Medium;

// font(아직 초기화하지 않은 FontText)를 견본 글꼴로 초기화하고 정책을 켬·Msdf로 정한다.
// toolFonts는 도구 글꼴 묶음 구성(ToolFontSet::Spec — 호출 동안만 읽는다)이고 Regular typeface가
// 있어야 한다(없으면 Error를 남기고 NotFound). backend 생성·FontText 초기화 오류는 그 오류다.
// font로 글을 넣은 요소는 font보다 먼저 놓아야 한다(글리프 source가 글꼴을 가리킨다).
//
// 사용 예:
//   FontText font(allocator, renderer);
//   if (auto ready = InitializeDistanceFieldFont(allocator, font, fonts.Spec()); !ready) { ... }
Result<void> InitializeDistanceFieldFont(Allocator& allocator, FontText& font,
                                         const text::CompositeFontSpec& toolFonts) noexcept;

} // namespace rocks::ui
