#include <WorldIntegration/Components/SplineMeshCollision.h>

#include <Cloth/ClothEnvironmentCollision.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <World/ComponentValueChecks.h>
#include <World/Physics/ConvexHullPoints.h>

// 휘는 메시의 충돌 형상이다(Docs/Design/EngineRuntime 46.5절).
namespace rocks {

namespace {

// 상자 반폭의 하한이다(cm — UE ComponentMax(1)). 두께가 없는 상자도 껍질을 만들 수 있다.
constexpr double SplineBoxMinHalfExtent = 1.0;
constexpr uint32 SplineBoxCorners = 8;
// 원기둥 한 끝의 점 수다.
constexpr uint32 SplineCylinderSides = 16;

double SplineForwardValue(const Vec3d& point, SplineMeshAxis axis) noexcept {
    return axis == SplineMeshAxis::X ? point.x : (axis == SplineMeshAxis::Y ? point.y : point.z);
}

// 캡슐 하나가 휜 값이다. 축은 원소 +Z다.
struct BentCapsule {
    Vec3d center;
    Quatd rotation;
    // 원통 부분의 길이와 반지름에 곱하는 배율이다.
    double lengthScale = 1.0;
    double radiusScale = 1.0;
};

// 캡슐은 휘지 않고 중심의 단면으로 옮긴다(UE — 모양을 지키고 중심과 크기만 바꾼다).
BentCapsule BendCapsule(const SplineMeshCurve& curve, const Vec3d& center,
                        const Quatd& rotation) noexcept {
    const SplineMeshSlice slice = curve.SliceAt(SplineForwardValue(center, curve.ForwardAxis()));
    const Vec3d axis = slice.TransformVector(rotation.GetAxisZ());
    BentCapsule bent;
    bent.center = curve.DeformPoint(center);
    bent.lengthScale = axis.Length();
    bent.radiusScale = slice.MaxAbsScale();
    const Vec3d direction = component_checks::SafeNormal(axis);
    bent.rotation = direction == Vec3d::Zero()
                        ? Quatd::Identity()
                        : math::FindBetweenNormals(Vec3d::UnitZ(), direction);
    return bent;
}

// 상자의 휜 꼭짓점이다.
void BentBoxCorners(const SplineMeshCurve& curve, const Vec3d& center, const Quatd& rotation,
                    const Vec3d& halfExtent, Vec3d (&out)[SplineBoxCorners]) noexcept {
    const Vec3d half = ComponentMax(halfExtent, Vec3d::Splat(SplineBoxMinHalfExtent));
    for (uint32 corner = 0; corner < SplineBoxCorners; ++corner) {
        const Vec3d local((corner & 1u) != 0 ? half.x : -half.x,
                          (corner & 2u) != 0 ? half.y : -half.y,
                          (corner & 4u) != 0 ? half.z : -half.z);
        out[corner] = curve.DeformPoint(center + rotation.RotateVector(local));
    }
}

Result<SharedPtr<ConvexHullPoints>> MakeHull(Allocator& allocator, usize count) noexcept {
    auto made = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    if (auto reserved = made.Value()->points.TryReserve(count); !reserved) {
        return Result<SharedPtr<ConvexHullPoints>>::Failure(reserved.Error());
    }

    return made;
}

// convex가 될 원소의 휜 점이다. 점이 없으면(쿠킹 형상만 있는 convex) 빈 포인터다. 오류: 할당 실패.
Result<SharedPtr<ConvexHullPoints>> BendToHull(const SplineMeshCurve& curve,
                                               const BodyShapeElement& element,
                                               Allocator& allocator) noexcept {
    using HullResult = Result<SharedPtr<ConvexHullPoints>>;
    if (element.kind == BodyGeometryKind::Box) {
        Vec3d corners[SplineBoxCorners];
        BentBoxCorners(curve, element.center, element.rotation, element.halfExtent, corners);
        HullResult hull = MakeHull(allocator, SplineBoxCorners);
        if (hull) {
            // 용량을 앞에서 잡았으므로 실패하지 않는다(아래도 같다).
            (void)hull.Value()->points.TryAppend(Span<const Vec3d>(corners, SplineBoxCorners));
        }

        return hull;
    }

    if (element.kind == BodyGeometryKind::Cylinder) {
        HullResult hull = MakeHull(allocator, 2 * static_cast<usize>(SplineCylinderSides));
        if (!hull) {
            return hull;
        }

        for (uint32 side = 0; side < SplineCylinderSides; ++side) {
            const double angle = math::TwoPi<double> * static_cast<double>(side) /
                                 static_cast<double>(SplineCylinderSides);
            const double x = element.radius * math::Cos(angle);
            const double y = element.radius * math::Sin(angle);
            const Vec3d top =
                element.center + element.rotation.RotateVector(Vec3d(x, y, element.halfHeight));
            const Vec3d bottom =
                element.center + element.rotation.RotateVector(Vec3d(x, y, -element.halfHeight));
            (void)hull.Value()->points.TryPushBack(curve.DeformPoint(top));
            (void)hull.Value()->points.TryPushBack(curve.DeformPoint(bottom));
        }

        return hull;
    }

    if (!element.convex) {
        return HullResult::Success(SharedPtr<ConvexHullPoints>());
    }

    HullResult hull = MakeHull(allocator, element.convex->points.Size());
    if (!hull) {
        return hull;
    }

    for (const Vec3d& point : element.convex->points) {
        (void)hull.Value()->points.TryPushBack(
            curve.DeformPoint(element.center + element.rotation.RotateVector(point)));
    }

    return hull;
}

// 휜 충돌 형상이 쓸 수 있는 값인가다(NaN은 거짓).
bool WithinBentLimit(double value) noexcept {
    return math::Abs(value) <= MaxBentCollisionCoordinate;
}

bool WithinBentLimit(const Vec3d& point) noexcept {
    return WithinBentLimit(point.x) && WithinBentLimit(point.y) && WithinBentLimit(point.z);
}

bool WithinBentLimit(Span<const Vec3d> points) noexcept {
    for (const Vec3d& point : points) {
        if (!WithinBentLimit(point)) {
            return false;
        }
    }

    return true;
}

// 점들의 천 convex 캐시를 out 끝에 더한다. 한도를 넘는 형상은 더하지 않는다(원소 하나와 캐시 하나).
// flags는 원소의 이름과 충돌 값이다.
Result<void> AppendBentClothConvex(const CollisionConvex& flags, const ConvexGeometry& points,
                                   ClothEnvironmentGeometry& out) noexcept {
    if (!WithinBentLimit(points.vertices.View())) {
        return Result<void>::Success();
    }

    CollisionConvex element;
    element.name = flags.name;
    element.contributeToMass = flags.contributeToMass;
    element.collisionEnabled = flags.collisionEnabled;
    element.restOffset = flags.restOffset;
    ClothEnvironmentConvex cache(out.convexes.GetAllocator());
    if (auto built = BuildClothEnvironmentConvex(element, points, cache); !built) {
        return built;
    }

    if (auto added = out.geometry.convexes.TryPushBack(element); !added) {
        return added;
    }

    return out.convexes.TryPushBack(Move(cache));
}

Rotator<double> SplineRotatorOf(const Quatd& rotation) noexcept {
    const Result<Rotator<double>> rotator = Rotator<double>::TryFromQuaternion(rotation);
    return rotator ? rotator.Value() : Rotator<double>();
}

Result<void> BendClothRoundShapes(const SplineMeshCurve& curve, const SimpleCollision& source,
                                  SimpleCollision& out) noexcept {
    for (const CollisionSphere& sphere : source.spheres) {
        const BentCapsule moved = BendCapsule(curve, sphere.center, Quatd::Identity());
        if (!WithinBentLimit(moved.center) ||
            !WithinBentLimit(static_cast<double>(sphere.radius) * moved.radiusScale)) {
            continue;
        }

        CollisionSphere bent = sphere;
        bent.center = moved.center;
        bent.radius = static_cast<float>(static_cast<double>(sphere.radius) * moved.radiusScale);
        if (auto added = out.spheres.TryPushBack(bent); !added) {
            return added;
        }
    }

    for (const CollisionCapsule& capsule : source.capsules) {
        const BentCapsule moved =
            BendCapsule(curve, capsule.center, capsule.rotation.ToQuaternion());
        if (!WithinBentLimit(moved.center) ||
            !WithinBentLimit(static_cast<double>(capsule.radius) * moved.radiusScale) ||
            !WithinBentLimit(static_cast<double>(capsule.length) * moved.lengthScale)) {
            continue;
        }

        CollisionCapsule bent = capsule;
        bent.center = moved.center;
        bent.rotation = SplineRotatorOf(moved.rotation);
        bent.radius = static_cast<float>(static_cast<double>(capsule.radius) * moved.radiusScale);
        bent.length = static_cast<float>(static_cast<double>(capsule.length) * moved.lengthScale);
        if (auto added = out.capsules.TryPushBack(bent); !added) {
            return added;
        }
    }

    for (const CollisionTaperedCapsule& capsule : source.taperedCapsules) {
        const BentCapsule moved =
            BendCapsule(curve, capsule.center, capsule.rotation.ToQuaternion());
        if (!WithinBentLimit(moved.center) ||
            !WithinBentLimit(static_cast<double>(capsule.radius0) * moved.radiusScale) ||
            !WithinBentLimit(static_cast<double>(capsule.radius1) * moved.radiusScale) ||
            !WithinBentLimit(static_cast<double>(capsule.length) * moved.lengthScale)) {
            continue;
        }

        CollisionTaperedCapsule bent = capsule;
        bent.center = moved.center;
        bent.rotation = SplineRotatorOf(moved.rotation);
        bent.radius0 = static_cast<float>(static_cast<double>(capsule.radius0) * moved.radiusScale);
        bent.radius1 = static_cast<float>(static_cast<double>(capsule.radius1) * moved.radiusScale);
        bent.length = static_cast<float>(static_cast<double>(capsule.length) * moved.lengthScale);
        if (auto added = out.taperedCapsules.TryPushBack(bent); !added) {
            return added;
        }
    }

    return out.cylinders.TryAppend(source.cylinders.View());
}

// 휜 원소의 값이 모두 한도 안인지다. 아주 큰 스플라인 값은 물리가 계산하지 못하는 크기로 휘고, 그런
// 형상 하나가 body 전체를 못 만들게 한다.
bool IsUsableBentElement(const BodyShapeElement& element) noexcept {
    if (element.convex && !WithinBentLimit(element.convex->points.View())) {
        return false;
    }

    const Quatd& rotation = element.rotation;
    return WithinBentLimit(element.center) && math::IsFinite(rotation.x) &&
           math::IsFinite(rotation.y) && math::IsFinite(rotation.z) && math::IsFinite(rotation.w) &&
           WithinBentLimit(element.radius) && WithinBentLimit(element.radius1) &&
           WithinBentLimit(element.halfHeight);
}

// first부터의 삼각형이 거울상이 되는 자리에 있는지다. 자리는 삼각형 중심이다.
bool IsTriangleMirrored(const SplineMeshCurve& curve, const TriangleMeshData& mesh,
                        usize first) noexcept {
    double forward = 0.0;
    for (usize corner = 0; corner < TriangleMeshIndicesPerTriangle; ++corner) {
        forward +=
            SplineForwardValue(mesh.vertices[mesh.indices[first + corner]], curve.ForwardAxis());
    }

    return curve.IsMirroredAt(forward / static_cast<double>(TriangleMeshIndicesPerTriangle));
}

} // namespace

Result<void> BendCollisionElements(const SplineMeshCurve& curve,
                                   Span<const BodyShapeElement> elements, bool allowHulls,
                                   Array<BodyShapeElement>& out, usize& skipped) noexcept {
    if (auto reserved = out.TryEnsureCapacity(out.Size() + elements.Size()); !reserved) {
        return reserved;
    }

    for (const BodyShapeElement& element : elements) {
        BodyShapeElement bent = element;
        bent.cooked.Reset();
        const BentCapsule moved = BendCapsule(curve, element.center, element.rotation);
        switch (element.kind) {
        case BodyGeometryKind::Sphere:
            bent.center = moved.center;
            bent.radius = element.radius * moved.radiusScale;
            break;
        case BodyGeometryKind::Capsule: {
            // halfHeight는 반구를 포함한다.
            const double half = element.halfHeight - element.radius;
            bent.center = moved.center;
            bent.rotation = moved.rotation;
            bent.radius = element.radius * moved.radiusScale;
            bent.halfHeight = half * moved.lengthScale + bent.radius;
            break;
        }
        case BodyGeometryKind::TaperedCapsule: {
            const double half = element.halfHeight - (element.radius + element.radius1) * 0.5;
            bent.center = moved.center;
            bent.rotation = moved.rotation;
            bent.radius = element.radius * moved.radiusScale;
            bent.radius1 = element.radius1 * moved.radiusScale;
            bent.halfHeight = half * moved.lengthScale + (bent.radius + bent.radius1) * 0.5;
            break;
        }
        default: {
            if (!allowHulls) {
                ++skipped;
                continue;
            }

            Result<SharedPtr<ConvexHullPoints>> hull =
                BendToHull(curve, element, out.GetAllocator());
            if (!hull) {
                return Result<void>::Failure(hull.Error());
            }

            if (!hull.Value()) {
                ++skipped;
                continue;
            }

            bent = BodyShapeElement::Convex(Move(hull.Value()));
            bent.collisionEnabled = element.collisionEnabled;
            bent.contributeToMass = element.contributeToMass;
            break;
        }
        }

        if (!IsUsableBentElement(bent)) {
            ++skipped;
            continue;
        }

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(Move(bent));
    }

    return Result<void>::Success();
}

Result<SharedPtr<TriangleMeshData>> BendTriangleMesh(const SplineMeshCurve& curve,
                                                     const TriangleMeshData& mesh,
                                                     Allocator& allocator) noexcept {
    using MeshResult = Result<SharedPtr<TriangleMeshData>>;
    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    TriangleMeshData& bent = *made.Value();
    if (!bent.vertices.TryReserve(mesh.vertices.Size()) ||
        !bent.indices.TryAppend(mesh.indices.View()) ||
        !bent.materialSlots.TryAppend(mesh.materialSlots.View())) {
        return MeshResult::Failure(ErrorCode::OutOfMemory);
    }

    for (const Vec3d& vertex : mesh.vertices) {
        (void)bent.vertices.TryPushBack(curve.DeformPoint(vertex));
    }

    if (!WithinBentLimit(bent.vertices.View())) {
        return MeshResult::Success(SharedPtr<TriangleMeshData>());
    }

    for (usize first = 0; first + TriangleMeshIndicesPerTriangle <= bent.indices.Size();
         first += TriangleMeshIndicesPerTriangle) {
        if (IsTriangleMirrored(curve, mesh, first)) {
            const uint32 second = bent.indices[first + 1];
            bent.indices[first + 1] = bent.indices[first + 2];
            bent.indices[first + 2] = second;
        }
    }

    return made;
}

Result<void> FindMirroredTriangles(const SplineMeshCurve& curve, const TriangleMeshData& mesh,
                                   Array<uint32>& out) noexcept {
    for (usize first = 0; first + TriangleMeshIndicesPerTriangle <= mesh.indices.Size();
         first += TriangleMeshIndicesPerTriangle) {
        if (!IsTriangleMirrored(curve, mesh, first)) {
            continue;
        }

        if (auto added =
                out.TryPushBack(static_cast<uint32>(first / TriangleMeshIndicesPerTriangle));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<const TriangleUvData>>
BendTriangleUvs(const SharedPtr<const TriangleUvData>& source, Span<const uint32> mirrored,
                Allocator& allocator) noexcept {
    using UvResult = Result<SharedPtr<const TriangleUvData>>;
    if (!source || mirrored.IsEmpty()) {
        return UvResult::Success(SharedPtr<const TriangleUvData>(source));
    }

    auto made = SharedPtr<TriangleUvData>::TryMake(allocator, allocator);
    if (!made) {
        return UvResult::Failure(made.Error());
    }

    TriangleUvData& bent = *made.Value();
    bent.triangleCount = source->triangleCount;
    bent.channelCount = source->channelCount;
    if (auto copied = bent.uvs.TryAppend(source->uvs.View()); !copied) {
        return UvResult::Failure(copied.Error());
    }

    for (const uint32 triangle : mirrored) {
        if (triangle >= bent.triangleCount) {
            return UvResult::Failure(ErrorCode::CorruptData);
        }

        for (uint32 channel = 0; channel < bent.channelCount; ++channel) {
            const usize first = (static_cast<usize>(channel) * bent.triangleCount + triangle) *
                                TriangleMeshIndicesPerTriangle;
            const Vec2 second = bent.uvs[first + 1];
            bent.uvs[first + 1] = bent.uvs[first + 2];
            bent.uvs[first + 2] = second;
        }
    }

    return UvResult::Success(SharedPtr<const TriangleUvData>(Move(made.Value())));
}

Result<SharedPtr<ClothEnvironmentGeometry>>
BendClothEnvironment(const SplineMeshCurve& curve, const ClothEnvironmentGeometry& source,
                     Allocator& allocator) noexcept {
    using ClothResult = Result<SharedPtr<ClothEnvironmentGeometry>>;
    auto made = SharedPtr<ClothEnvironmentGeometry>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    ClothEnvironmentGeometry& bent = *made.Value();
    bent.triangleMeshCount = source.triangleMeshCount;
    if (auto rounds = BendClothRoundShapes(curve, source.geometry, bent.geometry); !rounds) {
        return ClothResult::Failure(rounds.Error());
    }

    ConvexGeometry points(allocator);
    for (usize index = 0; index < source.convexes.Size(); ++index) {
        // 캐시의 점은 원소 transform을 이미 적용한 값이다. 점이 없는 convex는 빈 캐시로 남는다.
        points.vertices.Clear();
        for (const Vec3& point : source.convexes[index].points) {
            if (auto added = points.vertices.TryPushBack(curve.DeformPoint(Vec3d(point))); !added) {
                return ClothResult::Failure(added.Error());
            }
        }

        if (auto added = AppendBentClothConvex(source.geometry.convexes[index], points, bent);
            !added) {
            return ClothResult::Failure(added.Error());
        }
    }

    for (const CollisionBox& box : source.geometry.boxes) {
        Vec3d corners[SplineBoxCorners];
        BentBoxCorners(curve, box.center, box.rotation.ToQuaternion(), box.size * 0.5, corners);
        points.vertices.Clear();
        if (auto added = points.vertices.TryAppend(Span<const Vec3d>(corners, SplineBoxCorners));
            !added) {
            return ClothResult::Failure(added.Error());
        }

        CollisionConvex flags;
        flags.name = box.name;
        flags.contributeToMass = box.contributeToMass;
        flags.collisionEnabled = box.collisionEnabled;
        flags.restOffset = box.restOffset;
        if (auto added = AppendBentClothConvex(flags, points, bent); !added) {
            return ClothResult::Failure(added.Error());
        }
    }

    return made;
}

} // namespace rocks
