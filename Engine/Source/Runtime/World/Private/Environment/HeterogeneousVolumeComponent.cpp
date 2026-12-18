#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Lights/RenderLightScene.h>
#include <World/World.h>

// 이종 볼륨 컴포넌트다(Docs/Design/Renderer 47.5a절 HV1).
namespace rocks {

Result<void> HeterogeneousVolumeComponent::AssignChecked(float& field, float value, float minimum,
                                                         bool exclusive) noexcept {
    if (!math::IsFinite(value) || value < minimum || (exclusive && value == minimum)) {
        return component_checks::Invalid();
    }

    Change(field, value);
    return Result<void>::Success();
}

Result<void> HeterogeneousVolumeComponent::SetVolumeResolution(const IntVec3& resolution) noexcept {
    if (resolution.x < 1 || resolution.y < 1 || resolution.z < 1) {
        return component_checks::Invalid();
    }

    if (!(volumeResolution_ == resolution)) {
        volumeResolution_ = resolution;
        // bounds가 해상도에서 온다(UE OnSparseVolumeTextureChanged → MarkRenderStateDirty).
        InvalidateBounds();
        MarkRenderStateDirtyIfPresent();
    }

    return Result<void>::Success();
}

Result<void> HeterogeneousVolumeComponent::SetFrameTransform(const Transform& transform) noexcept {
    // 성분 유한·rotation 단위(Transform::IsValid)여야 한다.
    if (!transform.IsValid()) {
        return component_checks::Invalid();
    }

    const bool same = frameTransform_.rotation == transform.rotation &&
                      frameTransform_.translation == transform.translation &&
                      frameTransform_.scale == transform.scale;
    if (!same) {
        frameTransform_ = transform;
        InvalidateBounds();
        MarkRenderStateDirtyIfPresent();
    }

    return Result<void>::Success();
}

Result<void> HeterogeneousVolumeComponent::SetFrame(float frame) noexcept {
    return AssignChecked(frame_, frame, -3.0e38f, false);
}

Result<void> HeterogeneousVolumeComponent::SetFrameRate(float frameRate) noexcept {
    return AssignChecked(frameRate_, frameRate, 0.0f, false);
}

Result<void> HeterogeneousVolumeComponent::SetStartFrame(float frame) noexcept {
    return AssignChecked(startFrame_, frame, -3.0e38f, false);
}

Result<void> HeterogeneousVolumeComponent::SetEndFrame(float frame) noexcept {
    return AssignChecked(endFrame_, frame, -3.0e38f, false);
}

Result<void> HeterogeneousVolumeComponent::SetPlaying(bool playing) noexcept {
    Change(playing_, playing);
    return Result<void>::Success();
}

Result<void> HeterogeneousVolumeComponent::SetLooping(bool looping) noexcept {
    Change(looping_, looping);
    return Result<void>::Success();
}

Result<void> HeterogeneousVolumeComponent::SetStreamingMipBias(float bias) noexcept {
    return AssignChecked(streamingMipBias_, bias, -3.0e38f, false);
}

Result<void> HeterogeneousVolumeComponent::SetIssueBlockingRequests(bool blocking) noexcept {
    Change(issueBlockingRequests_, blocking);
    return Result<void>::Success();
}

Result<void> HeterogeneousVolumeComponent::SetPivotAtCentroid(bool pivot) noexcept {
    if (pivotAtCentroid_ != pivot) {
        pivotAtCentroid_ = pivot;
        InvalidateBounds();
        MarkRenderStateDirtyIfPresent();
    }

    return Result<void>::Success();
}

Result<void> HeterogeneousVolumeComponent::SetStepFactor(float factor) noexcept {
    return AssignChecked(stepFactor_, factor, 0.0f, true);
}

Result<void> HeterogeneousVolumeComponent::SetShadowStepFactor(float factor) noexcept {
    return AssignChecked(shadowStepFactor_, factor, 0.0f, true);
}

Result<void> HeterogeneousVolumeComponent::SetShadowBiasFactor(float factor) noexcept {
    return AssignChecked(shadowBiasFactor_, factor, 0.0f, true);
}

Result<void> HeterogeneousVolumeComponent::SetLightingDownsampleFactor(float factor) noexcept {
    return AssignChecked(lightingDownsampleFactor_, factor, 0.0f, true);
}

Result<void>
HeterogeneousVolumeComponent::SetMaterial(const SoftObjectRef<Object>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    if (material_ == material) {
        return Result<void>::Success();
    }

    if (auto assigned = material_.TryAssign(material); !assigned) {
        return assigned;
    }

    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

bool HeterogeneousVolumeComponent::TryLocalBounds(ComponentBounds& bounds) const noexcept {
    // UE CalcBounds(:371–386): 반 크기 = 해상도 ÷ 2, 중심 = pivot이면 0, 아니면 반 크기를
    // FrameTransform으로 옮긴다(world는 호출자가 곱한다).
    const Vec3d extent(static_cast<double>(volumeResolution_.x) * 0.5,
                       static_cast<double>(volumeResolution_.y) * 0.5,
                       static_cast<double>(volumeResolution_.z) * 0.5);
    ComponentBounds grid;
    grid.origin = pivotAtCentroid_ ? Vec3d(0.0, 0.0, 0.0) : extent;
    grid.boxExtent = extent;
    grid.sphereRadius = extent.Length();
    bounds = TransformComponentBounds(grid, frameTransform_.ToMatrix());
    return true;
}

bool HeterogeneousVolumeComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
}

Result<void> HeterogeneousVolumeComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return PrimitiveComponent::CreateSystemState(kind);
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

    renderVolumeIndex_ = added.Value().index;
    renderVolumeGeneration_ = added.Value().generation;
    return Result<void>::Success();
}

void HeterogeneousVolumeComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    if (renderVolumeGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->RemoveLight(SlotHandle{renderVolumeIndex_, renderVolumeGeneration_});
        }
    }

    renderVolumeIndex_ = 0;
    renderVolumeGeneration_ = 0;
}

void HeterogeneousVolumeComponent::OnTransformUpdated() noexcept {
    PrimitiveComponent::OnTransformUpdated();
    // 변환은 값 교체로 보낸다(UE SendRenderTransform — 47.5a절).
    if (renderVolumeGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightTransformDirty(
                SlotHandle{renderVolumeIndex_, renderVolumeGeneration_});
        }
    }
}

} // namespace rocks
