#pragma once

#include <Base/Types.h>

namespace rocks {

// 광원 iesTexture가 가리키는 로드된 IES profile(TextureLightProfile)의 밝기 값이다(Docs/Design/
// Renderer 32.14.6절 RS9e3 — UE UTextureLightProfile Brightness·TextureMultiplier). World는 에셋을
// 읽지 않으므로 렌더 장면 연결이 쓸 수 있는 profile일 때 채워
// LightComponent::ComputeLightBrightness에 넘긴다. present가 거짓이면 IES 없는 밝기다.
struct LightProfileBrightness {
    bool present = false;
    // candela(UE Brightness — 임포트가 최대 candela로 둔다)다.
    float brightness = 0.0f;
    // texture 값 배율(UE TextureMultiplier — 임포트가 1로 둔다)이다.
    float textureMultiplier = 0.0f;
};

} // namespace rocks
