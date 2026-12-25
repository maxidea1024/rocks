#include <Collision/CollisionShape.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/ComponentValueChecks.h>

// Shape 컴포넌트다(Docs/Design/EngineRuntime 24.3.6절, D2). 기하·bounds는 끝까지 동작하고 충돌은
// CR16이다.
namespace rocks {

float CapsuleComponent::ScaledCapsuleRadius() const noexcept {
    // UE GetScaledCapsuleRadius: min(scale.x, scale.y)(부호 그대로).
    const Vec3d scale = WorldScale3D();
    return capsuleRadius_ * static_cast<float>(math::Min(scale.x, scale.y));
}

float CapsuleComponent::ScaledCapsuleHalfHeight() const noexcept {
    return capsuleHalfHeight_ * static_cast<float>(WorldScale3D().z);
}

void CapsuleComponent::CalcBoundingCylinder(double& radius, double& halfHeight) const noexcept {
    // UE CalcBoundingCylinder(CapsuleComponent.cpp:110–120): 축 = 회전 × (0, 0, 끝 반구 중심 ×
    // scale.z), 반지름은 max(scale.x, scale.y)(부호 그대로).
    const Vec3d scale = WorldScale3D();
    const double endCapCenter =
        math::Max(static_cast<double>(capsuleHalfHeight_) - capsuleRadius_, 0.0);
    const Vec3d axis = WorldQuaternion().RotateVector(Vec3d(0.0, 0.0, endCapCenter * scale.z));
    const double scaledRadius =
        static_cast<double>(capsuleRadius_) * (scale.x > scale.y ? scale.x : scale.y);
    radius = scaledRadius + math::Sqrt(axis.x * axis.x + axis.y * axis.y);
    halfHeight = scaledRadius + axis.z;
}

Result<void> CapsuleComponent::SetCapsuleSize(float radius, float halfHeight) noexcept {
    if (!component_checks::NonNegative(radius) || !component_checks::NonNegative(halfHeight)) {
        return component_checks::Invalid();
    }

    // UE: 반 높이는 반지름 이상(반구 둘이 들어간다).
    const float raisedHalfHeight = math::Max(halfHeight, radius);
    if (capsuleRadius_ == radius && capsuleHalfHeight_ == raisedHalfHeight) {
        return Result<void>::Success();
    }

    // 두 필드의 Apply가 서로를 넘지 않게 자르므로, 늘 반지름 ≤ 반 높이인 순서로 쓴다: 반지름이 지금
    // 반 높이보다 커지면 반 높이를 먼저 올린다.
    const auto assign = [&]() noexcept {
        if (radius > capsuleHalfHeight_) {
            auto raised = AssignCapsuleHalfHeight(raisedHalfHeight);
            if (!raised) {
                return raised;
            }

            return AssignCapsuleRadius(radius);
        }

        auto narrowed = AssignCapsuleRadius(radius);
        if (!narrowed) {
            return narrowed;
        }

        return AssignCapsuleHalfHeight(raisedHalfHeight);
    };
    const float oldRadius = capsuleRadius_;
    const float oldHalfHeight = capsuleHalfHeight_;
    return ChangeShapeSize(assign, [&]() noexcept {
        return capsuleRadius_ != oldRadius || capsuleHalfHeight_ != oldHalfHeight;
    });
}

void CapsuleComponent::OnCapsuleRadiusAssigned() noexcept {
    capsuleRadius_ = math::Min(capsuleRadius_, capsuleHalfHeight_);
    OnShapeSizeAssigned();
}

void CapsuleComponent::OnCapsuleHalfHeightAssigned() noexcept {
    capsuleHalfHeight_ = math::Max(capsuleHalfHeight_, capsuleRadius_);
    OnShapeSizeAssigned();
}

bool CapsuleComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    const double radius = static_cast<double>(capsuleRadius_);
    const double halfHeight = static_cast<double>(capsuleHalfHeight_);
    local = ComponentBounds{};
    local.boxExtent = Vec3d(radius, radius, halfHeight);
    local.sphereRadius = halfHeight;
    return true;
}

CollisionShape CapsuleComponent::GetCollisionShape(double inflation) const noexcept {
    return CollisionShape::Capsule(static_cast<double>(ScaledCapsuleRadius()),
                                   static_cast<double>(ScaledCapsuleHalfHeight()))
        .Inflate(inflation);
}

Result<VolumeShape> CapsuleComponent::TryWorldVolumeShape() const noexcept {
    // UE 물리 형상(FKSphylElem::GetScaledHalfLength·GetScaledRadius — BodySetup.cpp:2167–2181)과
    // 같다: 반 높이 max(h × |sz|, 0.1), 반지름 clamp(r × max(|sx|, |sy|), 0.1, 반 높이). 컴포넌트
    // bounds(min scale)와 다르다(UE와 같다).
    const Vec3d scale = WorldScale3D();
    const double halfHeight = math::Max(
        static_cast<double>(capsuleHalfHeight_) * math::Abs(scale.z), CapsuleMinimumPhysicsSize);
    const double radius = math::Clamp(static_cast<double>(capsuleRadius_) *
                                          math::Max(math::Abs(scale.x), math::Abs(scale.y)),
                                      CapsuleMinimumPhysicsSize, halfHeight);
    return VolumeShape::TryCapsule(WorldLocation(), WorldQuaternion(), radius, halfHeight);
}

Result<void> CapsuleComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    // 반높이는 반경 이상이다(UE Length = 2·max(HalfHeight − Radius, 0) — 데이터 로드 값도 맞춘다).
    return geometry.Add(BodyShapeElement::Capsule(
        static_cast<double>(capsuleRadius_),
        static_cast<double>(math::Max(capsuleHalfHeight_, capsuleRadius_))));
}

bool CapsuleComponent::IsZeroExtent() const noexcept {
    return capsuleRadius_ == 0.0f && capsuleHalfHeight_ == 0.0f;
}

} // namespace rocks
