#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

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
// UE FPlane::Normalize 문턱(UE_SMALL_NUMBER — double 비교)과 convex 최소 점·면 수다.
constexpr double ClothShapePlaneNormalizeThreshold = static_cast<double>(1.0e-8f);
constexpr usize ClothShapeConvexMinimum = 4;
constexpr usize ClothShapeFaceIndexMinimum = 3;
// 외부 상자 회전의 단위 허용치다(Transform::IsValid 기본값과 같다 — 11.7.1절).
constexpr double ClothExternalRotationTolerance = 1.0e-4;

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

// boneless(외부 목록 — 11.7.1절)면 두 구의 body를 비교하지 않는다.
bool ClothShapeValidConnection(const ClothCollisionData& collision,
                               const ClothCollisionConnection& connection, bool boneless) noexcept {
    const usize count = collision.spheres.Size();
    if (connection.sphere0 < 0 || connection.sphere1 < 0 ||
        static_cast<usize>(connection.sphere0) >= count ||
        static_cast<usize>(connection.sphere1) >= count ||
        connection.sphere0 == connection.sphere1) {
        return false;
    }

    return boneless || collision.spheres[static_cast<usize>(connection.sphere0)].bone ==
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

// 면 정점 번호 구간이 쓸 만한가(Rocks 보강 — 11.5.9절 2): 3개 이상이고 모두 표면 점 안이다.
bool ClothShapeFaceIndicesValid(const ClothCollisionConvex& convex,
                                const ClothCollisionConvexFace& face) noexcept {
    const usize first = face.firstIndex;
    const usize count = face.indexCount;
    if (count < ClothShapeFaceIndexMinimum || first > convex.faceIndices.Size() ||
        count > convex.faceIndices.Size() - first) {
        return false;
    }

    for (usize index = first; index < first + count; ++index) {
        const int32 vertex = convex.faceIndices[index];
        if (vertex < 0 || static_cast<usize>(vertex) >= convex.surfacePoints.Size()) {
            return false;
        }
    }

    return true;
}

// 11.5.9절: convex 원천을 solver convex로 만든다(UE FLODData::Add :240–313). 평면 점은
// (n_f × float(w)) × float(scale)이고 표면 점은 배율 없이 float다. 무효면 Warning을 남기고
// 거짓이다.
Result<bool> ClothShapeConvex(const ClothCollisionConvex& convex, double scale,
                              cloth_convex::ClothConvexFaces& out) noexcept {
    const usize pointCount = convex.surfacePoints.Size();
    const usize faceCount = convex.faces.Size();
    if (pointCount < ClothShapeConvexMinimum) {
        Log::Warning(LogCloth, "Invalid convex collision: not enough surface points.");
    } else if (faceCount < ClothShapeConvexMinimum) {
        Log::Warning(LogCloth, "Invalid convex collision: not enough faces.");
    } else {
        const float scalef = static_cast<float>(scale);
        for (const ClothCollisionConvexFace& face : convex.faces) {
            // UE FPlane::Normalize: 제곱합 > 1e-8이면 법선과 w에 InvSqrt를 곱한다.
            const double squareSum = face.normal.x * face.normal.x + face.normal.y * face.normal.y +
                                     face.normal.z * face.normal.z;
            if (!(squareSum > ClothShapePlaneNormalizeThreshold)) {
                Log::Warning(LogCloth, "Invalid convex collision: bad plane normal.");
                break;
            }

            if (face.indexCount == 0) {
                Log::Warning(LogCloth,
                             "Invalid convex collision: no face indices, this asset might "
                             "be using a deprecated Apex collision shape.");
                break;
            }

            if (!ClothShapeFaceIndicesValid(convex, face)) {
                Log::Warning(LogCloth, "Invalid convex collision: bad face indices.");
                break;
            }

            const double inverse = 1.0 / math::Sqrt(squareSum);
            const Vec3 normal(static_cast<float>(face.normal.x * inverse),
                              static_cast<float>(face.normal.y * inverse),
                              static_cast<float>(face.normal.z * inverse));
            const float w = static_cast<float>(face.w * inverse);
            cloth_convex::ClothConvexPlane plane;
            plane.normal = normal;
            plane.point =
                Vec3((normal.x * w) * scalef, (normal.y * w) * scalef, (normal.z * w) * scalef);
            if (auto pushed = out.planes.TryPushBack(plane); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            auto indices = out.faces.TryEmplaceBack(out.faces.GetAllocator());
            if (!indices) {
                return Result<bool>::Failure(indices.Error());
            }

            if (auto appended = indices.Value()->TryAppend(Span<const int32>(
                    convex.faceIndices.Data() + face.firstIndex, face.indexCount));
                !appended) {
                return Result<bool>::Failure(appended.Error());
            }
        }
    }

    if (out.planes.Size() != faceCount) {
        Log::Warning(LogCloth, "Replacing invalid convex collision by a default unit sphere.");
        return Result<bool>::Success(false);
    }

    if (auto reserved = out.vertices.TryReserve(pointCount); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (const Vec3d& point : convex.surfacePoints) {
        (void)out.vertices.TryPushBack(Vec3(
            static_cast<float>(point.x), static_cast<float>(point.y), static_cast<float>(point.z)));
    }

    return Result<bool>::Success(true);
}

// 11.2.3절 형상 목록 본체다(UE FLODData::Add). boneless면 연결 body 비교를 하지 않고 모든 형상의
// 본 번호를 −1로 둔다(외부 목록 — 11.7.2절).
Result<void> ClothShapeBuild(const ClothCollisionData& collision, double scale, bool boneless,
                             Array<ClothCollisionShape>& out,
                             Array<cloth_convex::ClothConvexFaces>& convexes) noexcept {
    out.Clear();
    convexes.Clear();
    for (const ClothCollisionConnection& connection : collision.connections) {
        if (!ClothShapeValidConnection(collision, connection, boneless)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto reserved = out.TryReserve(collision.connections.Size() + collision.spheres.Size() +
                                       collision.convexes.Size() + collision.boxes.Size());
        !reserved) {
        return reserved;
    }

    // 순서: 캡슐(연결 차례) → 홀로 선 구 → convex → 상자(UE :240).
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

    // 11.5.9절: convex(기준 변환 단위). 무효면 Warning과 함께 중심 0·반경 1 구다(배율 없음 — UE
    // 그대로).
    for (const ClothCollisionConvex& convex : collision.convexes) {
        ClothCollisionShape shape;
        shape.bone = ClothShapeBone(collision, convex.bone);
        cloth_convex::ClothConvexFaces faces(convexes.GetAllocator());
        auto made = ClothShapeConvex(convex, scale, faces);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (made.Value()) {
            shape.kind = ClothCollisionShapeKind::Convex;
            shape.convex = static_cast<int32>(convexes.Size());
            if (auto pushed = convexes.TryPushBack(Move(faces)); !pushed) {
                return pushed;
            }
        } else {
            shape.kind = ClothCollisionShapeKind::Sphere;
            shape.point0 = Vec3d(0.0, 0.0, 0.0);
            shape.radius0 = 1.0;
        }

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

    if (boneless) {
        for (ClothCollisionShape& shape : out) {
            shape.bone = -1;
        }
    }

    return Result<void>::Success();
}

bool ClothShapeFinite(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

} // namespace

Result<void> BuildClothCollisionShapes(const ClothCollisionData& collision, const Vec3d& scale3D,
                                       double solverScale, Array<ClothCollisionShape>& out,
                                       Array<cloth_convex::ClothConvexFaces>& convexes) noexcept {
    if (ClothShapeAbs(scale3D.x - scale3D.y) > ClothShapeScaleTolerance ||
        ClothShapeAbs(scale3D.x - scale3D.z) > ClothShapeScaleTolerance) {
        Log::Warning(LogCloth,
                     "A cloth has a non-uniform component scale; collision shapes use the X "
                     "scale.");
    }

    const double scale = (scale3D.x * collision.rootBoneScale) * (1.0 / solverScale);
    return ClothShapeBuild(collision, scale, false, out, convexes);
}

bool ValidExternalCollisions(const ClothCollisionData& external) noexcept {
    for (const ClothCollisionConnection& connection : external.connections) {
        if (!ClothShapeValidConnection(external, connection, true)) {
            return false;
        }
    }

    for (const ClothCollisionSphere& sphere : external.spheres) {
        if (!ClothShapeFinite(sphere.localPosition) || !math::IsFinite(sphere.radius)) {
            return false;
        }
    }

    for (const ClothCollisionBox& box : external.boxes) {
        if (!ClothShapeFinite(box.localPosition) || !ClothShapeFinite(box.halfExtents) ||
            !box.localRotation.IsFinite() ||
            !box.localRotation.IsNormalized(ClothExternalRotationTolerance)) {
            return false;
        }
    }

    for (const ClothCollisionConvex& convex : external.convexes) {
        for (const ClothCollisionConvexFace& face : convex.faces) {
            if (!ClothShapeFinite(face.normal) || !math::IsFinite(face.w)) {
                return false;
            }
        }

        for (const Vec3d& point : convex.surfacePoints) {
            if (!ClothShapeFinite(point)) {
                return false;
            }
        }
    }

    return true;
}

Result<void> BuildClothExternalShapes(const ClothCollisionData& external, double solverScale,
                                      Array<ClothCollisionShape>& out,
                                      Array<cloth_convex::ClothConvexFaces>& convexes) noexcept {
    // UE 외부 갈래 InScale = InComponentScale(기본 1) × LocalSpaceScaleInv다.
    const double scale = 1.0 * (1.0 / solverScale);
    return ClothShapeBuild(external, scale, true, out, convexes);
}

} // namespace rocks::cloth_solver
