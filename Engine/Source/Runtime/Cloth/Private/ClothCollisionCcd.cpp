#include <Core/Assert.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Cloth/ClothUeAlgo.h>

#include "ClothCollisionCcd.h"
#include "ClothSolverInternal.h"

// 천 CCD 교차 식이다(Docs/Design/ClothSimulation 11.6.2–11.6.8절). 모든 식은 double(UE FReal)이고
// 9장 머리 규칙(FMA 없음, 왼쪽부터)을 따른다.
namespace rocks::cloth_solver {

namespace {

// UE FindClosestIntersection·기본 본체의 ε(double 1e-4)이다.
constexpr double ClothCcdEpsilon = 1.0e-4;
// 기본 본체 걸음 배율(UE CVar p.ClosestIntersectionStepSizeMultiplier 기본 0.5f)과 작은 걸음
// 문턱·밀기(1e-2)다.
constexpr double ClothCcdStepMultiplier = static_cast<double>(0.5f);
constexpr double ClothCcdNudge = 1.0e-2;
// UE GetSafeNormal 기본 허용(UE_SMALL_NUMBER — double 비교)이다.
constexpr double ClothCcdSafeNormalTolerance = static_cast<double>(1.0e-8f);
// UE_THRESH_POINT_ON_PLANE(침투에 더하는 여유 — float)와 마찰 접선 문턱(UE_SMALL_NUMBER)이다.
constexpr float ClothCcdPointOnPlane = 0.10f;
constexpr float ClothCcdSmallLength = 1.0e-8f;
// 상자 평면 수(축 셋 × 두 쪽)다.
constexpr usize ClothCcdBoxPlaneCount = 6;

double ClothCcdDot(const Vec3d& a, const Vec3d& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

double ClothCcdSizeSquared(const Vec3d& value) noexcept {
    return value.x * value.x + value.y * value.y + value.z * value.z;
}

double ClothCcdSize(const Vec3d& value) noexcept {
    return math::Sqrt(ClothCcdSizeSquared(value));
}

Vec3d ClothCcdScale(const Vec3d& value, double scale) noexcept {
    return Vec3d(value.x * scale, value.y * scale, value.z * scale);
}

Vec3d ClothCcdAdd(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x + b.x, a.y + b.y, a.z + b.z);
}

Vec3d ClothCcdSubtract(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x - b.x, a.y - b.y, a.z - b.z);
}

// UE TVector<double>::GetSafeNormal이다: s == 1이면 그대로, s < 허용이면 0, 아니면 × (1 / √s).
Vec3d ClothCcdSafeNormal(const Vec3d& value) noexcept {
    const double squared = ClothCcdSizeSquared(value);
    if (squared == 1.0) {
        return value;
    }

    if (squared < ClothCcdSafeNormalTolerance) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    return ClothCcdScale(value, 1.0 / math::Sqrt(squared));
}

// UE TVector<double>::GetUnsafeNormal이다(× (1 / √s)).
Vec3d ClothCcdUnsafeNormal(const Vec3d& value) noexcept {
    return ClothCcdScale(value, 1.0 / math::Sqrt(ClothCcdSizeSquared(value)));
}

Vec3d ClothCcdWiden(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

Vec3 ClothCcdNarrow(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

double ClothCcdSign(double value) noexcept {
    return value > 0.0 ? 1.0 : (value < 0.0 ? -1.0 : 0.0);
}

// 11.6.4절: TSphere::FindClosestIntersectionImp다.
bool ClothCcdSphere(const ClothCollisionShape& shape, const Vec3d& start, const Vec3d& end,
                    double thickness, Vec3d& point) noexcept {
    const Vec3d ray = ClothCcdSubtract(end, start);
    const double length = ClothCcdSize(ray);
    const Vec3d direction = ClothCcdSafeNormal(ray);
    const Vec3d toStart = ClothCcdSubtract(start, shape.point0);
    const double projected = ClothCcdDot(direction, toStart);
    const double radius = static_cast<double>(shape.radiusf0) + thickness;
    const double underRoot = projected * projected - ClothCcdSizeSquared(toStart) + radius * radius;
    if (underRoot < 0.0) {
        return false;
    }

    if (underRoot == 0.0) {
        if (-projected < 0.0 || -projected > length) {
            return false;
        }

        point = ClothCcdAdd(ClothCcdScale(direction, -projected), start);
        return true;
    }

    const double root = math::Sqrt(underRoot);
    const double root1 = -projected + root;
    const double root2 = -projected - root;
    const bool outside1 = root1 < 0.0 || root1 > length;
    const bool outside2 = root2 < 0.0 || root2 > length;
    if (outside1) {
        if (outside2) {
            return false;
        }

        point = ClothCcdAdd(ClothCcdScale(direction, root2), start);
        return true;
    }

    if (outside2) {
        point = ClothCcdAdd(ClothCcdScale(direction, root1), start);
        return true;
    }

    point = ClothCcdAdd(ClothCcdScale(direction, root1 < root2 ? root1 : root2), start);
    return true;
}

// 11.6.5절 끝 판정: 끝이 두께 띠 안쪽이면 끝을 법선으로 두께 면까지 민 점이다.
bool ClothCcdMarchEnd(const Vec3d& end, const Vec3d& endNormal, double endPhi, double thickness,
                      Vec3d& point) noexcept {
    if (!(endPhi < thickness + ClothCcdEpsilon)) {
        return false;
    }

    point = ClothCcdAdd(end, ClothCcdScale(endNormal, -endPhi + thickness));
    return true;
}

// 11.6.5절: FImplicitObject::FindClosestIntersectionImp(φ 행진 — 캡슐·테이퍼드 캡슐)다.
bool ClothCcdMarch(const ClothCollisionShape& shape, const Vec3d& start, const Vec3d& end,
                   double thickness, Vec3d& point) noexcept {
    const Vec3d ray = ClothCcdSubtract(end, start);
    const double length = ClothCcdSize(ray);
    const Vec3d direction = ClothCcdUnsafeNormal(ray);
    Vec3d endNormal;
    const double endPhi = ClothCollisionPhi(shape, end, endNormal);
    Vec3d closest = start;
    Vec3d normal;
    double phi = ClothCollisionPhi(shape, closest, normal);
    while (phi > thickness + ClothCcdEpsilon) {
        closest = ClothCcdAdd(closest, ClothCcdScale(ClothCcdScale(direction, phi - thickness),
                                                     ClothCcdStepMultiplier));
        if (ClothCcdSize(ClothCcdSubtract(closest, start)) > length) {
            return ClothCcdMarchEnd(end, endNormal, endPhi, thickness, point);
        }

        // 걸음이 너무 작으면 앞으로 민다(UE — 두께 면 바로 앞의 교차는 놓칠 수 있다).
        if ((phi - thickness) < ClothCcdNudge) {
            closest = ClothCcdAdd(closest, ClothCcdScale(direction, ClothCcdNudge));
            if (ClothCcdSize(ClothCcdSubtract(closest, start)) > length) {
                return ClothCcdMarchEnd(end, endNormal, endPhi, thickness, point);
            }
        }

        const double next = ClothCollisionPhi(shape, closest, normal);
        if (next >= phi) {
            return ClothCcdMarchEnd(end, endNormal, endPhi, thickness, point);
        }

        phi = next;
    }

    if (phi < thickness + ClothCcdEpsilon) {
        closest = ClothCcdAdd(closest, ClothCcdScale(normal, -phi + thickness));
    }

    point = closest;
    return true;
}

// 11.6.8절: TPlaneConcrete::FindClosestIntersection(두께 0)이다.
bool ClothCcdPlane(const Vec3d& planePoint, const Vec3d& planeNormal, const Vec3d& start,
                   const Vec3d& end, Vec3d& point) noexcept {
    const Vec3d ray = ClothCcdSubtract(end, start);
    const double length = ClothCcdSize(ray);
    const Vec3d direction = ClothCcdSafeNormal(ray);
    // 두께 0이라 두 기준점은 X ± N × 0이다(UE 식 그대로 고른다).
    const Vec3d offset = ClothCcdScale(planeNormal, 0.0);
    const Vec3d positive = ClothCcdAdd(planePoint, offset);
    const Vec3d negative = ClothCcdSubtract(planePoint, offset);
    const Vec3d effective = ClothCcdSize(ClothCcdSubtract(negative, start)) <
                                    ClothCcdSize(ClothCcdSubtract(positive, start))
                                ? negative
                                : positive;
    const Vec3d planeToStart = ClothCcdSubtract(effective, start);
    const double denominator = ClothCcdDot(direction, planeNormal);
    if (denominator == 0.0) {
        if (ClothCcdDot(planeToStart, planeNormal) == 0.0) {
            point = end;
            return true;
        }

        return false;
    }

    const double root = ClothCcdDot(planeToStart, planeNormal) / denominator;
    if (root < 0.0 || root > length) {
        return false;
    }

    point = ClothCcdAdd(ClothCcdScale(direction, root), start);
    return true;
}

// 상자·convex 공통 끝: 거리 오름차순 UE introsort 뒤 φ < t + 1e-4인 첫 점이다.
bool ClothCcdPickHit(const ClothCollisionShape& shape, Span<ClothCcdHit> hits, double thickness,
                     const cloth_convex::ClothConvexFaces* convex, Vec3d& point) noexcept {
    cloth_ue_algo::IntroSort(hits, [](const ClothCcdHit& a, const ClothCcdHit& b) noexcept {
        return a.distance < b.distance;
    });
    for (const ClothCcdHit& hit : hits) {
        Vec3d normal;
        if (ClothCollisionPhi(shape, hit.point, normal, convex) < thickness + ClothCcdEpsilon) {
            point = hit.point;
            return true;
        }
    }

    return false;
}

// 11.6.6절: TAABB::FindClosestIntersectionImp다.
bool ClothCcdBox(const ClothCollisionShape& shape, const Vec3d& start, const Vec3d& end,
                 double thickness, Vec3d& point) noexcept {
    const Vec3d low(shape.point0.x - thickness, shape.point0.y - thickness,
                    shape.point0.z - thickness);
    const Vec3d high(shape.point1.x + thickness, shape.point1.y + thickness,
                     shape.point1.z + thickness);
    ClothCcdHit hits[ClothCcdBoxPlaneCount];
    usize count = 0;
    for (usize axis = 0; axis < 3; ++axis) {
        Vec3d positive(0.0, 0.0, 0.0);
        if (axis == 0) {
            positive.x = 1.0;
        } else if (axis == 1) {
            positive.y = 1.0;
        } else {
            positive.z = 1.0;
        }

        // −축은 세 성분 부호 반전이라 다른 두 성분이 −0이다(Chaos double operator-).
        const Vec3d negative(-positive.x, -positive.y, -positive.z);
        Vec3d hit;
        if (ClothCcdPlane(low, negative, start, end, hit)) {
            hits[count].distance = ClothCcdSize(ClothCcdSubtract(hit, start));
            hits[count].point = hit;
            ++count;
        }

        if (ClothCcdPlane(high, positive, start, end, hit)) {
            hits[count].distance = ClothCcdSize(ClothCcdSubtract(hit, start));
            hits[count].point = hit;
            ++count;
        }
    }

    return ClothCcdPickHit(shape, Span<ClothCcdHit>(hits, count), thickness, nullptr, point);
}

// 11.6.7절: FConvex::FindClosestIntersectionImp다. 두께 평면은 float로 민다.
bool ClothCcdConvex(const ClothCollisionShape& shape, const cloth_convex::ClothConvexFaces& convex,
                    const Vec3d& start, const Vec3d& end, double thickness,
                    Array<ClothCcdHit>& hits, Vec3d& point) noexcept {
    const usize planeCount = convex.planes.Size();
    ROCKS_ASSERT(hits.Capacity() >= planeCount);
    hits.Clear();
    const auto thicknessf = static_cast<float>(thickness);
    for (const cloth_convex::ClothConvexPlane& plane : convex.planes) {
        Vec3 planePoint = plane.point;
        if (thickness > 0.0) {
            planePoint = Vec3(plane.point.x + plane.normal.x * thicknessf,
                              plane.point.y + plane.normal.y * thicknessf,
                              plane.point.z + plane.normal.z * thicknessf);
        }

        Vec3d hit;
        if (ClothCcdPlane(
                Vec3d(static_cast<double>(planePoint.x), static_cast<double>(planePoint.y),
                      static_cast<double>(planePoint.z)),
                Vec3d(static_cast<double>(plane.normal.x), static_cast<double>(plane.normal.y),
                      static_cast<double>(plane.normal.z)),
                start, end, hit)) {
            ClothCcdHit value;
            value.distance = ClothCcdSizeSquared(ClothCcdSubtract(hit, start));
            value.point = hit;
            // 용량을 계약으로 받아 늘지 않는다.
            (void)hits.TryPushBack(value);
        }
    }

    return ClothCcdPickHit(shape, Span<ClothCcdHit>(hits.Data(), hits.Size()), thickness, &convex,
                           point);
}

} // namespace

bool ClothCollisionIntersect(const ClothCollisionShape& shape, const Vec3d& start, const Vec3d& end,
                             double thickness, const cloth_convex::ClothConvexFaces* convex,
                             Array<ClothCcdHit>& hits, Vec3d& point) noexcept {
    // 11.6.3절 1: 시작이 두께 띠 안이면 형상 면으로 당긴다(UE 그대로 — 두께 면이 아니다).
    Vec3d startNormal;
    const double startPhi = ClothCollisionPhi(shape, start, startNormal, convex);
    if (math::Abs(startPhi - thickness) <= ClothCcdEpsilon) {
        point = ClothCcdSubtract(start, ClothCcdScale(startNormal, startPhi));
        return true;
    }

    const Vec3d ray = ClothCcdSubtract(end, start);
    const double lengthSquared = ClothCcdSizeSquared(ray);
    if (lengthSquared < ClothCcdEpsilon * ClothCcdEpsilon) {
        return false;
    }

    Vec3d modifiedEnd = end;
    Vec3d endNormal;
    const double endPhi = ClothCollisionPhi(shape, end, endNormal, convex);
    if (math::Abs(endPhi - thickness) <= ClothCcdEpsilon) {
        const double length = math::Sqrt(lengthSquared);
        const Vec3d direction(ray.x / length, ray.y / length, ray.z / length);
        const double along = ClothCcdDot(direction, endNormal);
        if (math::Abs(along) <= ClothCcdEpsilon) {
            // UE 그대로: 끝 점에 시작 점의 법선·거리를 쓴다(ImplicitObject.cpp:220).
            point = ClothCcdSubtract(end, ClothCcdScale(startNormal, startPhi));
            return true;
        }

        modifiedEnd = ClothCcdAdd(
            end, ClothCcdScale(endNormal, (2.0 * ClothCcdEpsilon) * ClothCcdSign(along)));
    }

    switch (shape.kind) {
    case ClothCollisionShapeKind::Sphere:
        return ClothCcdSphere(shape, start, modifiedEnd, thickness, point);
    case ClothCollisionShapeKind::Capsule:
    case ClothCollisionShapeKind::TaperedCapsule:
        return ClothCcdMarch(shape, start, modifiedEnd, thickness, point);
    case ClothCollisionShapeKind::Box:
        return ClothCcdBox(shape, start, modifiedEnd, thickness, point);
    case ClothCollisionShapeKind::Convex:
        ROCKS_ASSERT(convex != nullptr);
        return ClothCcdConvex(shape, *convex, start, modifiedEnd, thickness, hits, point);
    }

    ROCKS_ASSERT(false);
    return false;
}

namespace {

// 11.6.9절: 형상 범위 하나를 CCD로 건다(입자마다 자기 x·p만 쓰므로 범위마다 돌아도 형상 차례가
// 같다 — 11.7.5절).
void ClothCcdApplyRange(ClothSolverState& state, const Array<ClothCollisionShape>& shapes,
                        const Array<cloth_convex::ClothConvexFaces>& convexes,
                        const ClothCollisionParticles& particles, const ClothSolverLod& lod,
                        float dt, float thickness, float friction) noexcept {
    const auto thicknessd = static_cast<double>(thickness);
    for (uint32 i = lod.offset; i < lod.offset + lod.count; ++i) {
        if (state.invM[i] == 0.0f) {
            continue;
        }

        for (usize j = 0; j < shapes.Size(); ++j) {
            const ClothCollisionShape& shape = shapes[j];
            const cloth_convex::ClothConvexFaces* convex =
                shape.convex >= 0 ? &convexes[static_cast<usize>(shape.convex)] : nullptr;
            // 11.6.9절 1–2: 시작은 직전 틀, 끝은 이번 틀의 형상 공간이다(UE
            // InverseTransformPositionNoScale).
            const Transform3f& previous = particles.lastSubframeTransforms[j];
            const Quat& rotation = particles.r[j];
            const Vec3& origin = particles.x[j];
            const Vec3 start = previous.rotation.UnrotateVector(state.x[i] - previous.translation);
            const Vec3 end = rotation.UnrotateVector(state.p[i] - origin);
            Vec3d contact;
            if (!ClothCollisionIntersect(shape, ClothCcdWiden(start), ClothCcdWiden(end),
                                         thicknessd, convex, state.ccdHits, contact)) {
                continue;
            }

            // 11.6.9절 4–5: 교차 점의 형상 법선으로 교차 점 + 0.1까지 민다.
            Vec3d normal;
            (void)ClothCollisionPhi(shape, contact, normal, convex);
            const Vec3 normalWorld = rotation.RotateVector(ClothCcdNarrow(normal));
            const Vec3 contactWorld = rotation.RotateVector(ClothCcdNarrow(contact)) + origin;
            const Vec3 direction = contactWorld - state.p[i];
            const float depth = normalWorld.x * direction.x + normalWorld.y * direction.y +
                                normalWorld.z * direction.z;
            // UE FMath::Max(0, depth) = (0 >= depth) ? 0 : depth다.
            const float penetration = (0.0f >= depth ? 0.0f : depth) + ClothCcdPointOnPlane;
            state.p[i] = state.p[i] + normalWorld * penetration;

            // 11.6.9절 6: 마찰은 문턱 없이 늘 계산한다.
            const Vec3 toPoint = state.p[i] - origin;
            const Vec3& angular = particles.w[j];
            const Vec3 spin(angular.y * toPoint.z - angular.z * toPoint.y,
                            angular.z * toPoint.x - angular.x * toPoint.z,
                            angular.x * toPoint.y - angular.y * toPoint.x);
            const Vec3 displacement = (state.p[i] - state.x[i]) - (particles.v[j] + spin) * dt;
            const float along = displacement.x * normalWorld.x + displacement.y * normalWorld.y +
                                displacement.z * normalWorld.z;
            const Vec3 tangent = displacement - normalWorld * along;
            const float length =
                math::Sqrt(tangent.x * tangent.x + tangent.y * tangent.y + tangent.z * tangent.z);
            if (length >= ClothCcdSmallLength) {
                const float limit = penetration * friction;
                const float correction = limit <= length ? limit : length;
                state.p[i] = state.p[i] - tangent * (correction / length);
            }
        }
    }
}

} // namespace

void ApplyClothCcdCollisions(ClothSolverState& state, const ClothSolverCloth& cloth,
                             const ClothSolverLod& lod, float dt, float thickness,
                             float friction) noexcept {
    ClothCcdApplyRange(state, cloth.collisionShapes, cloth.collisionConvexes,
                       cloth.collisionParticles, lod, dt, thickness, friction);
    // 11.7.5절: physics asset 형상 뒤 외부 형상이다.
    ROCKS_ASSERT(cloth.externalParticles.x.Size() == state.externalShapes.Size());
    ClothCcdApplyRange(state, state.externalShapes, state.externalConvexes, cloth.externalParticles,
                       lod, dt, thickness, friction);
}

} // namespace rocks::cloth_solver
