#include <Base/Compiler.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/SkyAtmosphereSettings.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Lights/RenderLightScene.h>
#include <World/World.h>

// 대기 컴포넌트다(Docs/Design/EngineRuntime 27.2절, D5).
namespace rocks {

Result<void> SkyAtmosphereComponent::SetSettings(const SkyAtmosphereSettings& settings) noexcept {
    if (!IsValidSkyAtmosphereSettings(settings)) {
        return component_checks::Invalid();
    }

    // UE setter는 AreDynamicDataChangesAllowed를 본다(SkyAtmosphereComponent.cpp:464).
    if (auto allowed = CheckDynamicDataChange("settings", false); !allowed) {
        return allowed;
    }

    return AssignSettings(settings);
}

Vec3d SkyAtmosphereComponent::PlanetCenterKm() const noexcept {
    // UE SkyAtmosphereCommonData.cpp:166–175.
    const Vec3d component = WorldLocation() * KilometersPerCentimeter;
    const Vec3d belowTop(0.0, 0.0, -static_cast<double>(settings_.bottomRadius));
    switch (settings_.transformMode) {
    case SkyAtmosphereTransformMode::PlanetTopAtComponentTransform:
        return belowTop + component;
    case SkyAtmosphereTransformMode::PlanetCenterAtComponentTransform:
        return component;
    case SkyAtmosphereTransformMode::PlanetTopAtAbsoluteWorldOrigin:
    default:
        return belowTop;
    }
}

bool SkyAtmosphereComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || SceneComponent::WantsSystemState(kind);
}

Result<void> SkyAtmosphereComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return SceneComponent::CreateSystemState(kind);
    }

    // 보이는 대기만 장면에 넣는다(UE SendRenderTransform_Concurrent — ShouldComponentAddToScene·
    // 가시성).
    RenderLightScene* scene = HasWorld() ? GetWorld().GetRenderLightScene() : nullptr;
    if (scene == nullptr || !IsVisible()) {
        return Result<void>::Success();
    }

    auto added = scene->AddLight(Handle());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    renderAtmosphereIndex_ = added.Value().index;
    renderAtmosphereGeneration_ = added.Value().generation;
    return Result<void>::Success();
}

void SkyAtmosphereComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    if (renderAtmosphereGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->RemoveLight(SlotHandle{renderAtmosphereIndex_, renderAtmosphereGeneration_});
        }
    }

    renderAtmosphereIndex_ = 0;
    renderAtmosphereGeneration_ = 0;
}

void SkyAtmosphereComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    // 행성 중심이 컴포넌트 위치를 따를 수 있어(변환 방식) 위치가 바뀌면 값을 다시 보낸다.
    if (renderAtmosphereGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightValuesDirty(
                SlotHandle{renderAtmosphereIndex_, renderAtmosphereGeneration_});
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
AssetId SkyAtmosphereComponent::EditorSprite() const noexcept {
    return editor_sprites::SkyAtmosphere;
}
#endif

#if ROCKS_WITH_EDITOR_DATA
Result<void> SkyAtmosphereComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<SkyAtmosphereComponent>;
    if (field == Type::NotifyId<&SkyAtmosphereComponent::settings_>()) {
        SkyAtmosphereSettings settings = settings_;
        ClampSkyAtmosphereSettings(settings);
        return AssignSettings(settings);
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
