#include <WorldIntegration/Physics/SimpleCollisionShapes.h>

#include <Core/Move.h>

#include "SimpleCollisionElements.h"

// 단순 충돌을 원소로 바꾼다(헤더 설명 참고).
namespace rocks {

Result<void> AppendPrimitiveCollisionShapes(const SimpleCollision& collision,
                                            Array<BodyShapeElement>& out) noexcept {
    const usize count = collision.ElementCount() - collision.convexes.Size();
    if (auto reserved = out.TryEnsureCapacity(out.Size() + count); !reserved) {
        return reserved;
    }

    // 용량을 앞에서 잡았으므로 아래 추가는 실패하지 않는다.
    for (const CollisionSphere& sphere : collision.spheres) {
        BodyShapeElement element = BodyShapeElement::Sphere(static_cast<double>(sphere.radius));
        element.center = sphere.center;
        (void)out.TryPushBack(WithShapeFlags(element, sphere));
    }

    for (const CollisionBox& box : collision.boxes) {
        BodyShapeElement element = BodyShapeElement::Box(box.size * 0.5);
        element.center = box.center;
        element.rotation = box.rotation.ToQuaternion();
        (void)out.TryPushBack(WithShapeFlags(element, box));
    }

    // 캡슐 반높이는 반구 포함이다(UE FKSphylElem — Length/2 + Radius).
    for (const CollisionCapsule& capsule : collision.capsules) {
        const double radius = static_cast<double>(capsule.radius);
        BodyShapeElement element =
            BodyShapeElement::Capsule(radius, static_cast<double>(capsule.length) * 0.5 + radius);
        element.center = capsule.center;
        element.rotation = capsule.rotation.ToQuaternion();
        (void)out.TryPushBack(WithShapeFlags(element, capsule));
    }

    // 테이퍼드 캡슐 반높이는 (Length + Radius0 + Radius1)/2다(7.1.21절).
    for (const CollisionTaperedCapsule& tapered : collision.taperedCapsules) {
        const double radius0 = static_cast<double>(tapered.radius0);
        const double radius1 = static_cast<double>(tapered.radius1);
        BodyShapeElement element = BodyShapeElement::TaperedCapsule(
            radius0, radius1, (static_cast<double>(tapered.length) + radius0 + radius1) * 0.5);
        element.center = tapered.center;
        element.rotation = tapered.rotation.ToQuaternion();
        (void)out.TryPushBack(WithShapeFlags(element, tapered));
    }

    // 원기둥(Rocks 추가 — CylinderShape 4.5절 CY2): length는 끝면 사이 전체 길이다.
    for (const CollisionCylinder& cylinder : collision.cylinders) {
        BodyShapeElement element = BodyShapeElement::Cylinder(
            static_cast<double>(cylinder.radius), static_cast<double>(cylinder.length) * 0.5);
        element.center = cylinder.center;
        element.rotation = cylinder.rotation.ToQuaternion();
        (void)out.TryPushBack(WithShapeFlags(element, cylinder));
    }

    return Result<void>::Success();
}

Result<void> AppendConvexCollisionShapes(const SimpleCollision& collision,
                                         Span<const SharedPtr<ConvexHullPoints>> points,
                                         Array<BodyShapeElement>& out) noexcept {
    if (points.Size() != collision.convexes.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const SharedPtr<ConvexHullPoints>& hull : points) {
        if (!hull) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto reserved = out.TryEnsureCapacity(out.Size() + points.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < points.Size(); ++index) {
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(
            WithShapeFlags(BodyShapeElement::Convex(points[index]), collision.convexes[index]));
    }

    return Result<void>::Success();
}

} // namespace rocks
