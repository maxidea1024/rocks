#include <Core/Diagnostics/Log.h>

#include "ClothLog.h"
#include "ClothSolverInternal.h"

// 천을 더할 때 만드는 충돌 형상 목록이다(Docs/Design/ClothSimulation 11.2.3절 — UE
// FClothingSimulationCollider::FLODData::Add, ChaosClothingSimulationCollider.cpp:69–420).
namespace rocks::cloth_solver {

namespace {

// UE SMALL_NUMBER(1.e-8f)·KINDA_SMALL_NUMBER(1.e-4f)를 double 비교에 넓힌 값이다.
constexpr double ClothShapeSphereAxisThreshold = static_cast<double>(1.0e-8f);
constexpr double ClothShapeRadiusThreshold = static_cast<double>(1.0e-4f);
constexpr double ClothShapeScaleTolerance = static_cast<double>(1.0e-4f);

double ClothShapeAbs(double value) noexcept {
    return value < 0.0 ? -value : value;
}

int32 ClothShapeBone(const ClothCollisionData& collision, int32 bone) noexcept {
    return bone >= 0 && static_cast<usize>(bone) < collision.usedBones.Size()
               ? collision.usedBones[static_cast<usize>(bone)]
               : -1;
}

// 캡슐 끝인 구 표시다(UE CapsuleEnds bit 배열 — 연결을 한 번 훑는다). 연결은 검사를 마친 값이다.
Result<void> ClothShapeMarkCapsuleEnds(const ClothCollisionData& collision,
                                       Array<bool>& ends) noexcept {
    if (auto resized = ends.TryResize(collision.spheres.Size()); !resized) {
        return resized;
    }

    for (const ClothCollisionConnection& connection : collision.connections) {
        ends[static_cast<usize>(connection.sphere0)] = true;
        ends[static_cast<usize>(connection.sphere1)] = true;
    }

    return Result<void>::Success();
}

bool ClothShapeValidConnection(const ClothCollisionData& collision,
                               const ClothCollisionConnection& connection) noexcept {
    const usize count = collision.spheres.Size();
    if (connection.sphere0 < 0 || connection.sphere1 < 0 ||
        static_cast<usize>(connection.sphere0) >= count ||
        static_cast<usize>(connection.sphere1) >= count ||
        connection.sphere0 == connection.sphere1) {
        return false;
    }

    return collision.spheres[static_cast<usize>(connection.sphere0)].bone ==
           collision.spheres[static_cast<usize>(connection.sphere1)].bone;
}

// 연결 하나의 구·캡슐·테이퍼드 캡슐 판정이다(UE :145–207).
ClothCollisionShape ClothShapeConnection(const ClothCollisionData& collision,
                                         const ClothCollisionConnection& connection,
                                         double scale) noexcept {
    const ClothCollisionSphere& sphere0 = collision.spheres[static_cast<usize>(connection.sphere0)];
    const ClothCollisionSphere& sphere1 = collision.spheres[static_cast<usize>(connection.sphere1)];
    const Vec3d x0 = sphere0.localPosition * scale;
    const Vec3d x1 = sphere1.localPosition * scale;
    const Vec3d center = (x0 + x1) * 0.5;
    const Vec3d axis = (x1 - x0) * 0.5;
    const double radius0 = static_cast<double>(sphere0.radius) * scale;
    const double radius1 = static_cast<double>(sphere1.radius) * scale;
    const double minRadius = radius0 <= radius1 ? radius0 : radius1;
    const double maxRadius = radius0 <= radius1 ? radius1 : radius0;

    ClothCollisionShape shape;
    shape.bone = ClothShapeBone(collision, sphere0.bone);
    const double axisSquared = (axis.x * axis.x + axis.y * axis.y) + axis.z * axis.z;
    if (axisSquared < ClothShapeSphereAxisThreshold) {
        shape.kind = ClothCollisionShapeKind::Sphere;
        shape.point0 = center;
        shape.radius0 = maxRadius;
    } else if (maxRadius - minRadius < ClothShapeRadiusThreshold) {
        shape.kind = ClothCollisionShapeKind::Capsule;
        shape.point0 = center - axis;
        shape.point1 = center + axis;
        shape.radius0 = maxRadius;
    } else {
        shape.kind = ClothCollisionShapeKind::TaperedCapsule;
        shape.point0 = center - axis;
        shape.point1 = center + axis;
        shape.radius0 = radius0;
        shape.radius1 = radius1;
    }

    StoreClothCollisionShape(shape);
    return shape;
}

} // namespace

Result<void> BuildClothCollisionShapes(const ClothCollisionData& collision, const Vec3d& scale3D,
                                       double solverScale,
                                       Array<ClothCollisionShape>& out) noexcept {
    out.Clear();
    for (const ClothCollisionConnection& connection : collision.connections) {
        if (!ClothShapeValidConnection(collision, connection)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (ClothShapeAbs(scale3D.x - scale3D.y) > ClothShapeScaleTolerance ||
        ClothShapeAbs(scale3D.x - scale3D.z) > ClothShapeScaleTolerance) {
        Log::Warning(LogCloth,
                     "A cloth has a non-uniform component scale; collision shapes use the X "
                     "scale.");
    }

    const double scale = (scale3D.x * collision.rootBoneScale) * (1.0 / solverScale);
    if (auto reserved = out.TryReserve(collision.connections.Size() + collision.spheres.Size() +
                                       collision.boxes.Size());
        !reserved) {
        return reserved;
    }

    // 순서: 캡슐(연결 차례) → 홀로 선 구 → 상자(convex는 CX5d가 상자 앞에 넣는다).
    for (const ClothCollisionConnection& connection : collision.connections) {
        if (auto pushed = out.TryPushBack(ClothShapeConnection(collision, connection, scale));
            !pushed) {
            return pushed;
        }
    }

    Array<bool> capsuleEnds(out.GetAllocator());
    if (auto marked = ClothShapeMarkCapsuleEnds(collision, capsuleEnds); !marked) {
        return marked;
    }

    for (usize index = 0; index < collision.spheres.Size(); ++index) {
        if (capsuleEnds[index]) {
            continue;
        }

        const ClothCollisionSphere& sphere = collision.spheres[index];
        ClothCollisionShape shape;
        shape.kind = ClothCollisionShapeKind::Sphere;
        shape.bone = ClothShapeBone(collision, sphere.bone);
        shape.point0 = sphere.localPosition * scale;
        shape.radius0 = static_cast<double>(sphere.radius) * scale;
        StoreClothCollisionShape(shape);
        if (auto pushed = out.TryPushBack(shape); !pushed) {
            return pushed;
        }
    }

    // 상자 기준 변환 위치에는 배율을 곱하지 않는다(UE :322 그대로).
    for (const ClothCollisionBox& box : collision.boxes) {
        ClothCollisionShape shape;
        shape.kind = ClothCollisionShapeKind::Box;
        shape.bone = ClothShapeBone(collision, box.bone);
        shape.baseTranslation =
            Vec3(static_cast<float>(box.localPosition.x), static_cast<float>(box.localPosition.y),
                 static_cast<float>(box.localPosition.z));
        shape.baseRotation =
            Quat(static_cast<float>(box.localRotation.x), static_cast<float>(box.localRotation.y),
                 static_cast<float>(box.localRotation.z), static_cast<float>(box.localRotation.w));
        const Vec3d half = box.halfExtents * scale;
        shape.point0 = Vec3d(-half.x, -half.y, -half.z);
        shape.point1 = half;
        StoreClothCollisionShape(shape);
        if (auto pushed = out.TryPushBack(shape); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::cloth_solver
