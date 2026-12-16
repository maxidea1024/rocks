#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothCollisionData.h>
#include "../Private/ClothCollisionCcd.h"
#include "../Private/ClothSolverInternal.h"

// 천 CCD 시험이다(Docs/Design/ClothSimulation 11.6.11절): 교차 식(CX5e1 — 공통 머리, 구, φ 행진
// 기본 본체, 상자, convex, 평면)과 CCD 규칙(CX5e2 — 뚫기, 단위 대조).
using namespace rocks;

namespace cloth_collision_ccd_tests_file {

namespace {

constexpr double CcdCaseEpsilon = 1.0e-4;
constexpr usize CcdCaseFaceCount = 6;
constexpr uint32 CcdCaseFaceVertices = 4;
constexpr usize CcdCaseCornerCount = 8;
const int32 CcdCaseFaceIndices[] = {1, 3, 7, 5, 0, 4, 6, 2, 2, 6, 7, 3,
                                    0, 1, 5, 4, 4, 5, 7, 6, 0, 2, 3, 1};
const Vec3d CcdCaseNormals[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(-1.0, 0.0, 0.0),
                                Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, -1.0, 0.0),
                                Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, -1.0)};

bool CcdCaseSameDouble(double a, double b) noexcept {
    return platform::BitCast<uint64>(a) == platform::BitCast<uint64>(b);
}

bool CcdCaseSame(const Vec3d& a, const Vec3d& b) noexcept {
    return CcdCaseSameDouble(a.x, b.x) && CcdCaseSameDouble(a.y, b.y) &&
           CcdCaseSameDouble(a.z, b.z);
}

bool CcdCaseNear(const Vec3d& a, const Vec3d& b, double tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
           math::Abs(a.z - b.z) <= tolerance;
}

// 형상 목록 규칙(배율 1)으로 만든 형상들이다.
struct CcdCaseShapes {
    CcdCaseShapes() noexcept : collision(allocator), shapes(allocator), convexes(allocator) {
    }

    bool Build() noexcept {
        return static_cast<bool>(cloth_solver::BuildClothCollisionShapes(
            collision, Vec3d(1.0, 1.0, 1.0), 1.0, shapes, convexes));
    }

    SystemAllocator allocator;
    ClothCollisionData collision;
    Array<ClothCollisionShape> shapes;
    Array<cloth_convex::ClothConvexFaces> convexes;
};

bool CcdCaseSphere(ClothCollisionData& collision, const Vec3d& center, float radius) noexcept {
    ClothCollisionSphere sphere;
    sphere.bone = -1;
    sphere.localPosition = center;
    sphere.radius = radius;
    return collision.spheres.TryPushBack(sphere).IsOk();
}

bool CcdCaseConnected(ClothCollisionData& collision, const Vec3d& p0, float r0, const Vec3d& p1,
                      float r1) noexcept {
    const auto first = static_cast<int32>(collision.spheres.Size());
    ClothCollisionConnection connection;
    connection.sphere0 = first;
    connection.sphere1 = first + 1;
    return CcdCaseSphere(collision, p0, r0) && CcdCaseSphere(collision, p1, r1) &&
           collision.connections.TryPushBack(connection).IsOk();
}

bool CcdCaseBox(ClothCollisionData& collision, const Vec3d& half) noexcept {
    ClothCollisionBox box;
    box.bone = -1;
    box.localPosition = Vec3d(0.0, 0.0, 0.0);
    box.halfExtents = half;
    return collision.boxes.TryPushBack(box).IsOk();
}

