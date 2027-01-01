#pragma once

#include <Core/Result.h>
#include <World/Lights/LightingChannels.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/Primitives/ShadowCacheBehavior.h>

namespace rocks {

class PrimitiveComponent;

// 지형 proxy가 자기 component에 넣는 렌더 값 묶음이다(Docs/Design/Terrain 2.2절 TN2b 세부 — UE
// ULandscapeComponent::UpdatedSharedPropertiesFromActor, L/Private/Landscape.cpp:1327–1351).
// TerrainProxy::SharedRenderSettings가 채우고 ApplyTo가 PrimitiveComponent의 같은 값에 넣는다.
// 리플렉션 밖 값 형식이다(World::With 범위 밖으로 값을 옮기려고 쓴다).
//
// 사용 예:
//   auto settings = world.With<TerrainProxy>(owner, [](TerrainProxy& proxy) noexcept {
//       return proxy.SharedRenderSettings();
//   });
//   if (settings) { (void)settings.Value().ApplyTo(component); }
struct ROCKS_TERRAIN_API TerrainSharedRenderSettings {
    bool castShadow = true;
    bool castDynamicShadow = true;
    bool castStaticShadow = true;
    bool castContactShadow = true;
    bool castFarShadow = true;
    bool castHiddenShadow = false;
    bool castShadowAsTwoSided = false;
    ShadowCacheBehavior shadowCacheBehavior = ShadowCacheBehavior::Auto;
    bool affectDistanceFieldLighting = true;
    bool affectDynamicIndirectLighting = true;
    LightingChannels lightingChannels{};
    bool renderCustomDepth = false;
    RendererStencilMask customDepthStencilWriteMask = RendererStencilMask::Default;
    int32 customDepthStencilValue = 0;
    float maxDrawDistance = 0.0f;
    bool holdout = false;

    // component에 값을 모두 넣는다(maxDrawDistance는 desiredMaxDrawDistance — UE SetCullDistance).
    // 한 setter가 거부해도 나머지는 넣고 첫 오류를 돌려준다(UE는 대입이라 실패가 없다 — 거부된 값만
    // component의 이전 값이 남는다). 오류: PrimitiveComponent setter의 오류(custom depth stencil 값
    // 0–255 밖·알 수 없는 mask·음수나 비유한 거리 — InvalidArgument).
    Result<void> ApplyTo(PrimitiveComponent& component) const noexcept;
};

} // namespace rocks
