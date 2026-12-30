#include <Cloth/ClothEnvironmentCollision.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <PhysicsAssets/SimpleCollision.h>

#include "ClothCollisionAxis.h"
#include "ClothCollisionConvexSource.h"
#include "ClothCollisionShape.h"
#include "ClothExternalSpace.h"
#include "ClothSolverInternal.h"

// 환경 충돌이다(Docs/Design/ClothSimulation 11.7.7절 — UE EnvironmentalCollisions.cpp:19–365,
// 원소 → implicit은 ChaosInterfaceUtils.cpp:63–300 CreateGeometry와 BodySetup.cpp GetFinalScaled).
namespace rocks {

namespace {

// UE UE_KINDA_SMALL_NUMBER(float)다: implicit 크기 하한·거의 0 scale 판정.
constexpr float ClothEnvKindaSmallNumber = 1.0e-4f;
// UE UE_SMALL_NUMBER(float)다: 최소 scale·단위 회전·GetSafeNormal 판정.
constexpr float ClothEnvSmallNumber = 1.0e-8f;
// UE GetFinalScaled의 크기 하한과 거의 0 scale 대체값(FVector(0.1f))이다.
constexpr float ClothEnvMinScaledSize = 0.1f;
// UE FMath::IntersectPlanes3의 행렬식 문턱(Square(0.001f))이다.
constexpr float ClothEnvPlaneDeterminant = 0.001f;
// UE AddConvex가 교점에 쓰는 면 수다.
constexpr usize ClothEnvPointFaces = 3;

// UE 4×4 행렬(행 벡터 — TMatrix<double>)이다.
struct ClothEnvMatrix {
    double m[4][4] = {};
};

// UE FTransform::ToMatrixWithScale(TransformNonVectorized.h:238–290 — x2 = x + x 식)이다.
ClothEnvMatrix ClothEnvMatrixWithScale(const Transform3d& transform) noexcept {
    const Quatd& q = transform.rotation;
    const Vec3d& s = transform.scale;
    ClothEnvMatrix out;
    out.m[3][0] = transform.translation.x;
    out.m[3][1] = transform.translation.y;
    out.m[3][2] = transform.translation.z;
    const double x2 = q.x + q.x;
    const double y2 = q.y + q.y;
    const double z2 = q.z + q.z;
    const double xx2 = q.x * x2;
    const double yy2 = q.y * y2;
    const double zz2 = q.z * z2;
    out.m[0][0] = (1.0 - (yy2 + zz2)) * s.x;
    out.m[1][1] = (1.0 - (xx2 + zz2)) * s.y;
    out.m[2][2] = (1.0 - (xx2 + yy2)) * s.z;
    const double yz2 = q.y * z2;
    const double wx2 = q.w * x2;
    out.m[2][1] = (yz2 - wx2) * s.z;
    out.m[1][2] = (yz2 + wx2) * s.y;
    const double xy2 = q.x * y2;
    const double wz2 = q.w * z2;
    out.m[1][0] = (xy2 - wz2) * s.y;
    out.m[0][1] = (xy2 + wz2) * s.x;
    const double xz2 = q.x * z2;
    const double wy2 = q.w * y2;
    out.m[2][0] = (xz2 + wy2) * s.z;
    out.m[0][2] = (xz2 - wy2) * s.x;
    out.m[0][3] = 0.0;
    out.m[1][3] = 0.0;
    out.m[2][3] = 0.0;
    out.m[3][3] = 1.0;
    return out;
}

// UE TMatrix::TransposeAdjoint(Matrix.inl:404–430)다.
ClothEnvMatrix ClothEnvTransposeAdjoint(const ClothEnvMatrix& source) noexcept {
    const double (&m)[4][4] = source.m;
    ClothEnvMatrix out;
    out.m[0][0] = m[1][1] * m[2][2] - m[1][2] * m[2][1];
    out.m[0][1] = m[1][2] * m[2][0] - m[1][0] * m[2][2];
    out.m[0][2] = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    out.m[1][0] = m[2][1] * m[0][2] - m[2][2] * m[0][1];
    out.m[1][1] = m[2][2] * m[0][0] - m[2][0] * m[0][2];
    out.m[1][2] = m[2][0] * m[0][1] - m[2][1] * m[0][0];
    out.m[2][0] = m[0][1] * m[1][2] - m[0][2] * m[1][1];
    out.m[2][1] = m[0][2] * m[1][0] - m[0][0] * m[1][2];
    out.m[2][2] = m[0][0] * m[1][1] - m[0][1] * m[1][0];
    out.m[3][3] = 1.0;
    return out;
}

// UE TMatrix::Determinant(Matrix.inl:318–340 — 4×4 전개)다.
double ClothEnvDeterminant(const ClothEnvMatrix& source) noexcept {
    const double (&m)[4][4] = source.m;
    return m[0][0] * (m[1][1] * (m[2][2] * m[3][3] - m[2][3] * m[3][2]) -
                      m[2][1] * (m[1][2] * m[3][3] - m[1][3] * m[3][2]) +
                      m[3][1] * (m[1][2] * m[2][3] - m[1][3] * m[2][2])) -
           m[1][0] * (m[0][1] * (m[2][2] * m[3][3] - m[2][3] * m[3][2]) -
                      m[2][1] * (m[0][2] * m[3][3] - m[0][3] * m[3][2]) +
                      m[3][1] * (m[0][2] * m[2][3] - m[0][3] * m[2][2])) +
           m[2][0] * (m[0][1] * (m[1][2] * m[3][3] - m[1][3] * m[3][2]) -
                      m[1][1] * (m[0][2] * m[3][3] - m[0][3] * m[3][2]) +
                      m[3][1] * (m[0][2] * m[1][3] - m[0][3] * m[1][2])) -
           m[3][0] * (m[0][1] * (m[1][2] * m[2][3] - m[1][3] * m[2][2]) -
                      m[1][1] * (m[0][2] * m[2][3] - m[0][3] * m[2][2]) +
                      m[2][1] * (m[0][2] * m[1][3] - m[0][3] * m[1][2]));
}

// UE VectorTransformVector(UnrealMathSSE.h:2326–2352)다: ((x·m0 + y·m1) + z·m2) + w·m3.
Vec3d ClothEnvTransform(const ClothEnvMatrix& matrix, const Vec3d& value, double w) noexcept {
    const double (&m)[4][4] = matrix.m;
    double out[3];
    for (int column = 0; column < 3; ++column) {
        const double xy = value.x * m[0][column] + value.y * m[1][column];
        const double xyz = xy + value.z * m[2][column];
        out[column] = xyz + w * m[3][column];
    }

    return Vec3d(out[0], out[1], out[2]);
}

// UE TVector::operator|(내적 — X·X + Y·Y + Z·Z 차례)다.
double ClothEnvDot(const Vec3d& a, const Vec3d& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// UE TVector::operator^(외적 — Vector.h:1522–1530)다.
Vec3d ClothEnvCross(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

// UE TVector::GetSafeNormal(Vector.h:2058–2073 — 허용치 SMALL_NUMBER, 0이면 0 벡터)다.
Vec3d ClothEnvSafeNormal(const Vec3d& value) noexcept {
    const double squareSum = value.x * value.x + value.y * value.y + value.z * value.z;
    if (squareSum == 1.0) {
        return value;
    }

    if (squareSum < static_cast<double>(ClothEnvSmallNumber)) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    const double scale = 1.0 / math::Sqrt(squareSum);
    return Vec3d(value.x * scale, value.y * scale, value.z * scale);
}

// UE FPlane(normal, w)다.
struct ClothEnvPlane {
    Vec3d normal{0.0, 0.0, 0.0};
    double w = 0.0;
};

// UE FPlane::TransformByUsingAdjointT(Matrix.inl:922–932)다.
ClothEnvPlane ClothEnvTransformPlane(const ClothEnvPlane& plane, const ClothEnvMatrix& matrix,
                                     const ClothEnvMatrix& adjoint, double determinant) noexcept {
    Vec3d normal = ClothEnvSafeNormal(ClothEnvTransform(adjoint, plane.normal, 0.0));
    if (determinant < 0.0) {
        normal = Vec3d(normal.x * -1.0, normal.y * -1.0, normal.z * -1.0);
    }

    const Vec3d scaled(plane.normal.x * plane.w, plane.normal.y * plane.w,
                       plane.normal.z * plane.w);
    const Vec3d point = ClothEnvTransform(matrix, scaled, 1.0);
    return ClothEnvPlane{normal, ClothEnvDot(point, normal)};
}

// UE FMath::IntersectPlanes3(Plane.h:679–695)다. 거의 평행이면 거짓이다.
bool ClothEnvIntersectPlanes(const ClothEnvPlane& p1, const ClothEnvPlane& p2,
                             const ClothEnvPlane& p3, Vec3d& out) noexcept {
    const Vec3d cross12 = ClothEnvCross(p1.normal, p2.normal);
    const double determinant = ClothEnvDot(cross12, p3.normal);
    const float threshold = ClothEnvPlaneDeterminant * ClothEnvPlaneDeterminant;
    if (determinant * determinant < static_cast<double>(threshold)) {
        return false;
    }

    const Vec3d cross23 = ClothEnvCross(p2.normal, p3.normal);
    const Vec3d cross31 = ClothEnvCross(p3.normal, p1.normal);
    const Vec3d a(p1.w * cross23.x, p1.w * cross23.y, p1.w * cross23.z);
    const Vec3d b(p2.w * cross31.x, p2.w * cross31.y, p2.w * cross31.z);
    const Vec3d c(p3.w * cross12.x, p3.w * cross12.y, p3.w * cross12.z);
    const Vec3d sum((a.x + b.x) + c.x, (a.y + b.y) + c.y, (a.z + b.z) + c.z);
    // UE TVector::operator/(T)는 역수를 곱한다.
    const double reciprocal = 1.0 / determinant;
    out = Vec3d(sum.x * reciprocal, sum.y * reciprocal, sum.z * reciprocal);
    return true;
}

Vec3d ClothEnvWiden(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

Vec3 ClothEnvNarrow(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

// UE FMath::Clamp(X < Min ? Min : X < Max ? X : Max)다.
float ClothEnvClamp(float value, float low, float high) noexcept {
    return value < low ? low : value < high ? value : high;
}

float ClothEnvMax(float a, float b) noexcept {
    return a >= b ? a : b;
}

// UE SetupNonUniformHelper(PhysicsInterfaceTypesCore.h:109–138)의 결과다.
struct ClothEnvScale {
    // |S′|(성분별)이다.
    Vec3d absolute{1.0, 1.0, 1.0};
    // float(min |S′|)이다(거의 0이면 0.1f).
    float minimum = 1.0f;
};

ClothEnvScale ClothEnvScaleHelper(const Vec3d& scale) noexcept {
    const double nearlyZero = static_cast<double>(ClothEnvKindaSmallNumber);
    Vec3d used = scale;
    if (math::Abs(scale.x) <= nearlyZero && math::Abs(scale.y) <= nearlyZero &&
        math::Abs(scale.z) <= nearlyZero) {
        const double replaced = static_cast<double>(ClothEnvMinScaledSize);
        used = Vec3d(replaced, replaced, replaced);
    }

    ClothEnvScale out;
    out.absolute = Vec3d(math::Abs(used.x), math::Abs(used.y), math::Abs(used.z));
    double minimum = out.absolute.x;
    minimum = out.absolute.y < minimum ? out.absolute.y : minimum;
    minimum = out.absolute.z < minimum ? out.absolute.z : minimum;
    // 부호는 ±min이라 |·| 판정은 min 그대로다(UE IsNearlyZero(MinScale)).
    if (minimum <= static_cast<double>(ClothEnvSmallNumber)) {
        minimum = static_cast<double>(ClothEnvMinScaledSize);
    }

    out.minimum = static_cast<float>(minimum);
    return out;
}

// 외부 목록의 늘리기 전 크기다(실패하면 되돌린다).
struct ClothEnvMark {
    usize spheres = 0;
    usize connections = 0;
    usize boxes = 0;
    usize convexes = 0;
};

template <typename T>
void ClothEnvTruncate(Array<T>& array, usize size) noexcept {
    if (array.Size() > size) {
        const Result<void> removed = array.TryRemoveAt(size, array.Size() - size);
        ROCKS_ASSERT(removed);
    }
}

void ClothEnvRollback(ClothCollisionData& out, const ClothEnvMark& mark) noexcept {
    ClothEnvTruncate(out.spheres, mark.spheres);
    ClothEnvTruncate(out.connections, mark.connections);
    ClothEnvTruncate(out.boxes, mark.boxes);
    ClothEnvTruncate(out.convexes, mark.convexes);
}

// 기준 변환이다(11.7.7절 2).
struct ClothEnvBase {
    // body 컴포넌트(scale 1) × C⁻¹ — 구·상자·캡슐.
    Transform3d unscaled;
    // B의 UE 행렬과 transpose adjoint·행렬식 — convex.
    ClothEnvMatrix matrix;
    ClothEnvMatrix adjoint;
    double determinant = 0.0;
};

Result<void> ClothEnvSphere(ClothCollisionData& out, float radius, const Vec3d& position) noexcept {
    ClothCollisionSphere sphere;
    sphere.bone = -1;
    sphere.radius = radius;
    sphere.localPosition = position;
    return out.spheres.TryPushBack(sphere);
}

// UE AddCapsule: FCapsule(x1, x2, radius)의 float 저장(11.4.2절)을 읽어 구 둘과 연결 하나다.
Result<void> ClothEnvCapsule(ClothCollisionData& out, const Transform3d& base, const Vec3d& x1,
                             const Vec3d& x2, double radius) noexcept {
    ClothCollisionShape shape;
    shape.kind = ClothCollisionShapeKind::Capsule;
    shape.point0 = x1;
    shape.point1 = x2;
    shape.radius0 = radius;
    cloth_solver::StoreClothCollisionShape(shape);
    // UE TSegment::GetCenter: MPoint + (.5f * MLength * MAxis)(float).
    const float half = 0.5f * shape.segmentLength;
    const Vec3 center = shape.segmentOrigin + shape.segmentAxis * half;
    const double halfHeight = static_cast<double>(shape.segmentLength) * 0.5;
    const Vec3d axis = base.TransformDirection(ClothEnvWiden(shape.segmentAxis));
    const Vec3d halfSegment = axis * halfHeight;
    const Vec3d transformed = base.TransformPoint(ClothEnvWiden(center));

    ClothCollisionConnection connection;
    connection.sphere0 = static_cast<int32>(out.spheres.Size());
    connection.sphere1 = connection.sphere0 + 1;
    if (auto pushed = ClothEnvSphere(out, shape.radiusf0, transformed + halfSegment); !pushed) {
        return pushed;
    }

    if (auto pushed = ClothEnvSphere(out, shape.radiusf0, transformed - halfSegment); !pushed) {
        return pushed;
    }

    return out.connections.TryPushBack(connection);
}

// UE GetFinalScaled의 캡슐 회전: FRotator(RelativeTM 회전 × ((q, 0, S) × (I, 0, S)) 회전).
Result<Rotator<double>> ClothEnvCapsuleRotation(const Rotator<double>& rotation,
                                                const Vec3d& scale) noexcept {
    const Transform3d rotationTransform(rotation.ToQuaternion(), Vec3d(0.0, 0.0, 0.0), scale);
    const Transform3d scaleTransform(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0), scale);
    const Transform3d scaled = Transform3d::MultiplyDiscardShear(rotationTransform, scaleTransform);
    return Rotator<double>::TryFromQuaternion(Quatd::Identity() * scaled.rotation);
}

// UE CreateGeometry 캡슐 갈래: 반축 e = UpAxis(φ) × H, FCapsule(c − e, c + e, R).
Result<void> ClothEnvStraightCapsule(ClothCollisionData& out, const ClothEnvBase& base,
                                     const Vec3d& center, const Rotator<double>& rotation,
                                     const Vec3d& scale, float length, double radius) noexcept {
    auto scaledRotation = ClothEnvCapsuleRotation(rotation, scale);
    if (!scaledRotation) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double halfHeight =
        static_cast<double>(ClothEnvMax(length * 0.5f, ClothEnvKindaSmallNumber));
    const Vec3d halfExtents =
        cloth_solver::ClothCollisionUpAxis(scaledRotation.Value()) * halfHeight;
    const Vec3d scaledCenter = Transform3d::Identity().TransformPoint(center) * scale;
    return ClothEnvCapsule(out, base.unscaled, scaledCenter - halfExtents,
                           scaledCenter + halfExtents, radius);
}

Result<void> ClothEnvSpheres(const SimpleCollision& geometry, const Vec3d& scale,
                             const ClothEnvScale& helper, const ClothEnvBase& base,
                             ClothCollisionData& out) noexcept {
    for (const CollisionSphere& element : geometry.spheres) {
        // UE GetFinalScaled: Radius *= MinScaleAbs(float), Center = RelativeTM(Center) × S.
        const float radius = ClothEnvMax(element.radius * helper.minimum, ClothEnvKindaSmallNumber);
        const Vec3d center = Transform3d::Identity().TransformPoint(element.center) * scale;
        const Vec3d position = base.unscaled.TransformPoint(ClothEnvWiden(ClothEnvNarrow(center)));
        if (auto pushed = ClothEnvSphere(out, radius, position); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool ClothEnvIsIdentity(const Quatd& rotation) noexcept {
    const double tolerance = static_cast<double>(ClothEnvSmallNumber);
    const bool same = math::Abs(rotation.x) <= tolerance && math::Abs(rotation.y) <= tolerance &&
                      math::Abs(rotation.z) <= tolerance &&
                      math::Abs(rotation.w - 1.0) <= tolerance;
    const bool negated = math::Abs(rotation.x) <= tolerance && math::Abs(rotation.y) <= tolerance &&
                         math::Abs(rotation.z) <= tolerance &&
                         math::Abs(rotation.w + 1.0) <= tolerance;
    return same || negated;
}

Result<void> ClothEnvBoxes(const SimpleCollision& geometry, const Vec3d& scale,
                           const ClothEnvScale& helper, const ClothEnvBase& base, double thickness,
                           ClothCollisionData& out) noexcept {
    const double minimum = static_cast<double>(ClothEnvKindaSmallNumber);
    for (const CollisionBox& element : geometry.boxes) {
        // UE FKBoxElem X·Y·Z는 float이고 GetFinalScaled는 X *= Scale3DAbs.X(float *= double)다.
        const float sizeX = static_cast<float>(
            static_cast<double>(static_cast<float>(element.size.x)) * helper.absolute.x);
        const float sizeY = static_cast<float>(
            static_cast<double>(static_cast<float>(element.size.y)) * helper.absolute.y);
        const float sizeZ = static_cast<float>(
            static_cast<double>(static_cast<float>(element.size.z)) * helper.absolute.z);
        const double halfX = static_cast<double>(sizeX * 0.5f);
        const double halfY = static_cast<double>(sizeY * 0.5f);
        const double halfZ = static_cast<double>(sizeZ * 0.5f);
        const Vec3d half(halfX >= minimum ? halfX : minimum, halfY >= minimum ? halfY : minimum,
                         halfZ >= minimum ? halfZ : minimum);
        // UE BoxTransform = GetTransform() × RelativeTM × (I, 0, S).
        const Transform3d elementTransform(element.rotation.ToQuaternion(), element.center,
                                           Vec3d(1.0, 1.0, 1.0));
        const Transform3d relative =
            Transform3d::MultiplyDiscardShear(elementTransform, Transform3d::Identity());
        const Transform3d composed = Transform3d::MultiplyDiscardShear(
            relative, Transform3d(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0), scale));
        // UE ScaledBox.SetTransform은 회전을 FRotator로 저장하고 GetTransform이 쿼터니언으로
        // 되돌린다(BoxElem.h:107–110).
        auto stored = Rotator<double>::TryFromQuaternion(composed.rotation);
        if (!stored) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Transform3d boxTransform(stored.Value().ToQuaternion(), composed.translation,
                                       composed.scale);

        ClothCollisionBox box;
        box.bone = -1;
        Vec3d extents;
        if (ClothEnvIsIdentity(boxTransform.rotation)) {
            // TBox(T − h, T + h): AABB 중심·크기(AABB.h:450–453).
            const Vec3d low = boxTransform.translation - half;
            const Vec3d high = boxTransform.translation + half;
            extents = high - low;
            const Vec3d center = extents * 0.5 + low;
            box.localPosition = base.unscaled.TransformPoint(center);
            box.localRotation = base.unscaled.rotation;
        } else {
            // Transformed(TBox(−h, h), BoxTransform): 풀면 BoxTransform × 기준이다.
            const Vec3d low = -half;
            extents = half - low;
            const Vec3d center = extents * 0.5 + low;
            const Transform3d placed =
                Transform3d::MultiplyDiscardShear(boxTransform, base.unscaled);
            box.localPosition = placed.TransformPoint(center);
            box.localRotation = placed.rotation;
        }

        // UE AddBox: Extents() × Scale(1) × 0.5 + Thickness.
        box.halfExtents =
            Vec3d(extents.x * 1.0 * 0.5 + thickness, extents.y * 1.0 * 0.5 + thickness,
                  extents.z * 1.0 * 0.5 + thickness);
        if (auto pushed = out.boxes.TryPushBack(box); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ClothEnvCapsules(const SimpleCollision& geometry, const Vec3d& scale,
                              const ClothEnvScale& helper, const ClothEnvBase& base,
                              ClothCollisionData& out) noexcept {
    const float radiusScale = static_cast<float>(
        helper.absolute.x >= helper.absolute.y ? helper.absolute.x : helper.absolute.y);
    for (const CollisionCapsule& element : geometry.capsules) {
        // UE FKSphylElem GetScaledHalfLength·GetScaledRadius·GetScaledCylinderLength.
        const float sum = element.length + element.radius * 2.0f;
        const float halfLength =
            ClothEnvMax(static_cast<float>(static_cast<double>(sum) * math::Abs(helper.absolute.z) *
                                           static_cast<double>(0.5f)),
                        ClothEnvMinScaledSize);
        const float radius =
            ClothEnvClamp(element.radius * radiusScale, ClothEnvMinScaledSize, halfLength);
        const float length = ClothEnvMax(ClothEnvMinScaledSize, (halfLength - radius) * 2.0f);
        const double useRadius = static_cast<double>(ClothEnvMax(radius, ClothEnvKindaSmallNumber));
        if (auto added = ClothEnvStraightCapsule(out, base, element.center, element.rotation, scale,
                                                 length, useRadius);
            !added) {
            return added;
        }
    }

    for (const CollisionTaperedCapsule& element : geometry.taperedCapsules) {
        // UE FKTaperedCapsuleElem GetScaledHalfLength·GetScaledRadii·GetScaledCylinderLength.
        const float sum = (element.length + element.radius0) + element.radius1;
        const float halfLength =
            ClothEnvMax(static_cast<float>(static_cast<double>(sum) * math::Abs(helper.absolute.z) *
                                           static_cast<double>(0.5f)),
                        ClothEnvMinScaledSize);
        const float radius0 =
            ClothEnvClamp(element.radius0 * radiusScale, ClothEnvMinScaledSize, halfLength);
        const float radius1 =
            ClothEnvClamp(element.radius1 * radiusScale, ClothEnvMinScaledSize, halfLength);
        const float length =
            ClothEnvMax(ClothEnvMinScaledSize, halfLength * 2.0f - (radius0 + radius1));
        // UE CREATE_STRAIGHT_CAPSULE_GEOMETRY_FOR_TAPERED_CAPSULES: 평균 반경 직선 캡슐.
        const double use0 = static_cast<double>(ClothEnvMax(radius0, ClothEnvKindaSmallNumber));
        const double use1 = static_cast<double>(ClothEnvMax(radius1, ClothEnvKindaSmallNumber));
        const double meanRadius = static_cast<double>(0.5f) * (use0 + use1);
        if (auto added = ClothEnvStraightCapsule(out, base, element.center, element.rotation, scale,
                                                 length, meanRadius);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// UE AddConvex(EnvironmentalCollisions.cpp:149–201).
Result<void> ClothEnvConvex(const ClothEnvironmentConvex& cache, const ClothEnvBase& base,
                            double thickness, ClothCollisionData& out) noexcept {
    Allocator& allocator = out.convexes.GetAllocator();
    auto emplaced = out.convexes.TryEmplaceBack(allocator);
    if (!emplaced) {
        return Result<void>::Failure(emplaced.Error());
    }

    ClothCollisionConvex& convex = *emplaced.Value();
    convex.bone = -1;
    if (auto reserved = convex.faces.TryReserve(cache.faces.Size()); !reserved) {
        return reserved;
    }

    if (auto appended = convex.faceIndices.TryAppend(
            Span<const int32>(cache.faceIndices.Data(), cache.faceIndices.Size()));
        !appended) {
        return appended;
    }

    if (auto reserved = convex.surfacePoints.TryReserve(cache.points.Size()); !reserved) {
        return reserved;
    }

    // 점마다 그 점을 가진 처음 세 면(면 차례, 면 안 정점 차례)과 그 수다.
    Array<int32> pointFaces(allocator);
    Array<uint32> pointFaceCounts(allocator);
    if (auto resized = pointFaces.TryResize(cache.points.Size() * ClothEnvPointFaces); !resized) {
        return resized;
    }

    if (auto resized = pointFaceCounts.TryResize(cache.points.Size()); !resized) {
        return resized;
    }

    for (uint32& count : pointFaceCounts) {
        count = 0;
    }

    Array<ClothEnvPlane> planes(allocator);
    if (auto reserved = planes.TryReserve(cache.faces.Size()); !reserved) {
        return reserved;
    }

    for (usize faceIndex = 0; faceIndex < cache.faces.Size(); ++faceIndex) {
        const ClothEnvironmentConvexFace& source = cache.faces[faceIndex];
        const Vec3d normal = ClothEnvWiden(source.normal);
        const Vec3d point = ClothEnvWiden(source.point);
        const Vec3d basePoint(point.x + normal.x * thickness, point.y + normal.y * thickness,
                              point.z + normal.z * thickness);
        const ClothEnvPlane plane{normal, ClothEnvDot(basePoint, normal)};
        const ClothEnvPlane transformed =
            ClothEnvTransformPlane(plane, base.matrix, base.adjoint, base.determinant);
        (void)planes.TryPushBack(transformed);

        ClothCollisionConvexFace face;
        face.normal = transformed.normal;
        face.w = transformed.w;
        face.firstIndex = source.firstIndex;
        face.indexCount = source.indexCount;
        (void)convex.faces.TryPushBack(face);
        for (uint32 index = source.firstIndex; index < source.firstIndex + source.indexCount;
             ++index) {
            const usize vertex = static_cast<usize>(cache.faceIndices[index]);
            uint32& count = pointFaceCounts[vertex];
            if (count < ClothEnvPointFaces) {
                pointFaces[vertex * ClothEnvPointFaces + count] = static_cast<int32>(faceIndex);
            }

            ++count;
        }
    }

    for (usize vertex = 0; vertex < cache.points.Size(); ++vertex) {
        Vec3d surface;
        bool intersected = false;
        if (pointFaceCounts[vertex] >= ClothEnvPointFaces) {
            const usize first = vertex * ClothEnvPointFaces;
            intersected =
                ClothEnvIntersectPlanes(planes[static_cast<usize>(pointFaces[first])],
                                        planes[static_cast<usize>(pointFaces[first + 1])],
                                        planes[static_cast<usize>(pointFaces[first + 2])], surface);
        }

        if (!intersected) {
            surface = ClothEnvTransform(base.matrix, ClothEnvWiden(cache.points[vertex]), 1.0);
        }

        (void)convex.surfacePoints.TryPushBack(surface);
    }

    return Result<void>::Success();
}

// 캐시 면 정점 번호 구간이 faceIndices 안이고 번호가 points 안인가. present가 아니면 비어야 한다.
bool ClothEnvValidCache(const ClothEnvironmentConvex& cache) noexcept {
    if (!cache.present &&
        (!cache.faces.IsEmpty() || !cache.faceIndices.IsEmpty() || !cache.points.IsEmpty())) {
        return false;
    }

    for (const ClothEnvironmentConvexFace& face : cache.faces) {
        const usize first = face.firstIndex;
        const usize count = face.indexCount;
        if (first > cache.faceIndices.Size() || count > cache.faceIndices.Size() - first) {
            return false;
        }
    }

    for (const int32 index : cache.faceIndices) {
        if (index < 0 || static_cast<usize>(index) >= cache.points.Size()) {
            return false;
        }
    }

    return true;
}

// 부분 하나의 검사다(11.7.7절 6 — transform·convex 캐시 수·캐시 구간). geometry null은 계약
// 위반이다.
bool ClothEnvValidPart(const ClothEnvironmentBody& part) noexcept {
    ROCKS_ASSERT(part.geometry != nullptr);
    if (!part.componentToWorld.IsValid() ||
        part.convexes.Size() != part.geometry->convexes.Size()) {
        return false;
    }

    for (const ClothEnvironmentConvex& cache : part.convexes) {
        if (!ClothEnvValidCache(cache)) {
            return false;
        }
    }

    return true;
}

// 부분 하나의 형상 수와 단순을 만드는지다(11.7.7절 1).
struct ClothEnvPartShapeCount {
    usize count = 0;
    bool makeSimple = false;
};

// UE NumSyncShapes 한 body setup 몫(ChaosInterfaceUtils.cpp:89–95).
ClothEnvPartShapeCount ClothEnvPartShapes(const ClothEnvironmentBody& part) noexcept {
    const SimpleCollision& geometry = *part.geometry;
    const CollisionComplexity complexity = ResolveCollisionComplexity(part.complexity);
    ClothEnvPartShapeCount shapes;
    shapes.makeSimple =
        complexity != CollisionComplexity::ComplexAsSimple || part.triangleMeshCount == 0;
    const bool makeComplex = StaticMeshUsesComplexTriangles(complexity, geometry);
    // UE 단순 수는 만든 shape 수다 — 점이 없는 convex 원소는 shape가 없다.
    usize absentConvexes = 0;
    for (const ClothEnvironmentConvex& cache : part.convexes) {
        absentConvexes += cache.present ? 0 : 1;
    }

    shapes.count = (shapes.makeSimple ? geometry.ElementCount() - absentConvexes : 0) +
                   (makeComplex ? static_cast<usize>(part.triangleMeshCount) : 0);
    return shapes;
}

Result<void> ClothEnvAppend(const ClothEnvironmentBody& body, const ClothEnvBase& base,
                            double thickness, ClothCollisionData& out) noexcept {
    const SimpleCollision& geometry = *body.geometry;
    const Vec3d& scale = body.componentToWorld.scale;
    const ClothEnvScale helper = ClothEnvScaleHelper(scale);
    usize convexCount = 0;
    for (const ClothEnvironmentConvex& cache : body.convexes) {
        convexCount += cache.present ? 1 : 0;
    }

    const usize sphereCount =
        geometry.spheres.Size() + 2 * (geometry.capsules.Size() + geometry.taperedCapsules.Size());
    if (auto reserved = out.spheres.TryReserve(out.spheres.Size() + sphereCount); !reserved) {
        return reserved;
    }

    if (auto reserved = out.connections.TryReserve(
            out.connections.Size() + geometry.capsules.Size() + geometry.taperedCapsules.Size());
        !reserved) {
        return reserved;
    }

    if (auto reserved = out.boxes.TryReserve(out.boxes.Size() + geometry.boxes.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.convexes.TryReserve(out.convexes.Size() + convexCount); !reserved) {
        return reserved;
    }

    // UE CreateGeometry 차례: 구 → 상자 → 캡슐 → 테이퍼드 캡슐 → convex.
    if (auto added = ClothEnvSpheres(geometry, scale, helper, base, out); !added) {
        return added;
    }

    if (auto added = ClothEnvBoxes(geometry, scale, helper, base, thickness, out); !added) {
        return added;
    }

    if (auto added = ClothEnvCapsules(geometry, scale, helper, base, out); !added) {
        return added;
    }

    for (const ClothEnvironmentConvex& cache : body.convexes) {
        // 점이 없는 원소는 UE에 형상이 없다. 면이 빈 present 캐시는 면 없는 convex로 붙인다(UE
        // AddConvex는 평면 0개도 넣는다 — solver 형상 목록이 Warning과 단위 구로 바꾼다).
        if (!cache.present) {
            continue;
        }

        if (auto added = ClothEnvConvex(cache, base, thickness, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildClothEnvironmentConvex(const CollisionConvex& element,
                                         const ConvexGeometry& geometry,
                                         ClothEnvironmentConvex& out) noexcept {
    out.present = false;
    out.faces.Clear();
    out.faceIndices.Clear();
    out.points.Clear();
    // UE 쿠킹은 점이 없는 원소에 FConvex를 만들지 않는다(ChaosCooking.cpp:172–176).
    if (geometry.vertices.IsEmpty()) {
        return Result<void>::Success();
    }

    cloth_convex::ClothConvexFaces faces(out.faces.GetAllocator());
    if (auto made = cloth_convex::MakeClothConvexFromElement(element, geometry, faces); !made) {
        return made;
    }

    if (auto reserved = out.faces.TryReserve(faces.planes.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < faces.planes.Size(); ++index) {
        const Array<int32>& indices = faces.faces[index];
        ClothEnvironmentConvexFace face;
        face.point = faces.planes[index].point;
        face.normal = faces.planes[index].normal;
        face.firstIndex = static_cast<uint32>(out.faceIndices.Size());
        face.indexCount = static_cast<uint32>(indices.Size());
        if (auto appended =
                out.faceIndices.TryAppend(Span<const int32>(indices.Data(), indices.Size()));
            !appended) {
            return appended;
        }

        (void)out.faces.TryPushBack(face);
    }

    if (auto appended =
            out.points.TryAppend(Span<const Vec3>(faces.vertices.Data(), faces.vertices.Size()));
        !appended) {
        return appended;
    }

    out.present = true;
    return Result<void>::Success();
}

Result<void> AppendClothEnvironmentCollision(const ClothEnvironmentBody& body,
                                             const Transform& clothComponentToWorld,
                                             const ClothEnvironmentSettings& settings,
                                             ClothCollisionData& out) noexcept {
    return AppendClothEnvironmentCollision(Span<const ClothEnvironmentBody>(&body, 1),
                                           clothComponentToWorld, settings, out);
}

Result<void> AppendClothEnvironmentCollision(Span<const ClothEnvironmentBody> parts,
                                             const Transform& clothComponentToWorld,
                                             const ClothEnvironmentSettings& settings,
                                             ClothCollisionData& out) noexcept {
    // 검사를 먼저 마쳐 실패해도 out이 그대로다.
    if (!clothComponentToWorld.IsValid() || !math::IsFinite(settings.thickness) ||
        settings.maxShapes < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ClothEnvironmentBody& part : parts) {
        if (!ClothEnvValidPart(part)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // UE NumSyncShapes는 weld 뿌리 actor의 모든 형상 수다(EnvironmentalCollisions.cpp:104–111).
    usize shapeCount = 0;
    for (const ClothEnvironmentBody& part : parts) {
        shapeCount += ClothEnvPartShapes(part).count;
    }

    if (shapeCount == 0 || shapeCount > static_cast<usize>(settings.maxShapes)) {
        return Result<void>::Success();
    }

    const Transform3d inverse = cloth_solver::ClothExternalSpaceInverse(clothComponentToWorld);
    ClothEnvMark mark;
    mark.spheres = out.spheres.Size();
    mark.connections = out.connections.Size();
    mark.boxes = out.boxes.Size();
    mark.convexes = out.convexes.Size();
    for (const ClothEnvironmentBody& part : parts) {
        // 단순을 만들지 않는 부분은 붙일 형상이 없다(삼각형 메시는 쓰지 않는다 — UE TODO
        // :350–358).
        if (!ClothEnvPartShapes(part).makeSimple) {
            continue;
        }

        const Transform3d component = part.componentToWorld.ToTransform3d();
        ClothEnvBase base;
        base.unscaled = Transform3d::MultiplyDiscardShear(
            Transform3d(component.rotation, component.translation, Vec3d(1.0, 1.0, 1.0)), inverse);
        base.matrix =
            ClothEnvMatrixWithScale(Transform3d::MultiplyDiscardShear(component, inverse));
        base.adjoint = ClothEnvTransposeAdjoint(base.matrix);
        base.determinant = ClothEnvDeterminant(base.matrix);
        if (auto appended =
                ClothEnvAppend(part, base, static_cast<double>(settings.thickness), out);
            !appended) {
            ClothEnvRollback(out, mark);
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
