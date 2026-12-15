// Physics 모듈 PH12a 컴포넌트 시험이다(Docs/Design/PhysicsModule 11.2.7절 7): PrimitiveComponent의
// LineTraceComponent·SweepComponent·OverlapComponent·충돌까지 거리, body 없는 컴포넌트, weld 자식
// 컴포넌트의 자기 원소. World·컴포넌트 공개 API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Collision/CollisionShape.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MtdResult.h>
#include <World/Physics/QueryParams.h>

using namespace rocks;
namespace physics_primitive_query_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 10.0;
// +X에서 −X로 쏘는 trace(길이 200)다.
constexpr double TraceReach = 100.0;
constexpr double LineHitTime = (TraceReach - BoxHalf) / (2.0 * TraceReach);
constexpr double SweepRadius = 5.0;
constexpr double SweepHitTime = (TraceReach - BoxHalf - SweepRadius) / (2.0 * TraceReach);
// 거리 시험 점 (30, 20, 0)의 최근접점은 (10, 10, 0)이다.
constexpr double PointX = 30.0;
constexpr double PointY = 20.0;
// weld 시험: 루트 구(반경 SphereRadius) 위 z = 100의 자식 상자다.
constexpr double ChildOffset = 100.0;
constexpr double AboveZ = 200.0;
// 자식 윗면에 구가 박히는 깊이(cm)다.
constexpr double ChildProbeDepth = 2.0;
constexpr double TimeTolerance = 1.0e-3;
constexpr double DistanceTolerance = 0.05; // cm(Jolt float·GJK)
constexpr double NormalTolerance = 1.0e-3;

bool StartWorld(BodyWorldFixture& fixture) noexcept {
    return fixture.registered && fixture.world && fixture.world->Initialize() &&
           fixture.world->BeginPlay();
}

ObjectHandle SpawnBox(BodyWorldFixture& fixture) noexcept {
    return fixture.SpawnShape<BoxComponent>([](BoxComponent& box) noexcept {
        box.SetMobility(ComponentMobility::Static);
        (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
    });
}

// 컴포넌트에 질의를 부른다(컴포넌트가 없으면 거짓).
template <class Query>
bool Ask(BodyWorldFixture& fixture, ObjectHandle component, Query&& query) noexcept {
    auto asked = fixture.world->With<PrimitiveComponent>(
        component, [&](PrimitiveComponent& primitive) noexcept { return query(primitive); });
    return asked && asked.Value();
}

bool NearVec(const Vec3d& value, const Vec3d& expected, double tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

} // namespace

// 상자 컴포넌트의 네 API: line·sweep hit(blockingHit 거짓), overlap, 거리·최근접점.
TEST(PhysicsPrimitiveQuery_BoxComponent) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    const ObjectHandle box = SpawnBox(fixture);
    REQUIRE(!box.IsNull());

    const Vec3d start(TraceReach, 0.0, 0.0);
    const Vec3d end(-TraceReach, 0.0, 0.0);
    HitResult line;
    CHECK(Ask(fixture, box, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.LineTraceComponent(line, start, end);
    }));
    CHECK(Near(line.time, LineHitTime, TimeTolerance));
    CHECK(NearVec(line.impactNormal, Vec3d(1.0, 0.0, 0.0), NormalTolerance));
    CHECK(line.component == box);
    CHECK(!line.blockingHit);

    HitResult sweep;
    CHECK(Ask(fixture, box, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.SweepComponent(sweep, start, end, Quatd(),
                                        CollisionShape::Sphere(SweepRadius));
    }));
    CHECK(Near(sweep.time, SweepHitTime, TimeTolerance));
    CHECK(sweep.component == box);

    CHECK(Ask(fixture, box, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.OverlapComponent(Vec3d(BoxHalf, 0.0, 0.0), Quatd(),
                                          CollisionShape::Sphere(SweepRadius));
    }));
    CHECK(!Ask(fixture, box, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.OverlapComponent(start, Quatd(), CollisionShape::Sphere(SweepRadius));
    }));

    const Vec3d point(PointX, PointY, 0.0);
    const double dx = PointX - BoxHalf;
    const double dy = PointY - BoxHalf;
    double squared = -1.0;
    Vec3d closest;
    CHECK(Ask(fixture, box, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.GetSquaredDistanceToCollision(point, squared, closest);
    }));
    CHECK(Near(squared, dx * dx + dy * dy, DistanceTolerance * TraceReach));
    CHECK(NearVec(closest, Vec3d(BoxHalf, BoxHalf, 0.0), DistanceTolerance));
    double distance = -1.0;
    double onBody = -1.0;
    Vec3d pointOnBody;
    CHECK(Ask(fixture, box, [&](PrimitiveComponent& primitive) noexcept {
        distance = primitive.GetDistanceToCollision(point, closest);
        onBody = primitive.GetClosestPointOnCollision(point, pointOnBody);
        return true;
    }));
    CHECK(Near(distance, math::Sqrt(dx * dx + dy * dy), DistanceTolerance));
    CHECK(Near(onBody, distance, DistanceTolerance));
    CHECK(NearVec(pointOnBody, Vec3d(BoxHalf, BoxHalf, 0.0), DistanceTolerance));
}