// 축 정렬 상자 모양 convex 원천이다(면 차례 +X·−X·+Y·−Y·+Z·−Z).
bool CcdCaseConvex(ClothCollisionData& collision, const Vec3d& low, const Vec3d& high) noexcept {
    auto made = collision.convexes.TryEmplaceBack(collision.convexes.GetAllocator());
    if (!made) {
        return false;
    }

    ClothCollisionConvex& convex = *made.Value();
    for (usize index = 0; index < CcdCaseCornerCount; ++index) {
        const Vec3d point((index & 1) != 0 ? high.x : low.x, (index & 2) != 0 ? high.y : low.y,
                          (index & 4) != 0 ? high.z : low.z);
        if (!convex.surfacePoints.TryPushBack(point)) {
            return false;
        }
    }

    for (usize face = 0; face < CcdCaseFaceCount; ++face) {
        const usize first = face * CcdCaseFaceVertices;
        ClothCollisionConvexFace value;
        value.normal = CcdCaseNormals[face];
        value.w =
            Dot(convex.surfacePoints[static_cast<usize>(CcdCaseFaceIndices[first])], value.normal);
        value.firstIndex = static_cast<uint32>(first);
        value.indexCount = CcdCaseFaceVertices;
        if (!convex.faceIndices.TryAppend(
                Span<const int32>(CcdCaseFaceIndices + first, CcdCaseFaceVertices)) ||
            !convex.faces.TryPushBack(value)) {
            return false;
        }
    }

    return true;
}

// 교차 하나를 부른다(convex면 그 자료와 평면 수만큼의 작업 배열).
bool CcdCaseIntersect(const CcdCaseShapes& rig, usize index, const Vec3d& start, const Vec3d& end,
                      double thickness, Vec3d& point) noexcept {
    const ClothCollisionShape& shape = rig.shapes[index];
    const cloth_convex::ClothConvexFaces* convex =
        shape.convex >= 0 ? &rig.convexes[static_cast<usize>(shape.convex)] : nullptr;
    SystemAllocator allocator;
    Array<cloth_solver::ClothCcdHit> hits(allocator);
    if (convex != nullptr && !hits.TryReserve(convex->planes.Size())) {
        return false;
    }

    return cloth_solver::ClothCollisionIntersect(shape, start, end, thickness, convex, hits, point);
}

double CcdCasePhi(const CcdCaseShapes& rig, usize index, const Vec3d& point,
                  Vec3d& normal) noexcept {
    const ClothCollisionShape& shape = rig.shapes[index];
    const cloth_convex::ClothConvexFaces* convex =
        shape.convex >= 0 ? &rig.convexes[static_cast<usize>(shape.convex)] : nullptr;
    return cloth_solver::ClothCollisionPhi(shape, point, normal, convex);
}

// 11.6.5절 φ 행진을 시험 안에서 따로 적은 것이다(머리가 끝을 옮기지 않는 입력에만 쓴다).
bool CcdCaseReferenceMarch(const ClothCollisionShape& shape, const Vec3d& start, const Vec3d& end,
                           double thickness, Vec3d& point) noexcept {
    const Vec3d ray(end.x - start.x, end.y - start.y, end.z - start.z);
    const double length = math::Sqrt(ray.x * ray.x + ray.y * ray.y + ray.z * ray.z);
    const double inverse = 1.0 / math::Sqrt(ray.x * ray.x + ray.y * ray.y + ray.z * ray.z);
    const Vec3d direction(ray.x * inverse, ray.y * inverse, ray.z * inverse);
    Vec3d endNormal;
    const double endPhi = cloth_solver::ClothCollisionPhi(shape, end, endNormal);
    const auto endResult = [&]() noexcept {
        if (endPhi < thickness + CcdCaseEpsilon) {
            const double push = -endPhi + thickness;
            point = Vec3d(end.x + endNormal.x * push, end.y + endNormal.y * push,
                          end.z + endNormal.z * push);
            return true;
        }

        return false;
    };
    const auto travelled = [&](const Vec3d& q) noexcept {
        const Vec3d d(q.x - start.x, q.y - start.y, q.z - start.z);
        return math::Sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    };
    Vec3d q = start;
    Vec3d normal;
    double phi = cloth_solver::ClothCollisionPhi(shape, q, normal);
    const double half = static_cast<double>(0.5f);
    while (phi > thickness + CcdCaseEpsilon) {
        const double gap = phi - thickness;
        q = Vec3d(q.x + (direction.x * gap) * half, q.y + (direction.y * gap) * half,
                  q.z + (direction.z * gap) * half);
        if (travelled(q) > length) {
            return endResult();
        }

        if (gap < 1.0e-2) {
            q = Vec3d(q.x + direction.x * 1.0e-2, q.y + direction.y * 1.0e-2,
                      q.z + direction.z * 1.0e-2);
            if (travelled(q) > length) {
                return endResult();
            }
        }

        const double next = cloth_solver::ClothCollisionPhi(shape, q, normal);
        if (next >= phi) {
            return endResult();
        }

        phi = next;
    }

    if (phi < thickness + CcdCaseEpsilon) {
        const double push = -phi + thickness;
        q = Vec3d(q.x + normal.x * push, q.y + normal.y * push, q.z + normal.z * push);
    }

    point = q;
    return true;
}

