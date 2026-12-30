#include <Base/Compiler.h>
#include <WorldIntegration/Components/BillboardComponent.h>

#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/BillboardComponent.generated.h>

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

    return AssignSprite(sprite);
}

Result<void> BillboardComponent::SetUv(float u, float ul, float v, float vl) noexcept {
    const float values[4] = {u, ul, v, vl};
    for (const float value : values) {
        if (!math::IsFinite(value) || value < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    ChangeField(&BillboardComponent::AssignU, u);
    ChangeField(&BillboardComponent::AssignUl, ul);
    ChangeField(&BillboardComponent::AssignV, v);
    return AssignVl(vl);
}

Result<void> BillboardComponent::SetScreenSize(float size) noexcept {
    if (!math::IsFinite(size) || !(size > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignScreenSize(size);
}

Result<void> BillboardComponent::SetOpacityMaskReference(float reference) noexcept {
    if (!math::IsFinite(reference) || reference < 0.0f || reference > 1.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignOpacityMaskReference(reference);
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

#if ROCKS_WITH_EDITOR_DATA
Result<void> BillboardComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<BillboardComponent>;
    if (field == Type::NotifyId<&BillboardComponent::screenSize_>()) {
        return AssignScreenSize(math::Max(screenSize_, MinScreenSize));
    }

    if (field == Type::NotifyId<&BillboardComponent::u_>()) {
        return AssignU(math::Max(u_, 0.0f));
    }

    if (field == Type::NotifyId<&BillboardComponent::ul_>()) {
        return AssignUl(math::Max(ul_, 0.0f));
    }

    if (field == Type::NotifyId<&BillboardComponent::v_>()) {
        return AssignV(math::Max(v_, 0.0f));
    }

    if (field == Type::NotifyId<&BillboardComponent::vl_>()) {
        return AssignVl(math::Max(vl_, 0.0f));
    }

    if (field == Type::NotifyId<&BillboardComponent::opacityMaskReference_>()) {
        return AssignOpacityMaskReference(math::Clamp(opacityMaskReference_, 0.0f, 1.0f));
    }

    return PrimitiveComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
