// 지형 proxy 렌더 값을 component에 넣기(Docs/Design/Terrain 2.2절 TN2b 세부 — UE
// ULandscapeComponent::UpdatedSharedPropertiesFromActor).
#include <Terrain/Actors/TerrainSharedRenderSettings.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

Result<void> TerrainSharedRenderSettings::ApplyTo(PrimitiveComponent& component) const noexcept {
    component.SetCastShadow(castShadow);
    component.SetCastDynamicShadow(castDynamicShadow);
    component.SetCastStaticShadow(castStaticShadow);
    component.SetCastContactShadow(castContactShadow);
    component.SetCastFarShadow(castFarShadow);
    component.SetCastHiddenShadow(castHiddenShadow);
    component.SetCastShadowAsTwoSided(castShadowAsTwoSided);
    component.SetShadowCacheBehavior(shadowCacheBehavior);
    component.SetAffectDistanceFieldLighting(affectDistanceFieldLighting);
    component.SetAffectDynamicIndirectLighting(affectDynamicIndirectLighting);
    component.SetLightingChannels(lightingChannels);
    component.SetRenderCustomDepth(renderCustomDepth);
    component.SetHoldout(holdout);
    // 검사가 있는 setter 셋은 모두 부르고 첫 오류만 돌려준다.
    const Result<void> applied[] = {
        component.SetCustomDepthStencilWriteMask(customDepthStencilWriteMask),
        component.SetCustomDepthStencilValue(customDepthStencilValue),
        component.SetDesiredMaxDrawDistance(maxDrawDistance),
    };
    for (const Result<void>& result : applied) {
        if (!result) {
            return Result<void>::Failure(result.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
