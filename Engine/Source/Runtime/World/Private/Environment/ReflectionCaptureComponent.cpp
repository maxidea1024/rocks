#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/ReflectionCaptureComponent.h>
#include <World/Environment/ReflectionSourceType.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Lights/RenderLightScene.h>
#include <World/World.h>

// 반사 캡처 기반 컴포넌트다(Docs/Design/EngineRuntime 27.6절, D5).
namespace rocks {

Result<void> ReflectionCaptureComponent::SetSourceType(ReflectionSourceType type) noexcept {
    if (static_cast<uint8>(type) > static_cast<uint8>(ReflectionSourceType::SpecifiedCubemap)) {
        return component_checks::Invalid();
    }

    sourceType_ = type;
    MarkCaptureValuesDirty();
    return Result<void>::Success();
}

Result<void> ReflectionCaptureComponent::SetCubemap(const SoftObjectRef<Object>& cubemap) noexcept {
    if (auto valid = cubemap.Validate(); !valid) {
        return valid;
    }

    if (cubemap_ == cubemap) {
        return Result<void>::Success();
    }

    if (auto assigned = cubemap_.TryAssign(cubemap); !assigned) {
        return assigned;
    }

    MarkCaptureValuesDirty();
    return Result<void>::Success();
}

Result<void> ReflectionCaptureComponent::SetSourceCubemapAngle(float degrees) noexcept {
    if (!math::IsFinite(degrees)) {
        return component_checks::Invalid();
    }

    sourceCubemapAngle_ = degrees;
    MarkCaptureValuesDirty();
    return Result<void>::Success();
}

Result<void> ReflectionCaptureComponent::SetBrightness(float brightness) noexcept {
    if (!math::IsFinite(brightness)) {
        return component_checks::Invalid();
    }

    brightness_ = brightness;
    MarkCaptureValuesDirty();
    return Result<void>::Success();
}

Result<void> ReflectionCaptureComponent::SetCaptureOffset(const Vec3d& offset) noexcept {
    if (!component_checks::FiniteVector(offset)) {
        return component_checks::Invalid();
    }

    captureOffset_ = offset;
    MarkCaptureValuesDirty();
    return Result<void>::Success();
}

Result<void>
ReflectionCaptureComponent::SetRuntimeSkylightScale(const LinearColor& scale) noexcept {
    if (!scale.IsFinite()) {
        return component_checks::Invalid();
    }

    runtimeSkylightScale_ = scale;
    MarkCaptureValuesDirty();
    return Result<void>::Success();
}

void ReflectionCaptureComponent::SetFiniteFarPlane(bool finite) noexcept {
    finiteFarPlane_ = finite;
    MarkCaptureValuesDirty();
}

void ReflectionCaptureComponent::SetRuntimeCapture(bool runtime) noexcept {
    runtimeCapture_ = runtime;
    MarkCaptureValuesDirty();
}

bool ReflectionCaptureComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || SceneComponent::WantsSystemState(kind);
}

Result<void> ReflectionCaptureComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return SceneComponent::CreateSystemState(kind);
    }

    // 보이는 capture만 장면에 넣는다(UE OnRegister·bVisible).
    RenderLightScene* scene = HasWorld() ? GetWorld().GetRenderLightScene() : nullptr;
    if (scene == nullptr || !IsVisible()) {
        return Result<void>::Success();
    }

    auto added = scene->AddLight(Handle());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    renderCaptureIndex_ = added.Value().index;
    renderCaptureGeneration_ = added.Value().generation;
    return Result<void>::Success();
}

void ReflectionCaptureComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    if (renderCaptureGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->RemoveLight(SlotHandle{renderCaptureIndex_, renderCaptureGeneration_});
        }
    }

    renderCaptureIndex_ = 0;
    renderCaptureGeneration_ = 0;
}

void ReflectionCaptureComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    // 위치·상자 변환이 셰이딩 값과 capture 시점이라 값 교체로 보낸다(위치가 바뀌면 렌더러가 다시
    // 찍는다).
    MarkCaptureValuesDirty();
}

void ReflectionCaptureComponent::MarkCaptureValuesDirty() noexcept {
    if (renderCaptureGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightValuesDirty(SlotHandle{renderCaptureIndex_, renderCaptureGeneration_});
        }
    }
}

void ReflectionCaptureComponent::RefreshCapture(bool immediate, bool smoothBlend) noexcept {
    if (renderCaptureGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->RefreshReflectionCapture(
                SlotHandle{renderCaptureIndex_, renderCaptureGeneration_}, immediate, smoothBlend);
        }
    }
}

Result<void> ReflectionCaptureComponent::SetMaxViewDistance(float distance) noexcept {
    if (!math::IsFinite(distance)) {
        return component_checks::Invalid();
    }

    maxViewDistance_ = distance;
    MarkCaptureValuesDirty();
    return Result<void>::Success();
}

} // namespace rocks
