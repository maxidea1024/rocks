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

// 그라데이션 정지점 그림의 크기와, 그 안에서 색을 칠하는 칸이다(UE HandleWidth·HandleHeight).
inline constexpr Vec2 GradientStopSize{13.0f, 16.0f};
inline constexpr Vec2 GradientStopSwatchSize{7.0f, 7.0f};
// 그림 끝(막대에 닿는 쪽의 반대)에서 색 칸까지다.
inline constexpr float GradientStopSwatchInset = 3.0f;
// 아래를 가리킨다(색 줄).
inline constexpr VectorImageKey GradientStopDown =
    VectorImageKey::FromPath("CurveEditor/GradientStopDown");
// 위를 가리킨다(불투명도 줄).
inline constexpr VectorImageKey GradientStopUp =
    VectorImageKey::FromPath("CurveEditor/GradientStopUp");

} // namespace rocks::ui::icons
