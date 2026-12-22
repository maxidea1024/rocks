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

// 유한한 값을 [minimum, maximum]으로 잘라 바뀌었으면 넣는다.
Result<void> AssignClamped(float& field, float value, float minimum, float maximum,
                           bool& changed) noexcept {
    if (!math::IsFinite(value)) {
        return component_checks::Invalid();
    }

    const float clamped = math::Clamp(value, minimum, maximum);
    changed = field != clamped;
    field = clamped;
    return Result<void>::Success();
}

constexpr float LocalFogVolumeUnbounded = 3.0e38f;

} // namespace

void LocalFogVolumeComponent::MarkFogValuesDirty() noexcept {
    if (renderFogGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightValuesDirty(SlotHandle{renderFogIndex_, renderFogGeneration_});
        }
    }
}

Result<void> LocalFogVolumeComponent::SetRadialFogExtinction(float value) noexcept {
    bool changed = false;
    auto set = AssignClamped(radialFogExtinction_, value, 0.0f, LocalFogVolumeUnbounded, changed);
    if (set && changed) {
        MarkFogValuesDirty();
    }

    return set;
}

Result<void> LocalFogVolumeComponent::SetHeightFogExtinction(float value) noexcept {
    bool changed = false;
    auto set = AssignClamped(heightFogExtinction_, value, 0.0f, LocalFogVolumeUnbounded, changed);
    if (set && changed) {
        MarkFogValuesDirty();
    }

    return set;
}

Result<void> LocalFogVolumeComponent::SetFogStartDistance(float value) noexcept {
    bool changed = false;
    auto set = AssignClamped(fogStartDistance_, value, 0.0f, LocalFogVolumeUnbounded, changed);
    if (set && changed) {
        MarkFogValuesDirty();
    }

    return set;
}

Result<void> LocalFogVolumeComponent::SetHeightFogFalloff(float value) noexcept {
    bool changed = false;
    auto set = AssignClamped(heightFogFalloff_, value, MinHeightFogFalloff, LocalFogVolumeUnbounded,
                             changed);
    if (set && changed) {
        MarkFogValuesDirty();
    }

    return set;
}

Result<void> LocalFogVolumeComponent::SetHeightFogOffset(float value) noexcept {
    bool changed = false;
    auto set = AssignClamped(heightFogOffset_, value, -LocalFogVolumeUnbounded,
                             LocalFogVolumeUnbounded, changed);
    if (set && changed) {
        MarkFogValuesDirty();
    }

    return set;
}

Result<void> LocalFogVolumeComponent::SetFogPhaseG(float value) noexcept {
    bool changed = false;
    auto set = AssignClamped(fogPhaseG_, value, 0.0f, MaxFogPhaseG, changed);
    if (set && changed) {
        MarkFogValuesDirty();
    }

    return set;
}

Result<void> LocalFogVolumeComponent::SetFogAlbedo(const LinearColor& value) noexcept {
    if (!FiniteColor(value)) {
        return component_checks::Invalid();
    }

    const LinearColor clamped(math::Clamp(value.r, 0.0f, 1.0f), math::Clamp(value.g, 0.0f, 1.0f),
                              math::Clamp(value.b, 0.0f, 1.0f), math::Clamp(value.a, 0.0f, 1.0f));
    if (!(clamped == fogAlbedo_)) {
        fogAlbedo_ = clamped;
        MarkFogValuesDirty();
    }

    return Result<void>::Success();
}

Result<void> LocalFogVolumeComponent::SetFogEmissive(const LinearColor& value) noexcept {
    if (!FiniteColor(value)) {
        return component_checks::Invalid();
    }

    const LinearColor clamped(math::Max(value.r, 0.0f), math::Max(value.g, 0.0f),
                              math::Max(value.b, 0.0f), math::Max(value.a, 0.0f));
    if (!(clamped == fogEmissive_)) {
        fogEmissive_ = clamped;
        MarkFogValuesDirty();
    }

    return Result<void>::Success();
}

void LocalFogVolumeComponent::SetFogSortPriority(int32 value) noexcept {
    const int32 clamped = math::Clamp(value, -MaxFogSortPriority, MaxFogSortPriority);
    if (clamped != fogSortPriority_) {
        fogSortPriority_ = clamped;
        MarkFogValuesDirty();
    }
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

} // namespace rocks