// 직전·이번 틀과 속도다(직전 틀은 lastSubframeTransforms 자리).
struct CcdCaseFrame {
    Vec3 previousX;
    Quat previousR;
    Vec3 x;
    Quat r;
    Vec3 v;
    Vec3 w;
};

// 시험 안 모델이 지난 갈래다.
struct CcdCaseBranches {
    bool hit = false;
    uint32 hitCount = 0;
    bool partial = false;
    bool full = false;
};

// 상태를 직접 세워 제품 규칙을 한 번 부른다(ccd면 CCD 규칙, 아니면 11.4절 규칙). convex 없는
// 형상만 쓴다.
bool CcdCaseRule(const CcdCaseShapes& rig, const Vec3* p, const Vec3* x, const float* invM,
                 usize count, const CcdCaseFrame& frame, float dt, float thickness, float friction,
                 bool ccd, Vec3* out) noexcept {
    SystemAllocator allocator;
    ClothSolverState state(allocator);
    for (usize i = 0; i < count; ++i) {
        if (!state.p.TryPushBack(p[i]) || !state.x.TryPushBack(x[i]) ||
            !state.invM.TryPushBack(invM[i])) {
            return false;
        }
    }

    ClothSolverCloth cloth(allocator);
    ClothCollisionParticles& particles = cloth.collisionParticles;
    for (const ClothCollisionShape& shape : rig.shapes) {
        if (shape.convex >= 0 || !cloth.collisionShapes.TryPushBack(shape) ||
            !particles.x.TryPushBack(frame.x) || !particles.r.TryPushBack(frame.r) ||
            !particles.v.TryPushBack(frame.v) || !particles.w.TryPushBack(frame.w) ||
            !particles.lastSubframeTransforms.TryPushBack(
                Transform3f(frame.previousR, frame.previousX, Vec3(1.0f, 1.0f, 1.0f)))) {
            return false;
        }
    }

    ClothSolverLod lod(allocator);
    lod.offset = 0;
    lod.count = static_cast<uint32>(count);
    if (ccd) {
        cloth_solver::ApplyClothCcdCollisions(state, cloth, lod, dt, thickness, friction);
    } else {
        cloth_solver::ApplyClothCollisions(state, cloth, lod, dt, thickness, friction);
    }

    for (usize i = 0; i < count; ++i) {
        out[i] = state.p[i];
    }

    return true;
}

