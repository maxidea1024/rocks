#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Time/GameClock.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/Lights/RenderLightScene.h>
#include <World/World.h>
#include <World/ComponentValueChecks.h>

// decal 컴포넌트다(Docs/Design/EngineRuntime 27.4절, D5).
namespace rocks {

DecalComponent::DecalComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), material_(allocator) {
    // 수명이 있을 때만 Tick한다(27.4절).
    PrimaryTick().tick = true;
    (void)SetTickEnabled(false);
}

void DecalComponent::OnDecalSizeAssigned() noexcept {
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
}

void DecalComponent::SetSortOrder(int32 order) noexcept {
    ChangeField(&DecalComponent::AssignSortOrder, order);
}

Result<void> DecalComponent::SetFadeScreenSize(float size) noexcept {
    if (!math::IsFinite(size)) {
        return component_checks::Invalid();
    }

    return AssignFadeScreenSize(size);
}

Result<void> DecalComponent::SetFadeOut(float startDelay, float duration,
                                        bool destroyOwnerAfterFade) noexcept {
    // UE SetFadeOut(DecalComponent.cpp:318) — r.Decal.FadeDurationScale은 Rocks에 없어 1이다.
    // 합(수명)이 넘쳐도 거부하도록 바꾸기 전에 검사한다.
    if (!math::IsFinite(startDelay) || !math::IsFinite(duration) ||
        !math::IsFinite(startDelay + duration)) {
        return component_checks::Invalid();
    }

    ChangeField(&DecalComponent::AssignFadeStartDelay, startDelay);
    ChangeField(&DecalComponent::AssignFadeDuration, duration);
    ChangeField(&DecalComponent::AssignDestroyOwnerAfterFade, destroyOwnerAfterFade);
    // 값이 같아도 사라지기를 지금부터 다시 센다(UE UpdateDecalFadeOutTime).
    RestartFadeOut();
    return SetLifeSpan(startDelay + duration);
}

Result<void> DecalComponent::SetFadeIn(float startDelay, float duration) noexcept {
    if (!math::IsFinite(startDelay) || !math::IsFinite(duration)) {
        return component_checks::Invalid();
    }

    ChangeField(&DecalComponent::AssignFadeInStartDelay, startDelay);
    ChangeField(&DecalComponent::AssignFadeInDuration, duration);
    // 값이 같아도 나타나기를 지금부터 다시 센다(UE UpdateDecalFadeInTime).
    RestartFadeIn();
    return Result<void>::Success();
}

void DecalComponent::RestartFade(double& spawnTime) noexcept {
    // UE UpdateDecalFadeOutTime·UpdateDecalFadeInTime(RendererScene.cpp:2615–2665).
    if (renderDecalGeneration_ == 0 || !HasWorld()) {
        return;
    }

    spawnTime = GetWorld().Clock().GameTimeSeconds();
    if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
        scene->MarkLightValuesDirty(SlotHandle{renderDecalIndex_, renderDecalGeneration_});
    }
}

void DecalComponent::RestartFadeOut() noexcept {
    RestartFade(fadeOutSpawnTime_);
}

void DecalComponent::RestartFadeIn() noexcept {
    RestartFade(fadeInSpawnTime_);
}

Result<void> DecalComponent::SetDecalSize(const Vec3d& size) noexcept {
    if (!component_checks::FiniteVector(size)) {
        return component_checks::Invalid();
    }

    return AssignDecalSize(size);
}

Result<void> DecalComponent::SetDecalColor(const LinearColor& color) noexcept {
    if (!color.IsFinite()) {
        return component_checks::Invalid();
    }

    return AssignDecalColor(color);
}

Result<void> DecalComponent::SetMaterial(const SoftObjectRef<Object>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    return AssignMaterial(material);
}

Result<void> DecalComponent::SetLifeSpan(float seconds) noexcept {
    // UE SetLifeSpan(:270): 0보다 크면 타이머, 아니면 취소.
    if (!math::IsFinite(seconds)) {
        return component_checks::Invalid();
    }

    remainingLife_ = seconds > 0.0f ? static_cast<double>(seconds) : 0.0;
    return SetTickEnabled(remainingLife_ > 0.0);
}

void DecalComponent::OnStart() noexcept {
    // UE BeginPlay(:507).
    (void)SetLifeSpan(fadeStartDelay_ + fadeDuration_);
}

void DecalComponent::OnTick(const TickContext& context) noexcept {
    if (!(remainingLife_ > 0.0)) {
        return;
    }

    remainingLife_ -= context.deltaSeconds;
    if (remainingLife_ > 0.0) {
        return;
    }

    // UE LifeSpanCallback(:285): 컴포넌트를 파괴하고, fade가 있고 플래그가 켜져 있으면 Actor도.
    remainingLife_ = 0.0;
    (void)SetTickEnabled(false);
    World& world = GetWorld();
    const ObjectHandle owner = GetOwner();
    const bool destroyOwner =
        destroyOwnerAfterFade_ && (fadeDuration_ > 0.0f || fadeStartDelay_ > 0.0f);
    (void)world.DestroyFinishedComponent(Handle());
    // 서버가 살려 둔 Actor는 서버의 데칼이 없앤다.
    if (destroyOwner && !owner.IsNull() && !world.IsActorHeldByServer(owner)) {
        (void)world.DestroyActor(owner);
    }
}

bool DecalComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    // UE CalcBounds(:472): 지역 (0, decalSize, |decalSize|).
    local = ComponentBounds{};
    local.boxExtent = decalSize_;
    local.sphereRadius = decalSize_.Length();
    return true;
}

bool DecalComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || SceneComponent::WantsSystemState(kind);
}

Result<void> DecalComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return SceneComponent::CreateSystemState(kind);
    }

    // 보이는 decal만 장면에 넣는다(UE ShouldComponentAddToScene — UDecalComponent::
    // CreateRenderState_Concurrent).
    RenderLightScene* scene = HasWorld() ? GetWorld().GetRenderLightScene() : nullptr;
    if (scene == nullptr || !IsVisible()) {
        return Result<void>::Success();
    }

    auto added = scene->AddLight(Handle());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    fadeOutSpawnTime_ = GetWorld().Clock().GameTimeSeconds();
    fadeInSpawnTime_ = fadeOutSpawnTime_;
    renderDecalIndex_ = added.Value().index;
    renderDecalGeneration_ = added.Value().generation;
    return Result<void>::Success();
}

void DecalComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    if (renderDecalGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->RemoveLight(SlotHandle{renderDecalIndex_, renderDecalGeneration_});
        }
    }

    renderDecalIndex_ = 0;
    renderDecalGeneration_ = 0;
}

void DecalComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    // 변환은 값 교체로 보낸다(UE SendRenderTransform_Concurrent).
    if (renderDecalGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightTransformDirty(SlotHandle{renderDecalIndex_, renderDecalGeneration_});
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
AssetId DecalComponent::EditorSprite() const noexcept {
    return editor_sprites::DecalActor;
}

Optional<Color> DecalComponent::EditorArrowColor() const noexcept {
    return EditorArrowDefaultColor;
}
#endif

} // namespace rocks
