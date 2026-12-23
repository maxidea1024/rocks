#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>

#include "BakeShadowTexels.h"

namespace rocks::ignis {

// 할당 하나에서 광원 하나의 면적 그림자다(Docs/Design/Ignis 14.11.8절). texel마다 광원 위의 여러
// 점을 골라 보이는 비율을 구한다.
class BakeAreaShadow {
public:
    // texels는 needsOpenPoints로 만들었다. 인자는 모두 이 객체보다 오래 살아야 한다.
    BakeAreaShadow(const BakeShadowContext& context, const BakeShadowTexels& texels,
                   const BakeLightEmitter& emitter, uint32 sampleCount) noexcept
        : context_(&context), texels_(&texels), emitter_(&emitter), sampleCount_(sampleCount),
          fractions_(context.Memory()) {
    }

    ErrorCode FindVisibility() noexcept;

    // 조금이라도 보이는 texel이 덮은 texel의 0.0005배 이상이고, 보이는 비율이 0.0001을 넘는 texel이
    // 있는지다(UE TextureMapping.cpp:1729).
    bool IsRelevant() const noexcept;

    // 비추는 texel 가운데 아직 값이 없는 칸(BakeShadowNotCovered)에 보이는 비율의 제곱근을 쓴다.
    // gain은 채널의 폭에 맞춘 기울기다(SteepenBakeShadow).
    ErrorCode WriteTo(Array<float>& channel, float gain) const noexcept;

private:
    ErrorCode TraceTile(const BakeTexelRect& tile) noexcept;

    const BakeShadowContext* context_;
    const BakeShadowTexels* texels_;
    const BakeLightEmitter* emitter_;
    uint32 sampleCount_;
    // texel마다의 보이는 비율이다. 비추지 않으면 BakeShadowNotCovered다.
    Array<float> fractions_;
};

} // namespace rocks::ignis
