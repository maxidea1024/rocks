#include <Base/Compiler.h>
#include <WorldIntegration/Components/DrawFrustumComponent.h>

#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/DrawFrustumComponent.generated.h>

// 절두체 선 표시다(Docs/Design/Renderer 39.5e절 RS13d2a — UE DrawFrustumComponent.cpp).
namespace rocks {

namespace {

// 원근 가로 시야각 상한(도 — 180이면 tan이 무한)이다.
constexpr float DrawFrustumMaxAngle = 180.0f;

Result<void> DrawFrustumCheckDistance(float distance) noexcept {
    return math::IsFinite(distance) && distance >= 0.0f
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

DrawFrustumComponent::DrawFrustumComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), texture_(allocator) {
    generateOverlapEvents_ = false;
    InitializeHiddenInGame(true);
}

Result<void> DrawFrustumComponent::SetFrustumAngle(float degrees) noexcept {
    if (!math::IsFinite(degrees) || degrees >= DrawFrustumMaxAngle) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignFrustumAngle(degrees);
}

Result<void> DrawFrustumComponent::SetFrustumAspectRatio(float ratio) noexcept {
    if (!math::IsFinite(ratio) || !(ratio > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignFrustumAspectRatio(ratio);
}

Result<void> DrawFrustumComponent::SetFrustumStartDistance(float distance) noexcept {
    if (auto valid = DrawFrustumCheckDistance(distance); !valid) {
        return valid;
    }

    return AssignFrustumStartDistance(distance);
}

Result<void> DrawFrustumComponent::SetFrustumEndDistance(float distance) noexcept {
    if (auto valid = DrawFrustumCheckDistance(distance); !valid) {
        return valid;
    }

    return AssignFrustumEndDistance(distance);
}

Result<void>
DrawFrustumComponent::SetFrustumTexture(const SoftObjectRef<Texture>& texture) noexcept {
    if (auto valid = texture.Validate(); !valid) {
        return valid;
    }

    return AssignTexture(texture);
}

bool DrawFrustumComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
}

Result<void> DrawFrustumComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return PrimitiveComponent::CreateSystemState(kind);
    }

    return visualizer_.Create(GetWorld(), Handle(), RenderVisualizerKind::DrawFrustum);
}

void DrawFrustumComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    visualizer_.Destroy(HasWorld() ? &GetWorld() : nullptr);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> DrawFrustumComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<DrawFrustumComponent>;
    if (field == Type::NotifyId<&DrawFrustumComponent::frustumAngle_>()) {
        return AssignFrustumAngle(math::Min(frustumAngle_, MaxFrustumAngle));
    }

    if (field == Type::NotifyId<&DrawFrustumComponent::frustumAspectRatio_>()) {
        return AssignFrustumAspectRatio(math::Max(frustumAspectRatio_, MinFrustumAspectRatio));
    }

    if (field == Type::NotifyId<&DrawFrustumComponent::frustumStartDistance_>()) {
        return AssignFrustumStartDistance(math::Max(frustumStartDistance_, 0.0f));
    }

    if (field == Type::NotifyId<&DrawFrustumComponent::frustumEndDistance_>()) {
        return AssignFrustumEndDistance(math::Max(frustumEndDistance_, 0.0f));
    }

    return PrimitiveComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
