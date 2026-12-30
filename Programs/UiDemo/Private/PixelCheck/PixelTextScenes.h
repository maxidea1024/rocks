#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

// 픽셀 비교의 거리장 글자 장면이다(Docs/Design/UiToolkit 49.4절 UO3c — UV6, 49.2절 UO1). 장면은
// 거리장 견본 글꼴(DistanceFieldFont.h — 장면 표 PixelSceneFont::DistanceField)로 글을 넣는다.
// 장면 표는 PixelScenes.cpp에 있다.
namespace rocks::ui {

class FontText;

// 글자 장면의 너비다(다른 장면은 128·256). 비트맵·Msdf 나란히 장면은 큰 행 둘이 들어가게 더 넓다.
inline constexpr uint32 PixelTextSceneWidth = 256;
// 장면마다의 높이다.
inline constexpr uint32 PixelTextModesHeight = 128;
inline constexpr uint32 PixelTextTransformsHeight = 160;
inline constexpr uint32 PixelTextBesideWidth = 288;
inline constexpr uint32 PixelTextBesideHeight = 80;

// Msdf·Sdf·외곽선(Msdf, 두께 2) 행이다. 256×128이다.
Result<SharedPtr<Element>> BuildPixelTextModes(Allocator& allocator, FontText& font) noexcept;

// 배율 층 2배(절반 크기 글자)·15도 회전(가운데 피벗)·기울임 0.3 행이다(모두 Msdf). 256×160이다.
Result<SharedPtr<Element>> BuildPixelTextTransforms(Allocator& allocator, FontText& font) noexcept;

// 같은 face의 비트맵 글자와 Msdf 글자를 작은 크기·큰 크기 두 행에 나란히 둔다. 288×80이다.
Result<SharedPtr<Element>> BuildPixelTextBeside(Allocator& allocator, FontText& font) noexcept;

} // namespace rocks::ui