Vec3d CcdCaseWiden(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

Vec3 CcdCaseNarrow(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

// 11.6.9절 식을 시험 안에서 따로 계산한다(역회전은 켤레 회전, 교차는 CX5e1 함수).
void CcdCaseReference(const CcdCaseShapes& rig, Vec3* p, const Vec3* x, const float* invM,
                      usize count, const CcdCaseFrame& frame, float dt, float thickness,
                      float friction, CcdCaseBranches& branches) noexcept {
    SystemAllocator allocator;
    Array<cloth_solver::ClothCcdHit> hits(allocator);
    for (usize i = 0; i < count; ++i) {
        if (invM[i] == 0.0f) {
            continue;
        }

        for (const ClothCollisionShape& shape : rig.shapes) {
            const Vec3 start = frame.previousR.Conjugate().RotateVector(x[i] - frame.previousX);
            const Vec3 end = frame.r.Conjugate().RotateVector(p[i] - frame.x);
            Vec3d contact;
            if (!cloth_solver::ClothCollisionIntersect(
                    shape, CcdCaseWiden(start), CcdCaseWiden(end), static_cast<double>(thickness),
                    nullptr, hits, contact)) {
                continue;
            }

            branches.hit = true;
            ++branches.hitCount;
            Vec3d normal;
            (void)cloth_solver::ClothCollisionPhi(shape, contact, normal);
            const Vec3 n = frame.r.RotateVector(CcdCaseNarrow(normal));
            const Vec3 c = frame.r.RotateVector(CcdCaseNarrow(contact)) + frame.x;
            const Vec3 d = c - p[i];
            const float depth = n.x * d.x + n.y * d.y + n.z * d.z;
            const float penetration = (depth > 0.0f ? depth : 0.0f) + 0.1f;
            p[i] = p[i] + n * penetration;
            const Vec3 arm = p[i] - frame.x;
            const Vec3 cross(frame.w.y * arm.z - frame.w.z * arm.y,
                             frame.w.z * arm.x - frame.w.x * arm.z,
                             frame.w.x * arm.y - frame.w.y * arm.x);
            const Vec3 delta = (p[i] - x[i]) - (frame.v + cross) * dt;
            const float along = delta.x * n.x + delta.y * n.y + delta.z * n.z;
            const Vec3 tangent = delta - n * along;
            const float length =
                math::Sqrt(tangent.x * tangent.x + tangent.y * tangent.y + tangent.z * tangent.z);
            if (!(length >= 1.0e-8f)) {
                continue;
            }

            const float limit = penetration * friction;
            if (limit <= length) {
                branches.partial = true;
            } else {
                branches.full = true;
            }

            const float correction = limit <= length ? limit : length;
            p[i] = p[i] - tangent * (correction / length);
        }
    }
}

bool CcdCaseSameVec(const Vec3& a, const Vec3& b) noexcept {
    return platform::BitCast<uint32>(a.x) == platform::BitCast<uint32>(b.x) &&
           platform::BitCast<uint32>(a.y) == platform::BitCast<uint32>(b.y) &&
           platform::BitCast<uint32>(a.z) == platform::BitCast<uint32>(b.z);
}

constexpr float CcdCaseDelta = 1.0f / 60.0f;

} // namespace

// 구(11.6.4절): 두 근이 모두 선분 안이면 가까운 근, 시작이 안이면 먼 근, 놓침·접선·못 미침.
TEST(ClothCollisionCcd_Sphere) {
    CcdCaseShapes rig;
    REQUIRE(CcdCaseSphere(rig.collision, Vec3d(0.0, 0.0, 0.0), 2.0f));
    REQUIRE(rig.Build());
    REQUIRE(rig.shapes.Size() == 1);
    Vec3d point(9.0, 9.0, 9.0);

    // 지나감: 반경 2 + 두께 1 = 3, 가까운 근 7.
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(-10.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0), 1.0, point));
    CHECK(CcdCaseSame(point, Vec3d(-3.0, 0.0, 0.0)));

    // 시작이 안: 작은 근이 음수라 큰 근이다.
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0), 1.0, point));
    CHECK(CcdCaseSame(point, Vec3d(3.0, 0.0, 0.0)));

    // 접선: 판별식이 정확히 0이다.
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(-10.0, 3.0, 0.0), Vec3d(10.0, 3.0, 0.0), 1.0, point));
    CHECK(CcdCaseSame(point, Vec3d(0.0, 3.0, 0.0)));

    // 놓침과 못 미침은 점을 바꾸지 않는다.
    point = Vec3d(9.0, 9.0, 9.0);
    CHECK(!CcdCaseIntersect(rig, 0, Vec3d(-10.0, 5.0, 0.0), Vec3d(10.0, 5.0, 0.0), 1.0, point));
    CHECK(!CcdCaseIntersect(rig, 0, Vec3d(-10.0, 0.0, 0.0), Vec3d(-8.0, 0.0, 0.0), 1.0, point));
    CHECK(CcdCaseSame(point, Vec3d(9.0, 9.0, 9.0)));
}

