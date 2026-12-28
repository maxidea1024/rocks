#include "SimpleCollisionElements.h"

#include <WorldIntegration/Physics/SimpleShapeElements.h>

namespace rocks {

BodyShapeElement MakeBodyShapeElement(const CollisionSphere& shape) noexcept {
    BodyShapeElement element = BodyShapeElement::Sphere(static_cast<double>(shape.radius));
    element.center = shape.center;
    return WithShapeFlags(element, shape);
}

BodyShapeElement MakeBodyShapeElement(const CollisionBox& shape) noexcept {
    BodyShapeElement element = BodyShapeElement::Box(shape.size * 0.5);
    element.center = shape.center;
    element.rotation = shape.rotation.ToQuaternion();
    return WithShapeFlags(element, shape);
}

BodyShapeElement MakeBodyShapeElement(const CollisionCapsule& shape) noexcept {
    // 캡슐 반높이는 반구 포함이다(UE FKSphylElem — Length/2 + Radius).
    const double radius = static_cast<double>(shape.radius);
    BodyShapeElement element =
        BodyShapeElement::Capsule(radius, static_cast<double>(shape.length) * 0.5 + radius);
    element.center = shape.center;
    element.rotation = shape.rotation.ToQuaternion();
    return WithShapeFlags(element, shape);
}

BodyShapeElement MakeBodyShapeElement(const CollisionTaperedCapsule& shape) noexcept {
    // 테이퍼드 캡슐 반높이는 (Length + Radius0 + Radius1)/2다(PhysicsModule 7.1.21절).
    const double radius0 = static_cast<double>(shape.radius0);
    const double radius1 = static_cast<double>(shape.radius1);
    BodyShapeElement element = BodyShapeElement::TaperedCapsule(
        radius0, radius1, (static_cast<double>(shape.length) + radius0 + radius1) * 0.5);
    element.center = shape.center;
    element.rotation = shape.rotation.ToQuaternion();
    return WithShapeFlags(element, shape);
}

BodyShapeElement MakeBodyShapeElement(const CollisionCylinder& shape) noexcept {
    // 원기둥(Rocks 추가 — CylinderShape 4.5절 CY2): length는 끝면 사이 전체 길이다.
    BodyShapeElement element = BodyShapeElement::Cylinder(static_cast<double>(shape.radius),
                                                          static_cast<double>(shape.length) * 0.5);
    element.center = shape.center;
    element.rotation = shape.rotation.ToQuaternion();
    return WithShapeFlags(element, shape);
}

} // namespace rocks
