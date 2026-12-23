#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/PostProcess/PostProcessAssets.generated.h>
#include <World/PostProcess/PostProcessSettings.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// CameraComponent다(Docs/Design/EngineRuntime 23.4절, CM0c).
namespace rocks {

Result<void> CameraComponent::SetFieldOfView(double degrees) noexcept {
    if (!math::IsFinite(degrees) || degrees < MinFieldOfView || degrees > MaxFieldOfView) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fieldOfView_ = degrees;
    return Result<void>::Success();
}

Result<void> CameraComponent::SetOrthoWidth(double width) noexcept {
    if (!math::IsFinite(width) || width <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    orthoWidth_ = width;
    return Result<void>::Success();
}

Result<void> CameraComponent::SetAspectRatio(double ratio) noexcept {
    if (!math::IsFinite(ratio) || ratio <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    aspectRatio_ = ratio;
    return Result<void>::Success();
}

Result<void> CameraComponent::SetPostProcess(const PostProcessSettings& settings) noexcept {
    if (!IsValidPostProcessSettings(settings)) {
        return component_checks::Invalid();
    }

    postProcessSettings_ = settings;
    return Result<void>::Success();
}

Result<void> CameraComponent::SetPostProcessAssets(const PostProcessAssets& assets) noexcept {
    if (!assets.IsValid()) {
        return component_checks::Invalid();
    }

    // 에셋 준비(WorldIntegration)는 프레임마다 지금 값을 보므로 따로 알리지 않는다.
    return postProcessAssets_.TryCopyFrom(assets);
}

Result<void> CameraComponent::SetPostProcessBlendWeight(float weight) noexcept {
    if (!math::IsFinite(weight)) {
        return component_checks::Invalid();
    }

    postProcessBlendWeight_ = weight;
    return Result<void>::Success();
}

bool CameraComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || SceneComponent::WantsSystemState(kind);
}

Result<void> CameraComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return SceneComponent::CreateSystemState(kind);
    }

    return HasWorld() ? GetWorld().AddPostProcessSource(Handle()) : Result<void>::Success();
}

void CameraComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    if (HasWorld()) {
        GetWorld().RemovePostProcessSource(Handle());
    }
}

void CameraComponent::GetCameraView(double, CameraViewInfo& out) noexcept {
    // 위치·회전은 Component 월드 Transform이다(분해할 수 없으면 위치만 — 회전은 그대로 둔다).
    auto world = TryWorldTransform();
    if (world) {
        out.location = world.Value().translation;
        out.rotation = world.Value().rotation;
    } else {
        out.location = WorldLocation();
    }

    out.fieldOfView = fieldOfView_;
    out.projection = projection_;
    out.orthoWidth = orthoWidth_;
    out.aspectRatio = aspectRatio_;
    out.constrainAspectRatio = constrainAspectRatio_;
    out.usePawnControlRotation = usePawnControlRotation_;
    if (usePawnControlRotation_ && out.hasControlRotation) {
        out.rotation = out.controlRotation;
    }

    // UE CameraComponent.cpp: 가중치가 있을 때만 설정을 싣는다.
    out.postProcessBlendWeight = postProcessBlendWeight_;
    if (postProcessBlendWeight_ > 0.0f) {
        out.postProcessSettings = postProcessSettings_;
        out.postProcessSource = Handle();
    }
}

} // namespace rocks
