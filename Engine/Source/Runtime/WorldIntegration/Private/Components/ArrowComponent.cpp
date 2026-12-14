#include <WorldIntegration/Components/ArrowComponent.h>

#include <Core/Math/MathUtility.h>
#include <World/World.h>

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

    Change(arrowSize_, size);
    return Result<void>::Success();
}

Result<void> ArrowComponent::SetArrowLength(float length) noexcept {
    if (!math::IsFinite(length) || !(length > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Change(arrowLength_, length);
    return Result<void>::Success();
}

Result<void> ArrowComponent::SetScreenSize(float size) noexcept {
    if (!math::IsFinite(size) || !(size > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Change(screenSize_, size);
    return Result<void>::Success();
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

} // namespace rocks
