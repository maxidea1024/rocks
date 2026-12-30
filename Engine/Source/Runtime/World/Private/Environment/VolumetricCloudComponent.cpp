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

Result<void> VolumetricCloudComponent::SetLayerBottomAltitude(float kilometers) noexcept {
    if (!math::IsFinite(kilometers)) {
        return component_checks::Invalid();
    }

    return AssignLayerBottomAltitude(kilometers);
}

Result<void> VolumetricCloudComponent::SetLayerHeight(float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, MinLayerHeight, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignLayerHeight(kilometers);
}

Result<void> VolumetricCloudComponent::SetTracingStartMaxDistance(float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, MinTracingStartMaxDistance,
                                   VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignTracingStartMaxDistance(kilometers);
}

Result<void>
VolumetricCloudComponent::SetTracingStartDistanceFromCamera(float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, 0.0f, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignTracingStartDistanceFromCamera(kilometers);
}

Result<void> VolumetricCloudComponent::SetTracingMaxDistanceMode(
    VolumetricCloudTracingMaxDistanceMode mode) noexcept {
    if (mode != VolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint &&
        mode != VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView) {
        return component_checks::Invalid();
    }

    return AssignTracingMaxDistanceMode(mode);
}

Result<void> VolumetricCloudComponent::SetTracingMaxDistance(float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, MinTracingMaxDistance, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignTracingMaxDistance(kilometers);
}

Result<void> VolumetricCloudComponent::SetPlanetRadius(float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, MinPlanetRadius, MaxPlanetRadius)) {
        return component_checks::Invalid();
    }

    return AssignPlanetRadius(kilometers);
}

Result<void> VolumetricCloudComponent::SetGroundAlbedo(Color albedo) noexcept {
    return AssignGroundAlbedo(albedo);
}

Result<void> VolumetricCloudComponent::SetMaterial(const SoftObjectRef<Object>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    return AssignMaterial(material);
}

Result<void>
VolumetricCloudComponent::SetUsePerSampleAtmosphericLightTransmittance(bool use) noexcept {
    return AssignUsePerSampleAtmosphericLightTransmittance(use);
}

