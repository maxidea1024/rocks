#pragma once

#include <Base/Types.h>

namespace rocks {

// 표면의 blend mode다(Docs/Design/Ignis 14.9.9절). 번호는 RenderData `BlendMode`와 같다 —
// IgnisCore는 RenderData에 기대지 않으므로 값을 따로 두고, 추출(Ignis)이 static_assert로 대조한다.
// 파일에 저장하므로 값은 바꾸지 않는다.
//
// 어떤 채널이 있는지는 BakeChannelsOf(BakeSurfaceChannelUse.h)가 정한다. Opaque·Masked가 아닌
// 나머지가 "Translucent 계열"이다(UE IsTranslucentBlendMode).
enum class BakeBlendMode : uint8 {
    Opaque = 0,
    Masked = 1,
    Translucent = 2,
    Additive = 3,
    Modulate = 4,
    AlphaComposite = 5,
    AlphaHoldout = 6,
    TranslucentColoredTransmittance = 7
};

// Opaque·Masked가 아닌 "Translucent 계열"인지다.
constexpr bool IsTranslucentBakeBlend(BakeBlendMode mode) noexcept {
    return mode != BakeBlendMode::Opaque && mode != BakeBlendMode::Masked;
}

} // namespace rocks
