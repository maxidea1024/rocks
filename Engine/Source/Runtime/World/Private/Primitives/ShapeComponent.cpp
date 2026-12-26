#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/ComponentValueChecks.h>

// Shape 컴포넌트다(Docs/Design/EngineRuntime 24.3.6절, D2). 기하·bounds는 끝까지 동작하고 충돌은
// CR16이다.
namespace rocks {

Result<void> ShapeComponent::SetLineThickness(float thickness) noexcept {
    if (!component_checks::NonNegative(thickness)) {
        return component_checks::Invalid();
    }

    return AssignLineThickness(thickness);
}

void ShapeComponent::OnShapeSizeAssigned() noexcept {
    InvalidateBounds();
    DeferEditEffect(EditEffect::Geometry);
}

void ShapeComponent::RefreshShape() noexcept {
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
}

void ShapeComponent::OnGeometryEdited() noexcept {
    RefreshShape();
    RebuildEditedBody();
    NotifyChildrenShapeChanged();
}

void ShapeComponent::ApplyShapeSize() noexcept {
    RefreshShape();
    UpdateBodyGeometry();
    NotifyChildrenShapeChanged();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> ShapeComponent::SettleEditedField(Guid field) noexcept {
    if (field == GeneratedType<ShapeComponent>::NotifyId<&ShapeComponent::lineThickness_>()) {
        return AssignLineThickness(math::Max(lineThickness_, 0.0f));
    }

    return PrimitiveComponent::SettleEditedField(field);
}
#endif

bool ShapeComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
}

Result<void> ShapeComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return PrimitiveComponent::CreateSystemState(kind);
    }

    return visualizer_.Create(GetWorld(), Handle(), VisualizerKind());
}

void ShapeComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    visualizer_.Destroy(HasWorld() ? &GetWorld() : nullptr);
}

ComponentBounds ShapeComponent::CalcBounds(const Transform& world) const noexcept {
    ComponentBounds local;
    (void)TryLocalBounds(local);
    return TransformComponentBounds(local, world.ToMatrix());
}

Result<double> ShapeComponent::TryDistanceToShape(const Vec3d& point) const noexcept {
    auto shape = TryWorldVolumeShape();
    if (!shape) {
        return Result<double>::Failure(shape.Error());
    }

    return TryDistanceToVolume(shape.Value(), point);
}

} // namespace rocks