Result<void> VolumetricCloudComponent::SetSkyLightCloudBottomOcclusion(float occlusion) noexcept {
    if (!component_checks::InRange(occlusion, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return AssignSkyLightCloudBottomOcclusion(occlusion);
}

Result<void> VolumetricCloudComponent::SetViewSampleCountScale(float scale) noexcept {
    if (!component_checks::InRange(scale, MinSampleCountScale, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignViewSampleCountScale(scale);
}

Result<void> VolumetricCloudComponent::SetReflectionViewSampleCountScale(float scale) noexcept {
    if (!component_checks::InRange(scale, MinSampleCountScale, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignReflectionViewSampleCountScale(scale);
}

Result<void> VolumetricCloudComponent::SetShadowViewSampleCountScale(float scale) noexcept {
    if (!component_checks::InRange(scale, MinSampleCountScale, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignShadowViewSampleCountScale(scale);
}

Result<void>
VolumetricCloudComponent::SetShadowReflectionViewSampleCountScale(float scale) noexcept {
    if (!component_checks::InRange(scale, MinSampleCountScale, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignShadowReflectionViewSampleCountScale(scale);
}

Result<void> VolumetricCloudComponent::SetShadowTracingDistance(float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, MinShadowTracingDistance,
                                   VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignShadowTracingDistance(kilometers);
}

Result<void>
VolumetricCloudComponent::SetStopTracingTransmittanceThreshold(float threshold) noexcept {
    if (!component_checks::InRange(threshold, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return AssignStopTracingTransmittanceThreshold(threshold);
}

Result<void> VolumetricCloudComponent::SetAerialPerspectiveRayleighScatteringStartDistance(
    float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, 0.0f, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignAerialPerspectiveRayleighScatteringStartDistance(kilometers);
}

Result<void> VolumetricCloudComponent::SetAerialPerspectiveRayleighScatteringFadeDistance(
    float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, 0.0f, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignAerialPerspectiveRayleighScatteringFadeDistance(kilometers);
}

Result<void> VolumetricCloudComponent::SetAerialPerspectiveMieScatteringStartDistance(
    float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, 0.0f, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignAerialPerspectiveMieScatteringStartDistance(kilometers);
}

Result<void>
VolumetricCloudComponent::SetAerialPerspectiveMieScatteringFadeDistance(float kilometers) noexcept {
    if (!component_checks::InRange(kilometers, 0.0f, VolumetricCloudUnbounded)) {
        return component_checks::Invalid();
    }

    return AssignAerialPerspectiveMieScatteringFadeDistance(kilometers);
}

Result<void> VolumetricCloudComponent::SetHoldout(bool holdout) noexcept {
    return AssignHoldout(holdout);
}

Result<void> VolumetricCloudComponent::SetRenderInMainPass(bool render) noexcept {
    return AssignRenderInMainPass(render);
}

Result<void> VolumetricCloudComponent::SetVisibleInRealTimeSkyCaptures(bool visible) noexcept {
    return AssignVisibleInRealTimeSkyCaptures(visible);
}

Result<void> VolumetricCloudComponent::SetWindVelocity(const Vec3d& velocity) noexcept {
    if (!component_checks::FiniteVector(velocity)) {
        return component_checks::Invalid();
    }

    return AssignWindVelocity(velocity);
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

#if ROCKS_WITH_EDITOR_DATA
Result<void> VolumetricCloudComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<VolumetricCloudComponent>;
    if (field == Type::NotifyId<&VolumetricCloudComponent::layerHeight_>()) {
        return AssignLayerHeight(math::Max(layerHeight_, MinLayerHeight));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::tracingStartMaxDistance_>()) {
        return AssignTracingStartMaxDistance(
            math::Max(tracingStartMaxDistance_, MinTracingStartMaxDistance));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::tracingStartDistanceFromCamera_>()) {
        return AssignTracingStartDistanceFromCamera(
            math::Max(tracingStartDistanceFromCamera_, 0.0f));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::tracingMaxDistance_>()) {
        return AssignTracingMaxDistance(math::Max(tracingMaxDistance_, MinTracingMaxDistance));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::planetRadius_>()) {
        return AssignPlanetRadius(math::Clamp(planetRadius_, MinPlanetRadius, MaxPlanetRadius));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::skyLightCloudBottomOcclusion_>()) {
        return AssignSkyLightCloudBottomOcclusion(
            math::Clamp(skyLightCloudBottomOcclusion_, 0.0f, 1.0f));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::viewSampleCountScale_>()) {
        return AssignViewSampleCountScale(math::Max(viewSampleCountScale_, MinSampleCountScale));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::reflectionViewSampleCountScale_>()) {
        return AssignReflectionViewSampleCountScale(
            math::Max(reflectionViewSampleCountScale_, MinSampleCountScale));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::shadowViewSampleCountScale_>()) {
        return AssignShadowViewSampleCountScale(
            math::Max(shadowViewSampleCountScale_, MinSampleCountScale));
    }

    if (field ==
        Type::NotifyId<&VolumetricCloudComponent::shadowReflectionViewSampleCountScale_>()) {
        return AssignShadowReflectionViewSampleCountScale(
            math::Max(shadowReflectionViewSampleCountScale_, MinSampleCountScale));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::shadowTracingDistance_>()) {
        return AssignShadowTracingDistance(
            math::Max(shadowTracingDistance_, MinShadowTracingDistance));
    }

    if (field == Type::NotifyId<&VolumetricCloudComponent::stopTracingTransmittanceThreshold_>()) {
        return AssignStopTracingTransmittanceThreshold(
            math::Clamp(stopTracingTransmittanceThreshold_, 0.0f, 1.0f));
    }

    if (field ==
        Type::NotifyId<
            &VolumetricCloudComponent::aerialPerspectiveRayleighScatteringStartDistance_>()) {
        return AssignAerialPerspectiveRayleighScatteringStartDistance(
            math::Max(aerialPerspectiveRayleighScatteringStartDistance_, 0.0f));
    }

    if (field ==
        Type::NotifyId<
            &VolumetricCloudComponent::aerialPerspectiveRayleighScatteringFadeDistance_>()) {
        return AssignAerialPerspectiveRayleighScatteringFadeDistance(
            math::Max(aerialPerspectiveRayleighScatteringFadeDistance_, 0.0f));
    }

    if (field ==
        Type::NotifyId<&VolumetricCloudComponent::aerialPerspectiveMieScatteringStartDistance_>()) {
        return AssignAerialPerspectiveMieScatteringStartDistance(
            math::Max(aerialPerspectiveMieScatteringStartDistance_, 0.0f));
    }

    if (field ==
        Type::NotifyId<&VolumetricCloudComponent::aerialPerspectiveMieScatteringFadeDistance_>()) {
        return AssignAerialPerspectiveMieScatteringFadeDistance(
            math::Max(aerialPerspectiveMieScatteringFadeDistance_, 0.0f));
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
