#include <WorldIntegration/Components/BillboardComponent.h>

#include <Core/Math/MathUtility.h>
#include <World/World.h>

// 카메라를 보는 텍스처 sprite 표시다(Docs/Design/Renderer 39.5e절 RS13d2b — UE
// BillboardComponent.cpp).
namespace rocks {

BillboardComponent::BillboardComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), sprite_(allocator) {
    generateOverlapEvents_ = false;
    InitializeHiddenInGame(true);
    // UE SetUsingAbsoluteScale(true)(BillboardComponent.cpp:280)다.
    InitializeAbsoluteScale(true);
}

Result<void> BillboardComponent::SetSprite(const SoftObjectRef<Texture>& sprite) noexcept {
    if (auto valid = sprite.Validate(); !valid) {
        return valid;
    }

    if (sprite_ == sprite) {
        return Result<void>::Success();
    }

    return sprite_.TryAssign(sprite);
}

Result<void> BillboardComponent::SetUv(float u, float ul, float v, float vl) noexcept {
    const float values[4] = {u, ul, v, vl};
    for (const float value : values) {
        if (!math::IsFinite(value) || value < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Change(u_, u);
    Change(ul_, ul);
    Change(v_, v);
    Change(vl_, vl);
    return Result<void>::Success();
}

Result<void> BillboardComponent::SetScreenSize(float size) noexcept {
    if (!math::IsFinite(size) || !(size > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Change(screenSize_, size);
    return Result<void>::Success();
}

Result<void> BillboardComponent::SetOpacityMaskReference(float reference) noexcept {
    if (!math::IsFinite(reference) || reference < 0.0f || reference > 1.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Change(opacityMaskReference_, reference);
    return Result<void>::Success();
}

bool BillboardComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
}

Result<void> BillboardComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return PrimitiveComponent::CreateSystemState(kind);
    }

    return visualizer_.Create(GetWorld(), Handle(), RenderVisualizerKind::Billboard);
}

void BillboardComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    visualizer_.Destroy(HasWorld() ? &GetWorld() : nullptr);
}

} // namespace rocks
