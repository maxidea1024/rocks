#pragma once

#include <Base/Types.h>
#include <RenderData/RenderLightDesc.h>

namespace rocks {

// 광원 하나의 구운 결과다(Docs/Design/Renderer 30.6.6절 — RenderSceneStaticLighting::FindLight).
struct RenderSceneLightLighting {
    // 지금 쓰는 구운 결과에 이 광원의 유효한 항목이 있다(UE IsPrecomputedLightingValid).
    bool isValid = false;
    // 빛이 라이트맵에 모두 들어 있다(Static으로 구웠다).
    bool hasStaticLighting = false;
    // 구운 그림자 mask의 채널이다. 없으면 음수다.
    int32 shadowMapChannel = render::RenderNoShadowMapChannel;

    bool operator==(const RenderSceneLightLighting&) const noexcept = default;
};

} // namespace rocks
