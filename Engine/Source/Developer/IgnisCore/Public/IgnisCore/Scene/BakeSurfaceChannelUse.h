#pragma once

#include <IgnisCore/Scene/BakeBlendMode.h>

namespace rocks {

// 표면에 어떤 채널이 있는지다(Docs/Design/Ignis 14.9.5절 "채널" 테이블).
struct BakeSurfaceChannelUse {
    bool albedo = false;
    bool opacity = false;
    bool transmission = false;
    bool emissive = false;
    bool normal = false;

    constexpr bool HasAny() const noexcept {
        return albedo || opacity || transmission || emissive || normal;
    }

    // removed에 든 채널을 뺀 나머지다.
    constexpr BakeSurfaceChannelUse Without(const BakeSurfaceChannelUse& removed) const noexcept {
        BakeSurfaceChannelUse left;
        left.albedo = albedo && !removed.albedo;
        left.opacity = opacity && !removed.opacity;
        left.transmission = transmission && !removed.transmission;
        left.emissive = emissive && !removed.emissive;
        left.normal = normal && !removed.normal;
        return left;
    }

    friend constexpr bool operator==(const BakeSurfaceChannelUse&,
                                     const BakeSurfaceChannelUse&) noexcept = default;
};

// blend mode와 castShadowAsMasked(유효 MaterialLightBakeSettings)로 있는 채널을 정한다.
// 평가(채우기)와 장면 검사가 이 함수 하나를 쓴다.
// - albedo·normal: Opaque·Masked
// - opacity: Masked와 Modulate가 아닌 Translucent 계열이다. castShadowAsMasked의 alpha test와 하늘
//   capture의 합성(14.12.5절)이 읽는다. Modulate는 castShadowAsMasked일 때만 있다.
// - transmission: Translucent 계열(castShadowAsMasked여도 있다. 직접 그림자가 아닌 광선은 투과색을
//   곱한다 — 결정 IGD81)
// - emissive: 언제나
//
// 예: BakeChannelsOf(BakeBlendMode::Translucent, false) → opacity·transmission·emissive만 참.
constexpr BakeSurfaceChannelUse BakeChannelsOf(BakeBlendMode blendMode,
                                               bool castShadowAsMasked) noexcept {
    const bool masked = blendMode == BakeBlendMode::Masked;
    const bool translucent = IsTranslucentBakeBlend(blendMode);

    BakeSurfaceChannelUse use;
    use.albedo = !translucent;
    use.opacity =
        masked || (translucent && (blendMode != BakeBlendMode::Modulate || castShadowAsMasked));
    use.transmission = translucent;
    use.emissive = true;
    use.normal = !translucent;
    return use;
}

} // namespace rocks
