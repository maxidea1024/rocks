// 지형 proxy 렌더 값을 component에 넣기(Docs/Design/Terrain 2.2절 TN2b 세부 — UE
// ULandscapeComponent::UpdatedSharedPropertiesFromActor).
#include <Terrain/Actors/TerrainSharedRenderSettings.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

Result<void> TerrainSharedRenderSettings::ApplyTo(PrimitiveComponent& component) const noexcept {
    component.SetCastShadow(castShadow);
    component.SetCastDynamicShadow(castDynamicShadow);
    component.SetCastContactShadow(castContactShadow);
    component.SetCastFarShadow(castFarShadow);
    component.SetCastHiddenShadow(castHiddenShadow);
    component.SetCastShadowAsTwoSided(castShadowAsTwoSided);
    component.SetLightingChannels(lightingChannels);
    component.SetRenderCustomDepth(renderCustomDepth);
    if (auto mask = component.SetCustomDepthStencilWriteMask(customDepthStencilWriteMask); !mask) {
        return mask;
    }

    if (auto value = component.SetCustomDepthStencilValue(customDepthStencilValue); !value) {
        return value;
    }

    return component.SetDesiredMaxDrawDistance(maxDrawDistance);
}

} // namespace rocks