// body가 없는 컴포넌트(물리 장면 없음)는 모두 거짓이고 거리는 −1이다. out hit는 trace 끝만 채운다.
TEST(PhysicsPrimitiveQuery_NoBodyFindsNothing) {
    BodyWorldFixture fixture(false);
    REQUIRE(StartWorld(fixture));
    const ObjectHandle box = SpawnBox(fixture);
    REQUIRE(!box.IsNull());

    const Vec3d start(TraceReach, 0.0, 0.0);
    const Vec3d end(-TraceReach, 0.0, 0.0);
    HitResult hit;
    double squared = -1.0;
    Vec3d closest;
    double distance = 0.0;
    double onBody = 0.0;
    auto asked =
        fixture.world->With<PrimitiveComponent>(box, [&](PrimitiveComponent& primitive) noexcept {
            CHECK(!primitive.LineTraceComponent(hit, start, end));
            CHECK(hit.traceStart == start && hit.traceEnd == end);
            CHECK(hit.component.IsNull());
            CHECK(!primitive.SweepComponent(hit, start, end, Quatd(),
                                            CollisionShape::Sphere(SweepRadius)));
            CHECK(!primitive.OverlapComponent(Vec3d::Zero(), Quatd(),
                                              CollisionShape::Sphere(SweepRadius)));
            CHECK(!primitive.GetSquaredDistanceToCollision(start, squared, closest));
            distance = primitive.GetDistanceToCollision(start, closest);
            onBody = primitive.GetClosestPointOnCollision(start, closest);
        });
    CHECK(asked);
    CHECK(squared == -1.0);
    CHECK(distance == -1.0);
    CHECK(onBody == -1.0);
}

// weld 자식 컴포넌트의 질의는 자기 원소만 본다: 위에서 쏜 line은 루트는 구 꼭대기, 자식은 상자
// 윗면에 닿는다. 거리도 부분별이다.
TEST(PhysicsPrimitiveQuery_WeldChildUsesOwnPart) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    ObjectHandle root;
    ObjectHandle child;
    const bool spawned = fixture.SpawnAttached<SphereComponent, BoxComponent>(
        root, child,
        [](SphereComponent& sphere) noexcept {
            (void)sphere.SetSphereRadius(static_cast<float>(SphereRadius));
            sphere.SetSimulatePhysics(true);
            sphere.SetEnableGravity(false);
        },
        [](BoxComponent& box) noexcept {
            (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
            (void)box.SetRelativeLocation(Vec3d(0.0, 0.0, ChildOffset));
            box.SetAutoWeld(true);
        });
    REQUIRE(spawned);
    bool welded = false;
    REQUIRE(Apply<PrimitiveComponent>(*fixture.world, child, [&](PrimitiveComponent& primitive) {
        welded = primitive.IsWelded();
    }));
    REQUIRE(welded);

    const Vec3d above(0.0, 0.0, AboveZ);
    const Vec3d below(0.0, 0.0, -AboveZ);
    HitResult rootHit;
    CHECK(Ask(fixture, root, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.LineTraceComponent(rootHit, above, below);
    }));
    CHECK(rootHit.component == root);
    CHECK(Near(rootHit.impactPoint.z, SphereRadius, DistanceTolerance));
    HitResult childHit;
    CHECK(Ask(fixture, child, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.LineTraceComponent(childHit, above, below);
    }));
    CHECK(childHit.component == child);
    CHECK(Near(childHit.impactPoint.z, ChildOffset + BoxHalf, DistanceTolerance));

    double childDistance = -1.0;
    double rootDistance = -1.0;
    Vec3d closest;
    CHECK(Ask(fixture, child, [&](PrimitiveComponent& primitive) noexcept {
        childDistance = primitive.GetDistanceToCollision(above, closest);
        return true;
    }));
    CHECK(Near(childDistance, AboveZ - ChildOffset - BoxHalf, DistanceTolerance));
    CHECK(Ask(fixture, root, [&](PrimitiveComponent& primitive) noexcept {
        rootDistance = primitive.GetDistanceToCollision(above, closest);
        return true;
    }));
    CHECK(Near(rootDistance, AboveZ - SphereRadius, DistanceTolerance));

    // 자식 자리의 구는 자식만 겹친다.
    const Vec3d atChild(0.0, 0.0, ChildOffset);
    CHECK(Ask(fixture, child, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.OverlapComponent(atChild, Quatd(), CollisionShape::Sphere(SweepRadius));
    }));
    CHECK(!Ask(fixture, root, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.OverlapComponent(atChild, Quatd(), CollisionShape::Sphere(SweepRadius));
    }));

    // 자식 윗면에 박힌 구의 MTD는 자식 원소만 본다(+Z로 ChildProbeDepth).
    const Vec3d onChildTop(0.0, 0.0, ChildOffset + BoxHalf + SweepRadius - ChildProbeDepth);
    MtdResult childMtd;
    CHECK(Ask(fixture, child, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.ComputePenetration(childMtd, CollisionShape::Sphere(SweepRadius),
                                            onChildTop, Quatd());
    }));
    CHECK(NearVec(childMtd.direction, Vec3d(0.0, 0.0, 1.0), NormalTolerance));
    CHECK(Near(childMtd.distance, ChildProbeDepth, DistanceTolerance));
    MtdResult rootMtd;
    CHECK(!Ask(fixture, root, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.ComputePenetration(rootMtd, CollisionShape::Sphere(SweepRadius),
                                            onChildTop, Quatd());
    }));

    // 최근접점도 weld 자식은 자기 원소만 본다(UE GetClosestPointOnCollision — 11.2.5절 1).
    Vec3d onChild;
    double childClosest = -1.0;
    CHECK(Ask(fixture, child, [&](PrimitiveComponent& primitive) noexcept {
        childClosest = primitive.GetClosestPointOnCollision(above, onChild);
        return true;
    }));
    CHECK(Near(childClosest, AboveZ - ChildOffset - BoxHalf, DistanceTolerance));
    CHECK(NearVec(onChild, Vec3d(0.0, 0.0, ChildOffset + BoxHalf), DistanceTolerance));
}

} // namespace physics_primitive_query_tests_file
