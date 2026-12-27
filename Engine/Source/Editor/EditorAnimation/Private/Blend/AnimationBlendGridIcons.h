#pragma once

#include <Core/Math/Vector2.h>
#include <UiCore/VectorImageKey.h>

// 블렌드 격자 화면의 그림이다(Docs/Design/AnimationBlend 10.5절 —
// Engine/Content/Ui/Icons/AnimationBlend 아래 SVG).
namespace rocks::editor::icons {

// 표본 그림의 크기다(UE KeySize).
inline constexpr Vec2 BlendSampleSize{11.0f, 11.0f};
inline constexpr ui::VectorImageKey BlendSample =
    ui::VectorImageKey::FromPath("AnimationBlend/Sample");
// 미리 보기 점 그림의 크기다(UE PreviewSize).
inline constexpr Vec2 BlendPreviewPointSize{21.0f, 21.0f};
inline constexpr ui::VectorImageKey BlendPreviewPoint =
    ui::VectorImageKey::FromPath("AnimationBlend/PreviewPoint");

inline constexpr ui::VectorImageKey BlendTriangles =
    ui::VectorImageKey::FromPath("AnimationBlend/Triangles");
inline constexpr ui::VectorImageKey BlendNames =
    ui::VectorImageKey::FromPath("AnimationBlend/Names");
inline constexpr ui::VectorImageKey BlendStretch =
    ui::VectorImageKey::FromPath("AnimationBlend/Stretch");
// 표본을 잰 자리로 옮긴다(UE "Icons.ArrowRight").
inline constexpr ui::VectorImageKey BlendMove = ui::VectorImageKey::FromPath("AnimationBlend/Move");

} // namespace rocks::editor::icons