// 공통 머리(11.6.3절): 시작 띠 → 형상 면, 짧은 선분 → 거짓, 끝 띠·평행 → 끝 − 시작 n·φ, 끝 띠·
// 비평행 → 끝을 2ε 밀어 본체.
TEST(ClothCollisionCcd_Head) {
    CcdCaseShapes rig;
    REQUIRE(CcdCaseSphere(rig.collision, Vec3d(0.0, 0.0, 0.0), 2.0f));
    REQUIRE(rig.Build());
    Vec3d point;
    Vec3d normal;

    const Vec3d bandStart(3.00005, 0.0, 0.0);
    const double bandPhi = CcdCasePhi(rig, 0, bandStart, normal);
    REQUIRE(math::Abs(bandPhi - 1.0) <= CcdCaseEpsilon);
    REQUIRE(CcdCaseIntersect(rig, 0, bandStart, Vec3d(-10.0, 0.0, 0.0), 1.0, point));
    CHECK(
        CcdCaseSame(point, Vec3d(bandStart.x - normal.x * bandPhi, bandStart.y - normal.y * bandPhi,
                                 bandStart.z - normal.z * bandPhi)));

    CHECK(!CcdCaseIntersect(rig, 0, Vec3d(10.0, 0.0, 0.0), Vec3d(10.0, 0.0, 5.0e-5), 1.0, point));

    // 끝이 띠 안이고 선분이 띠와 거의 평행이면 끝에 시작 점의 n·φ를 쓴다(UE 그대로).
    const Vec3d parallelStart(-10.0, 3.0, 0.0);
    const Vec3d parallelEnd(0.0, 3.00005, 0.0);
    const double startPhi = CcdCasePhi(rig, 0, parallelStart, normal);
    REQUIRE(CcdCaseIntersect(rig, 0, parallelStart, parallelEnd, 1.0, point));
    CHECK(CcdCaseSame(point, Vec3d(parallelEnd.x - normal.x * startPhi,
                                   parallelEnd.y - normal.y * startPhi,
                                   parallelEnd.z - normal.z * startPhi)));

    // 비평행이면 끝을 띠 밖으로 밀고 본체가 두께 면 점을 찾는다.
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(10.0, 0.0, 0.0), Vec3d(3.00005, 0.0, 0.0), 1.0, point));
    CHECK(CcdCaseNear(point, Vec3d(3.0, 0.0, 0.0), 1.0e-12));
    CHECK(!CcdCaseIntersect(rig, 0, Vec3d(10.0, 0.0, 0.0), Vec3d(3.0002, 0.0, 0.0), 1.0, point));
}

// φ 행진(11.6.5절): 캡슐·테이퍼드 캡슐 결과가 시험 안 행진과 bit로 같고, 지나가면 두께 면 위,
// 비껴가면 거짓이다.
TEST(ClothCollisionCcd_March) {
    CcdCaseShapes rig;
    REQUIRE(
        CcdCaseConnected(rig.collision, Vec3d(0.0, 0.0, -5.0), 1.0f, Vec3d(0.0, 0.0, 5.0), 1.0f));
    REQUIRE(
        CcdCaseConnected(rig.collision, Vec3d(0.0, 0.0, -5.0), 1.0f, Vec3d(0.0, 0.0, 5.0), 2.0f));
    REQUIRE(rig.Build());
    REQUIRE(rig.shapes.Size() == 2);
    REQUIRE(rig.shapes[0].kind == ClothCollisionShapeKind::Capsule);
    REQUIRE(rig.shapes[1].kind == ClothCollisionShapeKind::TaperedCapsule);
    const double thickness = 0.5;
    struct Segment {
        Vec3d start;
        Vec3d end;
    };
    const Segment segments[] = {
        {Vec3d(10.0, 0.0, 0.0), Vec3d(-10.0, 0.0, 0.0)},
        {Vec3d(10.0, 0.3, 1.0), Vec3d(-10.0, -0.7, 2.5)},
        {Vec3d(10.0, 0.0, 0.0), Vec3d(1.495, 0.0, 0.0)},
        {Vec3d(10.0, 0.0, 10.0), Vec3d(-10.0, 0.0, 10.0)},
        {Vec3d(10.0, 0.0, 0.0), Vec3d(4.0, 0.0, 0.0)},
    };
    for (usize shape = 0; shape < 2; ++shape) {
        for (const Segment& segment : segments) {
            Vec3d point(7.0, 7.0, 7.0);
            Vec3d expected(7.0, 7.0, 7.0);
            const bool hit =
                CcdCaseIntersect(rig, shape, segment.start, segment.end, thickness, point);
            const bool reference = CcdCaseReferenceMarch(rig.shapes[shape], segment.start,
                                                         segment.end, thickness, expected);
            CHECK(hit == reference);
            CHECK(CcdCaseSame(point, expected));
        }
    }

    // 지나가는 선분의 점은 두께 면 위다.
    Vec3d point;
    Vec3d normal;
    REQUIRE(CcdCaseIntersect(rig, 0, segments[0].start, segments[0].end, thickness, point));
    CHECK(math::Abs(CcdCasePhi(rig, 0, point, normal) - thickness) <= CcdCaseEpsilon);
    CHECK(point.x > 1.0);

    // 위로 비껴가는 선분과 못 미치는 선분은 거짓이다.
    CHECK(!CcdCaseIntersect(rig, 0, segments[3].start, segments[3].end, thickness, point));
    CHECK(!CcdCaseIntersect(rig, 0, segments[4].start, segments[4].end, thickness, point));
}

