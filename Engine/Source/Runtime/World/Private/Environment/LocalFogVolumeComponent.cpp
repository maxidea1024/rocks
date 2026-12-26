#include <Base/Compiler.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/LocalFogVolumeComponent.generated.h>
#include <World/Environment/LocalFogVolumeComponent.h>
#include <World/SceneComponent.generated.h>
#include <Core/Math/MathUtility.h>
#include <World/ComponentValueChecks.h>
#include <World/Lights/RenderLightScene.h>
#include <World/World.h>

// 지역 안개 볼륨 컴포넌트다(Docs/Design/Renderer 40.5e절 LFV1, ComponentCatalog CM11).
namespace rocks {

namespace {

bool FiniteColor(const LinearColor& color) noexcept {
    return math::IsFinite(color.r) && math::IsFinite(color.g) && math::IsFinite(color.b) &&
           math::IsFinite(color.a);
}

constexpr float LocalFogVolumeUnbounded = 3.0e38f;

// 성분마다 [0, maximum]으로 자른다.
LinearColor ClampedFogColor(const LinearColor& color, float maximum) noexcept {
    return LinearColor(math::Clamp(color.r, 0.0f, maximum), math::Clamp(color.g, 0.0f, maximum),
                       math::Clamp(color.b, 0.0f, maximum), math::Clamp(color.a, 0.0f, maximum));
}

} // namespace

void LocalFogVolumeComponent::MarkFogValuesDirty() noexcept {
    if (renderFogGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightValuesDirty(SlotHandle{renderFogIndex_, renderFogGeneration_});
        }
    }
}

Result<void> LocalFogVolumeComponent::SetRadialFogExtinction(float value) noexcept {
    if (!math::IsFinite(value)) {
        return component_checks::Invalid();
    }

    return AssignRadialFogExtinction(math::Clamp(value, 0.0f, LocalFogVolumeUnbounded));
}

Result<void> LocalFogVolumeComponent::SetHeightFogExtinction(float value) noexcept {
    if (!math::IsFinite(value)) {
        return component_checks::Invalid();
    }

    return AssignHeightFogExtinction(math::Clamp(value, 0.0f, LocalFogVolumeUnbounded));
}

Result<void> LocalFogVolumeComponent::SetFogStartDistance(float value) noexcept {
    if (!math::IsFinite(value)) {
        return component_checks::Invalid();
    }

    return AssignFogStartDistance(math::Clamp(value, 0.0f, LocalFogVolumeUnbounded));
}

Result<void> LocalFogVolumeComponent::SetHeightFogFalloff(float value) noexcept {
    if (!math::IsFinite(value)) {
        return component_checks::Invalid();
    }

    return AssignHeightFogFalloff(math::Clamp(value, MinHeightFogFalloff, LocalFogVolumeUnbounded));
}

Result<void> LocalFogVolumeComponent::SetHeightFogOffset(float value) noexcept {
    if (!math::IsFinite(value)) {
        return component_checks::Invalid();
    }

    return AssignHeightFogOffset(
        math::Clamp(value, -LocalFogVolumeUnbounded, LocalFogVolumeUnbounded));
}

Result<void> LocalFogVolumeComponent::SetFogPhaseG(float value) noexcept {
    if (!math::IsFinite(value)) {
        return component_checks::Invalid();
    }

    return AssignFogPhaseG(math::Clamp(value, 0.0f, MaxFogPhaseG));
}

Result<void> LocalFogVolumeComponent::SetFogAlbedo(const LinearColor& value) noexcept {
    if (!FiniteColor(value)) {
        return component_checks::Invalid();
    }

    return AssignFogAlbedo(ClampedFogColor(value, 1.0f));
}

Result<void> LocalFogVolumeComponent::SetFogEmissive(const LinearColor& value) noexcept {
    if (!FiniteColor(value)) {
        return component_checks::Invalid();
    }

    return AssignFogEmissive(ClampedFogColor(value, LocalFogVolumeUnbounded));
}

void LocalFogVolumeComponent::SetFogSortPriority(int32 value) noexcept {
    const int32 clamped = math::Clamp(value, -MaxFogSortPriority, MaxFogSortPriority);
    ChangeField(&LocalFogVolumeComponent::AssignFogSortPriority, clamped);
}

double LocalFogVolumeComponent::FogRadius() const noexcept {
    const Vec3d scale = WorldScale3D();
    const double largest =
        math::Max(math::Abs(scale.x), math::Max(math::Abs(scale.y), math::Abs(scale.z)));
    return BaseVolumeRadius * largest;
}

bool LocalFogVolumeComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || SceneComponent::WantsSystemState(kind);
}

Result<void> LocalFogVolumeComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return SceneComponent::CreateSystemState(kind);
    }

    // 보이는 볼륨만 장면에 넣는다(UE ShouldComponentAddToScene).
    RenderLightScene* scene = HasWorld() ? GetWorld().GetRenderLightScene() : nullptr;
    if (scene == nullptr || !IsVisible()) {
        return Result<void>::Success();
    }

    auto added = scene->AddLight(Handle());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    renderFogIndex_ = added.Value().index;
    renderFogGeneration_ = added.Value().generation;
    return Result<void>::Success();
}

void LocalFogVolumeComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    if (renderFogGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->RemoveLight(SlotHandle{renderFogIndex_, renderFogGeneration_});
        }
    }

    renderFogIndex_ = 0;
    renderFogGeneration_ = 0;
}

void LocalFogVolumeComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    // 중심·회전·반경이 변환에서 온다(UE SendRenderTransform).
    MarkFogValuesDirty();
}

#if ROCKS_WITH_EDITOR_DATA
AssetId LocalFogVolumeComponent::EditorSprite() const noexcept {
    return editor_sprites::HeightFog;
}
#endif

#if ROCKS_WITH_EDITOR_DATA
Result<void> LocalFogVolumeComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<LocalFogVolumeComponent>;
    if (field == Type::NotifyId<&LocalFogVolumeComponent::radialFogExtinction_>()) {
        return AssignRadialFogExtinction(math::Max(radialFogExtinction_, 0.0f));
    }

    if (field == Type::NotifyId<&LocalFogVolumeComponent::heightFogExtinction_>()) {
        return AssignHeightFogExtinction(math::Max(heightFogExtinction_, 0.0f));
    }

    if (field == Type::NotifyId<&LocalFogVolumeComponent::fogStartDistance_>()) {
        return AssignFogStartDistance(math::Max(fogStartDistance_, 0.0f));
    }

    if (field == Type::NotifyId<&LocalFogVolumeComponent::heightFogFalloff_>()) {
        return AssignHeightFogFalloff(math::Max(heightFogFalloff_, MinHeightFogFalloff));
    }

    if (field == Type::NotifyId<&LocalFogVolumeComponent::fogPhaseG_>()) {
        return AssignFogPhaseG(math::Clamp(fogPhaseG_, 0.0f, MaxFogPhaseG));
    }

    if (field == Type::NotifyId<&LocalFogVolumeComponent::fogAlbedo_>()) {
        return AssignFogAlbedo(ClampedFogColor(fogAlbedo_, 1.0f));
    }

    if (field == Type::NotifyId<&LocalFogVolumeComponent::fogEmissive_>()) {
        return AssignFogEmissive(ClampedFogColor(fogEmissive_, LocalFogVolumeUnbounded));
    }

    if (field == Type::NotifyId<&LocalFogVolumeComponent::fogSortPriority_>()) {
        return AssignFogSortPriority(
            math::Clamp(fogSortPriority_, -MaxFogSortPriority, MaxFogSortPriority));
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
