// 묶음의 component가 함께 쓰는 그리기 설정(Docs/Design/Terrain 16.7절).
#include "TerrainPolyteDrawSettings.h"

#include <Terrain/Components/TerrainComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

TerrainPolyteDrawSettings
TerrainPolyteDrawSettings::Of(const TerrainComponent& component) noexcept {
    TerrainPolyteDrawSettings settings;
    settings.isVisible = component.IsVisible();
    settings.castShadow = component.CastsShadow() && component.CastsDynamicShadow();
    settings.castContactShadow = component.CastsContactShadow();
    settings.castVolumetricTranslucentShadow =
        settings.castShadow && component.CastsVolumetricTranslucentShadow();
    settings.castShadowAsTwoSided = component.CastsShadowAsTwoSided();
    settings.shadowCacheBehavior = component.ShadowCacheBehavior();
    settings.receivesDecals = component.ReceivesDecals();
    settings.holdout = component.IsHoldout();
    settings.renderCustomDepth = component.RendersCustomDepth();
    settings.customDepthStencilWriteMask = component.CustomDepthStencilWriteMask();
    settings.customDepthStencilValue = component.CustomDepthStencilValue();
    settings.maxDrawDistance = component.EffectiveMaxDrawDistance();
    return settings;
}

Result<void> TerrainPolyteDrawSettings::ApplyTo(StaticMeshComponent& mesh) const noexcept {
    mesh.SetCastShadow(castShadow);
    mesh.SetCastDynamicShadow(castShadow);
    mesh.SetCastContactShadow(castContactShadow);
    mesh.SetCastVolumetricTranslucentShadow(castVolumetricTranslucentShadow);
    mesh.SetCastShadowAsTwoSided(castShadowAsTwoSided);
    mesh.SetShadowCacheBehavior(shadowCacheBehavior);
    mesh.SetReceivesDecals(receivesDecals);
    mesh.SetHoldout(holdout);
    mesh.SetRenderCustomDepth(renderCustomDepth);
    if (auto applied = mesh.SetCustomDepthStencilWriteMask(customDepthStencilWriteMask); !applied) {
        return applied;
    }

    return mesh.SetCustomDepthStencilValue(customDepthStencilValue);
}

} // namespace rocks
