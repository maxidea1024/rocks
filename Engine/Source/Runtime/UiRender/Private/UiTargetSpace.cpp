#include "UiTargetSpace.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::ui::detail {

namespace {

// 셰이더 LinearToSrgb(Color/TransferFunctions.rsh)와 같은 구간 식이고 음수는 0으로 본다.
float EncodeChannel(float linear) noexcept {
    return static_cast<float>(
        deterministic::LinearToSrgb(static_cast<double>(math::Max(linear, 0.0f))));
}

} // namespace

LinearColor EncodeForTarget(LinearColor color, graphics::PixelFormat format) noexcept {
    if (!IsGammaTargetFormat(format)) {
        return color;
    }

    return {EncodeChannel(color.r), EncodeChannel(color.g), EncodeChannel(color.b), color.a};
}

} // namespace rocks::ui::detail
