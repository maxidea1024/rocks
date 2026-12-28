#include <Base/Compiler.h>
#include <WorldIntegration/Components/ArrowComponent.h>

#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/ArrowComponent.generated.h>

// 방향 화살표 표시다(Docs/Design/Renderer 39.5e절 RS13d2a — UE ArrowComponent.cpp).
namespace rocks {

ArrowComponent::ArrowComponent(Allocator& allocator) noexcept : PrimitiveComponent(allocator) {
    generateOverlapEvents_ = false;
    InitializeHiddenInGame(true);
}

Result<void> ArrowComponent::SetArrowSize(float size) noexcept {
    if (!math::IsFinite(size) || !(size > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignArrowSize(size);
}

Result<void> ArrowComponent::SetArrowLength(float length) noexcept {
    if (!math::IsFinite(length) || !(length > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignArrowLength(length);
}

Result<void> ArrowComponent::SetScreenSize(float size) noexcept {
    if (!math::IsFinite(size) || !(size > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignScreenSize(size);
}

bool ArrowComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
}

Result<void> ArrowComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return PrimitiveComponent::CreateSystemState(kind);
    }

    return visualizer_.Create(GetWorld(), Handle(), RenderVisualizerKind::Arrow);
}

void ArrowComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    visualizer_.Destroy(HasWorld() ? &GetWorld() : nullptr);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> ArrowComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<ArrowComponent>;
    if (field == Type::NotifyId<&ArrowComponent::arrowSize_>()) {
        return AssignArrowSize(math::Max(arrowSize_, MinArrowScale));
    }

    if (field == Type::NotifyId<&ArrowComponent::arrowLength_>()) {
        return AssignArrowLength(math::Max(arrowLength_, MinArrowScale));
    }

    if (field == Type::NotifyId<&ArrowComponent::screenSize_>()) {
        return AssignScreenSize(math::Max(screenSize_, MinScreenSize));
    }

    return PrimitiveComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
