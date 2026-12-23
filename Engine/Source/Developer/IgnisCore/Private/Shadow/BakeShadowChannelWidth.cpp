#include <IgnisCore/Backend/BakeShadowChannelWidth.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

float BakeShadowChannelWidth(Span<const BakeLight> lights, Span<const BakeShadowLight> shadows,
                             uint32 channel) noexcept {
    float width = 0.0f;
    for (const BakeShadowLight& shadow : shadows) {
        const bool hasWidth = shadow.state == BakeShadowState::DistanceField ||
                              shadow.state == BakeShadowState::AreaShadow;
        if (hasWidth && shadow.channel == channel) {
            width = math::Max(width, lights[shadow.light].uniformPenumbraSize);
        }
    }

    return width > 0.0f ? width : 1.0f;
}

} // namespace rocks::ignis