// 상자(11.6.6절): 한 면 교차는 두께 평면 위, 시작이 안이면 나가는 면, 두께 있는 모서리는 부푼
// 평면 교차점이 둥근 모서리 밖이라 놓친다(UE 그대로), 두께 0 모서리는 모서리 점, 면 안 평행 선분.
TEST(ClothCollisionCcd_Box) {
    CcdCaseShapes rig;
    REQUIRE(CcdCaseBox(rig.collision, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(rig.Build());
    REQUIRE(rig.shapes.Size() == 1 && rig.shapes[0].kind == ClothCollisionShapeKind::Box);
    Vec3d point;
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(5.0, 0.2, 0.3), Vec3d(-5.0, 0.2, 0.3), 0.5, point));
    CHECK(CcdCaseSame(point, Vec3d(1.5, 0.2, 0.3)));
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(0.0, 0.0, 0.0), Vec3d(5.0, 0.0, 0.0), 0.5, point));
    CHECK(CcdCaseSame(point, Vec3d(1.5, 0.0, 0.0)));
    CHECK(!CcdCaseIntersect(rig, 0, Vec3d(5.0, 5.0, 0.0), Vec3d(-5.0, -5.0, 0.0), 0.5, point));
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(5.0, 5.0, 0.0), Vec3d(-5.0, -5.0, 0.0), 0.0, point));
    CHECK(CcdCaseNear(point, Vec3d(1.0, 1.0, 0.0), 1.0e-12));
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(1.0, -5.0, 0.0), Vec3d(1.0, 5.0, 0.0), 0.0, point));
    CHECK(CcdCaseSame(point, Vec3d(1.0, -1.0, 0.0)));
    CHECK(!CcdCaseIntersect(rig, 0, Vec3d(5.0, 3.0, 0.0), Vec3d(-5.0, 3.0, 0.0), 0.5, point));
}

// convex(11.6.7절): 두께 평면은 float로 민 점이다(double 1.1이 아니라 float(1 + 0.1f)), 두께 0은
// 면 평면, 평면 없는 convex는 거짓이다.
TEST(ClothCollisionCcd_Convex) {
    CcdCaseShapes rig;
    REQUIRE(CcdCaseConvex(rig.collision, Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(rig.Build());
    REQUIRE(rig.shapes.Size() == 1 && rig.shapes[0].kind == ClothCollisionShapeKind::Convex);
    Vec3d point;
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(5.0, 0.2, 0.3), Vec3d(-5.0, 0.2, 0.3), 0.5, point));
    CHECK(CcdCaseSame(point, Vec3d(1.5, 0.2, 0.3)));
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(5.0, 0.2, 0.3), Vec3d(-5.0, 0.2, 0.3), 0.0, point));
    CHECK(CcdCaseSame(point, Vec3d(1.0, 0.2, 0.3)));
    REQUIRE(CcdCaseIntersect(rig, 0, Vec3d(5.0, 0.2, 0.3), Vec3d(-5.0, 0.2, 0.3), 0.1, point));
    CHECK(point.x == static_cast<double>(1.0f + 0.1f));
    CHECK(!(point.x == 1.1));
    CHECK(!CcdCaseIntersect(rig, 0, Vec3d(5.0, 3.0, 0.0), Vec3d(-5.0, 3.0, 0.0), 0.5, point));

    ClothCollisionShape planeless;
    planeless.kind = ClothCollisionShapeKind::Convex;
    planeless.convex = 0;
    SystemAllocator allocator;
    cloth_convex::ClothConvexFaces empty(allocator);
    Array<cloth_solver::ClothCcdHit> hits(allocator);
    CHECK(!cloth_solver::ClothCollisionIntersect(planeless, Vec3d(5.0, 0.0, 0.0),
                                                 Vec3d(-5.0, 0.0, 0.0), 0.5, &empty, hits, point));
}

