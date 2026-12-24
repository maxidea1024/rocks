#pragma once

#include <Core/Math/Vector2.h>
#include <UiCore/VectorImageKey.h>

// 값을 정하는 방식의 그림이다(Docs/Design/UiToolkit 53.12.7절 —
// Engine/Content/Ui/Icons/Distribution 아래 SVG, UE NiagaraEditor.DistributionEditor.*).
namespace rocks::ui::icons {

inline constexpr Vec2 DistributionIconSize{20.0f, 20.0f};
inline constexpr VectorImageKey DistributionConstant =
    VectorImageKey::FromPath("Distribution/Constant");
inline constexpr VectorImageKey DistributionConstantPerChannel =
    VectorImageKey::FromPath("Distribution/ConstantPerChannel");
inline constexpr VectorImageKey DistributionConstantColor =
    VectorImageKey::FromPath("Distribution/ConstantColor");
inline constexpr VectorImageKey DistributionRange = VectorImageKey::FromPath("Distribution/Range");
inline constexpr VectorImageKey DistributionRangePerChannel =
    VectorImageKey::FromPath("Distribution/RangePerChannel");
inline constexpr VectorImageKey DistributionRangeColor =
    VectorImageKey::FromPath("Distribution/RangeColor");
inline constexpr VectorImageKey DistributionCurve = VectorImageKey::FromPath("Distribution/Curve");
inline constexpr VectorImageKey DistributionCurvePerChannel =
    VectorImageKey::FromPath("Distribution/CurvePerChannel");
inline constexpr VectorImageKey DistributionGradient =
    VectorImageKey::FromPath("Distribution/Gradient");
inline constexpr VectorImageKey DistributionCustom =
    VectorImageKey::FromPath("Distribution/Custom");

} // namespace rocks::ui::icons
