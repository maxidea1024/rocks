#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <UiCore/VectorImageResolver.h>

namespace rocks::ui {

// 색상환 생성 이미지다(Docs/Design/UiToolkit 25.2절 — UE "ColorWheel.HueValueCircle" 192×192 그림
// 대신). 키 경로·원래 크기(위젯 200×200 전체에 그린다)와 화소 생성 함수다.
inline constexpr StringView ColorWheelImagePath = "ColorPicker/ColorWheel";
inline constexpr VectorImageKey ColorWheelImage = VectorImageKey::FromPath(ColorWheelImagePath);
inline constexpr Vec2 ColorWheelImageSize{200, 200};

// width × height straight alpha sRGB RGBA에 색상환을 그린다. 화소 중심마다 H = atan2(화면 y 아래 —
// 0°가 +X, 시계 방향으로 늘어남), S = 반지름 비율, V = 1을 선형 HSV→RGB로 바꿔 sRGB로 인코딩하고,
// 원 가장자리는 1 px 해석적 덮임률이다. 원 밖 화소도 가장자리 색을 채워(알파 0) 필터링 때 어두운
// 테두리가 생기지 않게 한다. rgba 크기가 width × height × 4가 아니면 아무것도 하지 않는다.
ROCKS_UICORE_API void GenerateColorWheelPixels(uint32 width, uint32 height,
                                               Span<uint8> rgba) noexcept;

} // namespace rocks::ui
