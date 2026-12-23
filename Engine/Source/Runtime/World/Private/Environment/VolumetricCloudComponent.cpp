#include <Base/Compiler.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>
#include <World/SceneComponent.generated.h>
#include <Core/Math/MathUtility.h>
#include <World/ComponentValueChecks.h>
#include <World/Lights/RenderLightScene.h>
#include <World/World.h>

// 볼륨 구름 컴포넌트다(Docs/Design/Renderer 44.5a절 VC1).
namespace rocks {

namespace {

// 범위가 없는 쪽의 끝이다.
constexpr float VolumetricCloudUnbounded = 3.0e38f;

} // namespace

void VolumetricCloudComponent::MarkCloudValuesDirty() noexcept {
    if (renderCloudGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightValuesDirty(SlotHandle{renderCloudIndex_, renderCloudGeneration_});
        }
    }
}

Result<void> VolumetricCloudComponent::AssignChecked(float& field, float value, float minimum,
                                                     float maximum) noexcept {
    if (!math::IsFinite(value) || value < minimum || value > maximum) {
        return component_checks::Invalid();
    }

    return AssignValue(field, value);
}

Result<void> VolumetricCloudComponent::SetLayerBottomAltitude(float kilometers) noexcept {
    return AssignChecked(layerBottomAltitude_, kilometers, -VolumetricCloudUnbounded,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetLayerHeight(float kilometers) noexcept {
    return AssignChecked(layerHeight_, kilometers, MinLayerHeight, VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetTracingStartMaxDistance(float kilometers) noexcept {
    return AssignChecked(tracingStartMaxDistance_, kilometers, MinTracingStartMaxDistance,
                         VolumetricCloudUnbounded);
}

Result<void>
VolumetricCloudComponent::SetTracingStartDistanceFromCamera(float kilometers) noexcept {
    return AssignChecked(tracingStartDistanceFromCamera_, kilometers, 0.0f,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetTracingMaxDistanceMode(
    VolumetricCloudTracingMaxDistanceMode mode) noexcept {
    if (mode != VolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint &&
        mode != VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView) {
        return component_checks::Invalid();
    }

    return AssignValue(tracingMaxDistanceMode_, mode);
}

Result<void> VolumetricCloudComponent::SetTracingMaxDistance(float kilometers) noexcept {
    return AssignChecked(tracingMaxDistance_, kilometers, MinTracingMaxDistance,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetPlanetRadius(float kilometers) noexcept {
    return AssignChecked(planetRadius_, kilometers, MinPlanetRadius, MaxPlanetRadius);
}

Result<void> VolumetricCloudComponent::SetGroundAlbedo(Color albedo) noexcept {
    return AssignValue(groundAlbedo_, albedo);
}

Result<void> VolumetricCloudComponent::SetMaterial(const SoftObjectRef<Object>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    if (material_ == material) {
        return Result<void>::Success();
    }

    if (auto assigned = material_.TryAssign(material); !assigned) {
        return assigned;
    }

    MarkCloudValuesDirty();
    return Result<void>::Success();
}

Result<void>
VolumetricCloudComponent::SetUsePerSampleAtmosphericLightTransmittance(bool use) noexcept {
    return AssignValue(usePerSampleAtmosphericLightTransmittance_, use);
}

Result<void> VolumetricCloudComponent::SetSkyLightCloudBottomOcclusion(float occlusion) noexcept {
    return AssignChecked(skyLightCloudBottomOcclusion_, occlusion, 0.0f, 1.0f);
}

Result<void> VolumetricCloudComponent::SetViewSampleCountScale(float scale) noexcept {
    return AssignChecked(viewSampleCountScale_, scale, MinSampleCountScale,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetReflectionViewSampleCountScale(float scale) noexcept {
    return AssignChecked(reflectionViewSampleCountScale_, scale, MinSampleCountScale,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetShadowViewSampleCountScale(float scale) noexcept {
    return AssignChecked(shadowViewSampleCountScale_, scale, MinSampleCountScale,
                         VolumetricCloudUnbounded);
}

Result<void>
VolumetricCloudComponent::SetShadowReflectionViewSampleCountScale(float scale) noexcept {
    return AssignChecked(shadowReflectionViewSampleCountScale_, scale, MinSampleCountScale,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetShadowTracingDistance(float kilometers) noexcept {
    return AssignChecked(shadowTracingDistance_, kilometers, MinShadowTracingDistance,
                         VolumetricCloudUnbounded);
}

Result<void>
VolumetricCloudComponent::SetStopTracingTransmittanceThreshold(float threshold) noexcept {
    return AssignChecked(stopTracingTransmittanceThreshold_, threshold, 0.0f, 1.0f);
}

Result<void> VolumetricCloudComponent::SetAerialPerspectiveRayleighScatteringStartDistance(
    float kilometers) noexcept {
    return AssignChecked(aerialPerspectiveRayleighScatteringStartDistance_, kilometers, 0.0f,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetAerialPerspectiveRayleighScatteringFadeDistance(
    float kilometers) noexcept {
    return AssignChecked(aerialPerspectiveRayleighScatteringFadeDistance_, kilometers, 0.0f,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetAerialPerspectiveMieScatteringStartDistance(
    float kilometers) noexcept {
    return AssignChecked(aerialPerspectiveMieScatteringStartDistance_, kilometers, 0.0f,
                         VolumetricCloudUnbounded);
}

Result<void>
VolumetricCloudComponent::SetAerialPerspectiveMieScatteringFadeDistance(float kilometers) noexcept {
    return AssignChecked(aerialPerspectiveMieScatteringFadeDistance_, kilometers, 0.0f,
                         VolumetricCloudUnbounded);
}

Result<void> VolumetricCloudComponent::SetHoldout(bool holdout) noexcept {
    return AssignValue(holdout_, holdout);
}

Result<void> VolumetricCloudComponent::SetRenderInMainPass(bool render) noexcept {
    return AssignValue(renderInMainPass_, render);
}

Result<void> VolumetricCloudComponent::SetVisibleInRealTimeSkyCaptures(bool visible) noexcept {
    return AssignValue(visibleInRealTimeSkyCaptures_, visible);
}

Result<void> VolumetricCloudComponent::SetWindVelocity(const Vec3d& velocity) noexcept {
    if (!component_checks::FiniteVector(velocity)) {
        return component_checks::Invalid();
    }

    return AssignValue(windVelocity_, velocity);
}

bool VolumetricCloudComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || SceneComponent::WantsSystemState(kind);
}

Result<void> VolumetricCloudComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return SceneComponent::CreateSystemState(kind);
    }

    // 보이는 구름만 장면에 넣는다(UE ShouldComponentAddToScene).
    RenderLightScene* scene = HasWorld() ? GetWorld().GetRenderLightScene() : nullptr;
    if (scene == nullptr || !IsVisible()) {
        return Result<void>::Success();
    }

    auto added = scene->AddLight(Handle());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    renderCloudIndex_ = added.Value().index;
    renderCloudGeneration_ = added.Value().generation;
    return Result<void>::Success();
}

void VolumetricCloudComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    if (renderCloudGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->RemoveLight(SlotHandle{renderCloudIndex_, renderCloudGeneration_});
        }
    }

    renderCloudIndex_ = 0;
    renderCloudGeneration_ = 0;
}

#if ROCKS_WITH_EDITOR_DATA
AssetId VolumetricCloudComponent::EditorSprite() const noexcept {
    return editor_sprites::VolumetricCloud;
}
#endif

} // namespace rocks