// 뚫기(11.6.11절): 한 substep에 얇은 상자를 지난 입자는 11.4절 규칙으로는 그대로이고 CCD 규칙은
// 윗면(두께 면 교차 점 + 0.1)으로 되돌린다.
TEST(ClothCollisionCcd_Tunnel) {
    CcdCaseShapes rig;
    REQUIRE(CcdCaseBox(rig.collision, Vec3d(50.0, 50.0, 0.5)));
    REQUIRE(rig.Build());
    const CcdCaseFrame frame{Vec3(0.0f, 0.0f, 0.0f), Quat::Identity(),
                             Vec3(0.0f, 0.0f, 0.0f), Quat::Identity(),
                             Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
    const Vec3 previous[] = {Vec3(1.0f, 2.0f, 3.0f)};
    const Vec3 predicted[] = {Vec3(1.0f, 2.0f, -5.0f)};
    const float invM[] = {1.0f};
    Vec3 particle[1];
    REQUIRE(CcdCaseRule(rig, predicted, previous, invM, 1, frame, CcdCaseDelta, 1.0f, 0.8f, false,
                        particle));
    CHECK(CcdCaseSameVec(particle[0], predicted[0]));
    REQUIRE(CcdCaseRule(rig, predicted, previous, invM, 1, frame, CcdCaseDelta, 1.0f, 0.8f, true,
                        particle));
    CHECK(CcdCaseSameVec(particle[0], Vec3(1.0f, 2.0f, -5.0f + (6.5f + 0.1f))));
    CHECK(particle[0].z > 1.5f);
}

// 단위 대조(11.6.9절): 상태를 직접 세워 규칙을 한 번 부른 결과가 시험 안 계산과 bit로 같다. 상자
// 틀은 마찰 부분·완전 두 갈래, 구 틀은 직전·이번 틀이 다르고 회전·속도가 있다. 역질량 0과 놓친
// 입자는 그대로다.
TEST(ClothCollisionCcd_Direct) {
    constexpr usize count = 4;
    const float invM[] = {1.0f, 1.0f, 0.0f, 1.0f};
    CcdCaseBranches branches;

    CcdCaseShapes box;
    REQUIRE(CcdCaseBox(box.collision, Vec3d(1.0, 1.0, 1.0)));
    REQUIRE(box.Build());
    const CcdCaseFrame still{Vec3(0.0f, 0.0f, 0.0f), Quat::Identity(),
                             Vec3(0.0f, 0.0f, 0.0f), Quat::Identity(),
                             Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
    const Vec3 boxPrevious[] = {Vec3(0.2f, 0.0f, 5.0f), Vec3(-3.0f, 0.0f, 5.0f),
                                Vec3(0.0f, 0.0f, 5.0f), Vec3(5.0f, 5.0f, 5.0f)};
    const Vec3 boxPredicted[] = {Vec3(0.6f, 0.0f, -5.0f), Vec3(5.0f, 0.0f, -5.0f),
                                 Vec3(0.0f, 0.0f, -5.0f), Vec3(5.0f, 5.0f, 4.0f)};
    Vec3 actual[count];
    REQUIRE(CcdCaseRule(box, boxPredicted, boxPrevious, invM, count, still, CcdCaseDelta, 0.5f,
                        0.4f, true, actual));
    Vec3 expected[count] = {boxPredicted[0], boxPredicted[1], boxPredicted[2], boxPredicted[3]};
    CcdCaseReference(box, expected, boxPrevious, invM, count, still, CcdCaseDelta, 0.5f, 0.4f,
                     branches);
    for (usize i = 0; i < count; ++i) {
        CHECK(CcdCaseSameVec(actual[i], expected[i]));
    }

    CHECK(!CcdCaseSameVec(actual[0], boxPredicted[0]));
    CHECK(CcdCaseSameVec(actual[2], boxPredicted[2]));
    CHECK(CcdCaseSameVec(actual[3], boxPredicted[3]));
    CHECK(branches.partial);
    CHECK(branches.full);

    CcdCaseShapes sphere;
    REQUIRE(CcdCaseSphere(sphere.collision, Vec3d(0.0, 0.0, 0.0), 2.0f));
    REQUIRE(sphere.Build());
    // 직전 틀 z축 20°, 이번 틀 z축 30° 회전이다.
    const CcdCaseFrame moving{Vec3(0.5f, 0.0f, 0.0f), Quat(0.0f, 0.0f, 0.17364818f, 0.98480775f),
                              Vec3(0.7f, 0.1f, 0.0f), Quat(0.0f, 0.0f, 0.25881904f, 0.96592583f),
                              Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 2.0f)};
    const Vec3 spherePrevious[] = {Vec3(6.0f, 0.2f, 0.1f), Vec3(0.7f, 0.1f, 6.0f),
                                   Vec3(6.0f, 0.0f, 0.0f), Vec3(9.0f, 9.0f, 9.0f)};
    const Vec3 spherePredicted[] = {Vec3(-4.0f, 0.3f, 0.2f), Vec3(0.8f, 0.2f, -1.0f),
                                    Vec3(-6.0f, 0.0f, 0.0f), Vec3(9.0f, 9.0f, 8.0f)};
    CcdCaseBranches sphereBranches;
    REQUIRE(CcdCaseRule(sphere, spherePredicted, spherePrevious, invM, count, moving, CcdCaseDelta,
                        0.5f, 0.3f, true, actual));
    Vec3 model[count] = {spherePredicted[0], spherePredicted[1], spherePredicted[2],
                         spherePredicted[3]};
    CcdCaseReference(sphere, model, spherePrevious, invM, count, moving, CcdCaseDelta, 0.5f, 0.3f,
                     sphereBranches);
    for (usize i = 0; i < count; ++i) {
        CHECK(CcdCaseSameVec(actual[i], model[i]));
    }

    CHECK(sphereBranches.hit);
    CHECK(!CcdCaseSameVec(actual[0], spherePredicted[0]));
    CHECK(!CcdCaseSameVec(actual[1], spherePredicted[1]));
    CHECK(CcdCaseSameVec(actual[2], spherePredicted[2]));
}

// 겹친 두 형상(11.6.9절): 형상 차례(구 → 상자)로 하나씩 고친 끝점을 다음 형상의 끝으로 쓴다. 입자
// 0은 구에 막힌 뒤 그 끝이 상자 안이라 상자 윗면으로 다시 올라가고, 입자 1은 상자만 지난다.
TEST(ClothCollisionCcd_TwoShapes) {
    CcdCaseShapes rig;
    REQUIRE(CcdCaseSphere(rig.collision, Vec3d(0.0, 0.0, 0.0), 1.0f));
    REQUIRE(CcdCaseBox(rig.collision, Vec3d(2.0, 2.0, 1.8)));
    REQUIRE(rig.Build());
    REQUIRE(rig.shapes.Size() == 2);
    const CcdCaseFrame still{Vec3(0.0f, 0.0f, 0.0f), Quat::Identity(),
                             Vec3(0.0f, 0.0f, 0.0f), Quat::Identity(),
                             Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f)};
    constexpr usize count = 2;
    const float invM[] = {1.0f, 1.0f};
    const Vec3 previous[] = {Vec3(0.2f, 0.0f, 5.0f), Vec3(1.8f, 0.0f, 5.0f)};
    const Vec3 predicted[] = {Vec3(0.6f, 0.0f, -5.0f), Vec3(1.9f, 0.0f, -5.0f)};
    Vec3 actual[count];
    REQUIRE(CcdCaseRule(rig, predicted, previous, invM, count, still, CcdCaseDelta, 0.5f, 0.3f,
                        true, actual));
    Vec3 expected[count] = {predicted[0], predicted[1]};
    CcdCaseBranches branches;
    CcdCaseReference(rig, expected, previous, invM, count, still, CcdCaseDelta, 0.5f, 0.3f,
                     branches);
    for (usize i = 0; i < count; ++i) {
        CHECK(CcdCaseSameVec(actual[i], expected[i]));
    }

    // 입자 0은 두 형상, 입자 1은 상자 하나다. 둘 다 상자 두께 윗면(2.3) 위다.
    CHECK(branches.hitCount == 3);
    CHECK(actual[0].z > 2.3f && actual[1].z > 2.3f);
}

} // namespace cloth_collision_ccd_tests_file
