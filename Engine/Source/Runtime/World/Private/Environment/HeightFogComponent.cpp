#include <Base/Compiler.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/HeightFogSettings.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Lights/RenderLightScene.h>
#include <World/World.h>

// 높이 안개 컴포넌트다(Docs/Design/EngineRuntime 27.3절, D5).
namespace rocks {

Result<void> HeightFogComponent::SetSettings(const HeightFogSettings& settings) noexcept {
    if (!IsValidHeightFogSettings(settings)) {
        return component_checks::Invalid();
    }

    return AssignSettings(settings);
}

bool HeightFogComponent::IsFogVisible() const noexcept {
    // UE AddFogIfNeeded(ExponentialHeightFogComponent.cpp:126).
    const float density = settings_.fogDensity + settings_.secondFogData.fogDensity;
    return density * DensityArtistScale > VisibilityEpsilon &&
           settings_.fogMaxOpacity > VisibilityEpsilon;
}

double HeightFogComponent::FogHeight() const noexcept {
    return WorldLocation().z;
}

double HeightFogComponent::SecondFogHeight() const noexcept {
    return FogHeight() + static_cast<double>(settings_.secondFogData.fogHeightOffset);
}

bool HeightFogComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || SceneComponent::WantsSystemState(kind);
}

Result<void> HeightFogComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return SceneComponent::CreateSystemState(kind);
    }

    // 보이는 안개만 장면에 넣는다(UE AddFogIfNeeded — 밀도·불투명도·가시성).
    RenderLightScene* scene = HasWorld() ? GetWorld().GetRenderLightScene() : nullptr;
    if (scene == nullptr || !IsVisible() || !IsFogVisible()) {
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

void HeightFogComponent::DestroySystemState(SystemStateKind kind) noexcept {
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

void HeightFogComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    // 안개 높이는 월드 Z라 위치가 바뀌면 값을 다시 보낸다.
    if (renderFogGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightValuesDirty(SlotHandle{renderFogIndex_, renderFogGeneration_});
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
AssetId HeightFogComponent::EditorSprite() const noexcept {
    return editor_sprites::HeightFog;
}
#endif

#if ROCKS_WITH_EDITOR_DATA
Result<void> HeightFogComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<HeightFogComponent>;
    if (field == Type::NotifyId<&HeightFogComponent::settings_>()) {
        HeightFogSettings settings = settings_;
        ClampHeightFogSettings(settings);
        return AssignSettings(settings);
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
