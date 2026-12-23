#pragma once

#include <Core/Math/Vector2.h>
#include <UiCore/VectorImageKey.h>

// 곡선 화면의 키와 접선 손잡이 그림이다(Docs/Design/UiToolkit 53.12.4절 —
// Engine/Content/Ui/Icons/CurveEditor 아래 SVG). 보간 방식마다 모양이 다르다.
namespace rocks::ui::icons {

// 키 그림의 크기다(UE KeySize).
inline constexpr Vec2 CurveKeySize{11.0f, 11.0f};
// 접선 손잡이 그림의 크기다(UE TangentSize).
inline constexpr Vec2 CurveHandleSize{9.0f, 9.0f};
inline constexpr VectorImageKey CurveTangentHandle =
    VectorImageKey::FromPath("CurveEditor/TangentHandle");
inline constexpr VectorImageKey CurveKeyConstant =
    VectorImageKey::FromPath("CurveEditor/KeyConstant");
inline constexpr VectorImageKey CurveKeyLinear = VectorImageKey::FromPath("CurveEditor/KeyLinear");
inline constexpr VectorImageKey CurveKeyCubic = VectorImageKey::FromPath("CurveEditor/KeyCubic");

} // namespace rocks::ui::icons
