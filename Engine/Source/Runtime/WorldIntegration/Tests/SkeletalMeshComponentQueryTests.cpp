// SkeletalMeshComponent 컴포넌트 질의의 body별 판정 시험이다(Docs/Design/PhysicsModule 9.9.2절
// PH9e3 — UE ComponentSweepMulti·ComponentOverlapMultiImpl): sweep 이동은 뼈 body의 실제 자리로
// 쓸려 컴포넌트 원점 경로 밖의 뼈 body로도 막히고, body마다 결과를 시간순으로 합친다. 컴포넌트를
// 돌리면 뼈 자리도 돈다. overlap·채널 overlap은 body마다 하고 같은 상대는 하나로 합친다. body
// 상대 자세는 질의 회전과 순서대로 합성하고(긴 상자 body), 시뮬레이션 중이면 시뮬레이션 자세를
// 쓴다. 서로 겹친 자기 body는 결과에 없다. physics asset body가 없으면 결과가 없고 per-poly는
// body별 경로가 아니다. 시험 뼈는 root(0)·arm(x 10)·hand(x 20), body는 반경 2 구다.
#include "RagdollTestSupport.h"

#include <Collision/CollisionShape.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/ScopedMovementUpdate.h>

namespace rocks::test::skeletal_mesh_component_query_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BodyRadius;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::MissingBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using skinned_mesh_component_tests_file::EmptyActor;

namespace {

// 장애물 상자 반폭과 hand 뼈 x(root에서 두 뼈 간격)다.
constexpr double ObstacleHalf = 5.0;
constexpr double HandX = BoneSpacing * 2.0;
// sweep 이동 거리와 장애물 중심 거리(이동 축)다.
constexpr double SweepDistance = 100.0;
constexpr double FarObstacle = 50.0;
constexpr double NearObstacle = 30.0;
// 다른 자세 overlap 질의 거리다.
constexpr double FarPoseY = 200.0;
// 돌린 컴포넌트의 yaw(도)와 질의 pitch(도)다.
constexpr double TurnYaw = 90.0;
constexpr double QueryPitch = 90.0;
// 긴 상자 hand body 반폭(뼈 x축으로 길다)과, 그 긴 축 위 장애물 중심 거리(body 끝과 조금 겹친다)다.
constexpr double LongHalf = 8.0;
constexpr double ThinHalf = 1.0;
constexpr double LongAxisObstacle = 12.0;
// 돌린 질의 자세 자리(z)다.
constexpr double QueryHeight = 300.0;
// arm이 떨어지는 프레임 수와 떨어졌다고 볼 거리 하한이다.
constexpr int FallFrames = 30;
constexpr double FallenDepth = 20.0;
// 서로 겹치게 키운 hand 구 반경(arm과 거리 10)이다.
constexpr double OverlappingHandRadius = 9.0;

// 장애물 면에 body 구가 닿는 이동 거리다(면 = 중심 − 반폭, 구 반경만큼 앞).
constexpr double ContactDistance(double center) noexcept {
    return center - ObstacleHalf - BodyRadius;
}

// 컴포넌트 질의가 서로를 막게 충돌 값을 직접 둔다(시험 World profile 표가 비었다).
bool ConfigureQueryCollision(PrimitiveComponent& component) noexcept {
    return component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
           component.SetCollisionObjectType(CollisionChannel::PhysicsBody).IsOk() &&
           component.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk();
}

// center에 반폭 ObstacleHalf 상자를 둔 새 Actor다.
ObjectHandle SpawnObstacle(Ragdoll& rig, const Vec3d& center) noexcept {
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return {};
    }

    auto added = world.AddComponent<BoxComponent>(actor.Value());
    if (!added) {
        return {};
    }

    bool configured = false;
    (void)world.With<BoxComponent>(added.Value(), [&](BoxComponent& box) noexcept {
        configured = box.SetBoxExtent(Vec3d(ObstacleHalf, ObstacleHalf, ObstacleHalf)).IsOk() &&
                     ConfigureQueryCollision(box) &&
                     box.SetWorldLocationAndRotation(center, Quatd()).IsOk();
    });
    return configured ? added.Value() : ObjectHandle{};
}

// 질의 충돌 값을 둔 래그돌 컴포넌트다(physics가 비면 시험 physics asset).
ObjectHandle SpawnQueryRagdoll(Ragdoll& rig,
                               SharedPtr<const PhysicsAssetShared> physics = {}) noexcept {
    return rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { (void)ConfigureQueryCollision(component); },
        Move(physics));
}

// hand body 원소를 element로 바꾼 시험 physics asset이다(constraint는 withConstraint).
SharedPtr<const PhysicsAssetShared> PhysicsWithHand(Ragdoll& rig, const BodyShapeElement& element,
                                                    bool withConstraint = true) noexcept {
    auto physics = rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, withConstraint);
    if (!physics) {
        return {};
    }

    physics->bodies[HandBody].elements[0] = element;
    return SharedPtr<const PhysicsAssetShared>(Move(physics));
}

Result<bool> TraceRagdoll(Ragdoll& rig, ObjectHandle mesh, const Vec3d& delta,
                          Array<HitResult>& hits) noexcept {
    return ComponentTraceAll(*rig.fixture.world, mesh, Vec3d::Zero(), delta, Quatd(), {}, hits);
}

// ComponentOverlapComponent의 여러 body 놓기 Warning(ComponentOverlapUnsupported) 수다.
class ComponentOverlapWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            StringView(event.message)
                .Contains("(ComponentOverlapUnsupported)", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

} // namespace

// 9.9.2절 PH9e3: sweep 이동은 뼈 body 실제 자리로 쓸려 컴포넌트 원점 경로 밖의 hand body가 상자에
// 막힌다(UE는 뼈 offset을 무시해 지나간다 — 9.8절 차이). 첫 막음은 상자이고 자기 body는 맞지
// 않는다.
TEST(SkeletalQuery_SweepBlockedByBoneBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    const ObjectHandle obstacle = SpawnObstacle(rig, Vec3d(HandX, FarObstacle, 0.0));
    REQUIRE(!mesh.IsNull() && !obstacle.IsNull());

    Array<HitResult> hits(rig.fixture.allocator);
    auto traced = TraceRagdoll(rig, mesh, Vec3d(0.0, SweepDistance, 0.0), hits);
    REQUIRE(traced);
    CHECK(traced.Value());
    REQUIRE(hits.Size() == 1u);
    CHECK(hits[0].component == obstacle);
    CHECK(Near(hits[0].time * SweepDistance, ContactDistance(FarObstacle)));
    // 위치 칸은 질의(컴포넌트) 궤적 기준이고 접촉점은 hand body 쪽 월드 자리다.
    CHECK(hits[0].traceStart == Vec3d::Zero());
    CHECK(hits[0].traceEnd == Vec3d(0.0, SweepDistance, 0.0));
    CHECK(Near(hits[0].location.x, 0.0) && Near(hits[0].location.z, 0.0));
    CHECK(Near(hits[0].location.y, ContactDistance(FarObstacle)));
    CHECK(Near(hits[0].impactPoint.x, HandX));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        // 메시에 뼈가 없는 body(missing)는 빈 칸이고 건너뛴다.
        CHECK(component.PhysicsBodies()[MissingBody].IsNull());
        HitResult hit;
        auto moved = component.MoveComponent(Vec3d(0.0, SweepDistance, 0.0), Quatd(), true, &hit,
                                             MoveOptions{});
        CHECK(moved && moved.Value());
        CHECK(hit.blockingHit);
        CHECK(hit.component == obstacle);
        CHECK(component.WorldLocation().y < ContactDistance(FarObstacle));
        CHECK(component.WorldLocation().y > ContactDistance(FarObstacle) - BodyRadius);
    });

    // 장애물이 없는 쪽으로는 자기 body가 맞지 않아 hit가 없다.
    CHECK(TraceRagdoll(rig, mesh, Vec3d(0.0, -SweepDistance, 0.0), hits));
    CHECK(hits.IsEmpty());
}

// 9.9.2절 PH9e3: 두 body가 다른 시간에 닿으면 body 순이 아니라 시간순이다(root가 먼저, hand가
// 나중 — body 번호는 arm·root·hand 순).
TEST(SkeletalQuery_SweepHitsSortedByTime) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    const ObjectHandle farBox = SpawnObstacle(rig, Vec3d(HandX, FarObstacle, 0.0));
    const ObjectHandle nearBox = SpawnObstacle(rig, Vec3d(0.0, NearObstacle, 0.0));
    REQUIRE(!mesh.IsNull() && !farBox.IsNull() && !nearBox.IsNull());

    Array<HitResult> hits(rig.fixture.allocator);
    REQUIRE(TraceRagdoll(rig, mesh, Vec3d(0.0, SweepDistance, 0.0), hits));
    REQUIRE(hits.Size() == 2u);
    CHECK(hits[0].component == nearBox);
    CHECK(Near(hits[0].time * SweepDistance, ContactDistance(NearObstacle)));
    CHECK(hits[1].component == farBox);
    CHECK(Near(hits[1].time * SweepDistance, ContactDistance(FarObstacle)));
}

// 9.9.2절 PH9e3: 컴포넌트를 yaw 90 돌리면 hand body가 +Y 쪽으로 가고, +X sweep은 그 자리에서
// 상자에 막힌다.
TEST(SkeletalQuery_SweepFollowsComponentRotation) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    const ObjectHandle obstacle = SpawnObstacle(rig, Vec3d(FarObstacle, HandX, 0.0));
    REQUIRE(!mesh.IsNull() && !obstacle.IsNull());

    Array<HitResult> hits(rig.fixture.allocator);
    REQUIRE(TraceRagdoll(rig, mesh, Vec3d(SweepDistance, 0.0, 0.0), hits));
    CHECK(hits.IsEmpty());

    const Quatd turned = Rotator<double>(0.0, TurnYaw, 0.0).ToQuaternion();
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetWorldLocationAndRotation(Vec3d::Zero(), turned));
    });
    REQUIRE(ComponentTraceAll(*rig.fixture.world, mesh, Vec3d::Zero(),
                              Vec3d(SweepDistance, 0.0, 0.0), turned, {}, hits));
    REQUIRE(!hits.IsEmpty());
    CHECK(hits[0].component == obstacle);
    CHECK(Near(hits[0].time * SweepDistance, ContactDistance(FarObstacle)));
}

// 9.9.2절 PH9e3: overlap은 뼈 body 자리에서 겹치고, 두 body(arm·hand)가 같은 상자와 겹치면 결과는
// 하나다. 다른 자세의 질의는 body 상대 자리를 그 자세에 붙인다. 채널 overlap도 body마다다(UE는
// 루트 body만 컴포넌트 자리에 놓는다 — 9.8절 차이).
TEST(SkeletalQuery_OverlapPerBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    const ObjectHandle between = SpawnObstacle(rig, Vec3d(BoneSpacing * 1.5, 0.0, 0.0));
    const ObjectHandle far = SpawnObstacle(rig, Vec3d(HandX, FarPoseY, ObstacleHalf));
    REQUIRE(!mesh.IsNull() && !between.IsNull() && !far.IsNull());

    World& world = *rig.fixture.world;
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    auto found = ComponentOverlapAll(world, mesh, Vec3d::Zero(), Quatd(), {}, overlaps);
    REQUIRE(found);
    CHECK(found.Value());
    REQUIRE(overlaps.Size() == 1u);
    CHECK(overlaps[0].component == between);
    CHECK(overlaps[0].blockingHit);

    found = ComponentOverlapAll(world, mesh, Vec3d(0.0, FarPoseY, 0.0), Quatd(), {}, overlaps);
    REQUIRE(found);
    REQUIRE(overlaps.Size() == 1u);
    CHECK(overlaps[0].component == far);

    found = ComponentOverlapAllByChannel(world, mesh, Vec3d(0.0, FarPoseY, 0.0), Quatd(),
                                         CollisionChannel::PhysicsBody, {}, overlaps);
    REQUIRE(found);
    REQUIRE(overlaps.Size() == 1u);
    CHECK(overlaps[0].component == far);
}

// 9.9.2절 PH9e3: physics asset body가 없으면 sweep·overlap 결과가 없다(UE — 물리 객체 없음).
TEST(SkeletalQuery_NoBodiesNoResults) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    auto empty =
        SharedPtr<PhysicsAssetShared>::TryMake(rig.fixture.allocator, rig.fixture.allocator);
    REQUIRE(empty);
    const ObjectHandle mesh =
        SpawnQueryRagdoll(rig, SharedPtr<const PhysicsAssetShared>(Move(empty.Value())));
    const ObjectHandle obstacle = SpawnObstacle(rig, Vec3d::Zero());
    REQUIRE(!mesh.IsNull() && !obstacle.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.PhysicsBodies().IsEmpty());
        Span<const PhysicsBodyHandle> bodies;
        CHECK(component.QueryBodies(bodies));
        // per-poly면 자기 삼각형 body 경로다(body별이 아니다).
        component.SetEnablePerPolyCollision(true);
        CHECK(!component.QueryBodies(bodies));
        component.SetEnablePerPolyCollision(false);
    });

    Array<HitResult> hits(rig.fixture.allocator);
    auto traced = TraceRagdoll(rig, mesh, Vec3d(0.0, SweepDistance, 0.0), hits);
    REQUIRE(traced);
    CHECK(!traced.Value());
    CHECK(hits.IsEmpty());
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    auto found =
        ComponentOverlapAll(*rig.fixture.world, mesh, Vec3d::Zero(), Quatd(), {}, overlaps);
    REQUIRE(found);
    CHECK(!found.Value());
    CHECK(overlaps.IsEmpty());
}

// 9.9.2절 PH9e3: body 상대 자세는 질의 회전과 순서대로 합성한다(질의 회전 · 컴포넌트 역 · body).
// 컴포넌트를 yaw 90 돌린 뒤 pitch 90 자세로 질의하면 hand의 긴 상자는 그 자세의 긴 축 위에 있다.
// 다른 회전으로 질의하면 만나지 않는다.
TEST(SkeletalQuery_OverlapComposesRotations) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { (void)ConfigureQueryCollision(component); },
        PhysicsWithHand(rig, BodyShapeElement::Box(Vec3d(LongHalf, ThinHalf, ThinHalf))));
    REQUIRE(!mesh.IsNull());
    const Quatd turned = Rotator<double>(0.0, TurnYaw, 0.0).ToQuaternion();
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetWorldLocationAndRotation(Vec3d::Zero(), turned));
    });

    // 컴포넌트 공간 hand 자리는 (20, 0, 0)이고 긴 축은 +X다.
    const Quatd query = Rotator<double>(QueryPitch, 0.0, 0.0).ToQuaternion();
    const Vec3d position(0.0, 0.0, QueryHeight);
    const Vec3d handCenter = position + query.RotateVector(Vec3d(HandX, 0.0, 0.0));
    const Vec3d longAxis = query.RotateVector(Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle obstacle = SpawnObstacle(rig, handCenter + longAxis * LongAxisObstacle);
    REQUIRE(!obstacle.IsNull());

    World& world = *rig.fixture.world;
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    REQUIRE(ComponentOverlapAll(world, mesh, position, query, {}, overlaps));
    REQUIRE(overlaps.Size() == 1u);
    CHECK(overlaps[0].component == obstacle);

    REQUIRE(ComponentOverlapAll(world, mesh, position, turned, {}, overlaps));
    CHECK(overlaps.IsEmpty());
}

// 9.9.2절 PH9e3: 시뮬레이션 중인 body는 애니메이션 자리가 아니라 시뮬레이션 자세로 질의한다(UE
// GetUnrealWorldTransform). constraint 없는 arm(Simulated)이 떨어진 자리의 상자와 겹친다.
TEST(SkeletalQuery_SimulatedBodyUsesBodyPose) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { (void)ConfigureQueryCollision(component); },
        rig.MakePhysics(BodyCollisionResponse::Enabled, false));
    REQUIRE(!mesh.IsNull());
    rig.Frames(FallFrames);
    PhysicsBodyHandle arm;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        arm = component.PhysicsBodies()[ArmBody];
    });
    REQUIRE(!arm.IsNull());
    const Vec3d fallen = rig.Read(arm).location;
    REQUIRE(fallen.z < -FallenDepth);

    const ObjectHandle obstacle = SpawnObstacle(rig, fallen);
    REQUIRE(!obstacle.IsNull());
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    REQUIRE(ComponentOverlapAll(*rig.fixture.world, mesh, Vec3d::Zero(), Quatd(), {}, overlaps));
    REQUIRE(overlaps.Size() == 1u);
    CHECK(overlaps[0].component == obstacle);
}

// 9.9.2절 PH9e3: 서로 겹친 자기 body(hand 구를 키워 arm과 겹침)는 overlap·sweep 결과에 없다(자기
// 컴포넌트·소유 Actor를 뺀다).
TEST(SkeletalQuery_OwnBodiesExcluded) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { (void)ConfigureQueryCollision(component); },
        PhysicsWithHand(rig, BodyShapeElement::Sphere(OverlappingHandRadius)));
    REQUIRE(!mesh.IsNull());

    Array<OverlapResult> overlaps(rig.fixture.allocator);
    auto found =
        ComponentOverlapAll(*rig.fixture.world, mesh, Vec3d::Zero(), Quatd(), {}, overlaps);
    REQUIRE(found);
    CHECK(!found.Value());
    CHECK(overlaps.IsEmpty());
    Array<HitResult> hits(rig.fixture.allocator);
    REQUIRE(TraceRagdoll(rig, mesh, Vec3d(0.0, SweepDistance, 0.0), hits));
    CHECK(hits.IsEmpty());
}

// 9.9.2절 개정 76: 채널 overlap의 질의 응답은 자기 응답 묶음이다(UE 5.8
// ComponentOverlapMultiByChannel — BodyInstance::GetResponseToChannels). 자기가 상대 object
// type(PhysicsBody)을 Ignore하면 skeletal (body별)·상자(body 하나) 모두 찾지 않는다.
TEST(SkeletalQuery_OverlapByChannelUsesOwnResponses) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    const ObjectHandle box = SpawnObstacle(rig, Vec3d(HandX, 0.0, 0.0));
    const ObjectHandle probe = SpawnObstacle(rig, Vec3d(HandX, 0.0, ObstacleHalf));
    REQUIRE(!mesh.IsNull() && !box.IsNull() && !probe.IsNull());

    World& world = *rig.fixture.world;
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    REQUIRE(ComponentOverlapAllByChannel(world, mesh, Vec3d::Zero(), Quatd(),
                                         CollisionChannel::PhysicsBody, {}, overlaps));
    CHECK(overlaps.Size() == 2u);
    REQUIRE(ComponentOverlapAllByChannel(world, probe, Vec3d(HandX, 0.0, ObstacleHalf), Quatd(),
                                         CollisionChannel::PhysicsBody, {}, overlaps));
    CHECK(overlaps.Size() == 2u);

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionResponseToChannel(CollisionChannel::PhysicsBody,
                                                      CollisionResponse::Ignore));
    });
    (void)world.With<BoxComponent>(probe, [](BoxComponent& component) noexcept {
        CHECK(component.SetCollisionResponseToChannel(CollisionChannel::PhysicsBody,
                                                      CollisionResponse::Ignore));
    });
    auto found = ComponentOverlapAllByChannel(world, mesh, Vec3d::Zero(), Quatd(),
                                              CollisionChannel::PhysicsBody, {}, overlaps);
    REQUIRE(found);
    CHECK(!found.Value());
    CHECK(overlaps.IsEmpty());
    found = ComponentOverlapAllByChannel(world, probe, Vec3d(HandX, 0.0, ObstacleHalf), Quatd(),
                                         CollisionChannel::PhysicsBody, {}, overlaps);
    REQUIRE(found);
    CHECK(overlaps.IsEmpty());
}

// PhysicsModule 11.2.2절 PH12a: 컴포넌트 대상 질의는 뼈 body마다 하고 합친다(UE
// SkeletalMeshComponent LineTraceComponent·GetSquaredDistanceToCollision). line은 처음 닿는
// body(+X에서는 hand, −X에서는 root), 거리는 가장 가까운 body, 뼈를 지정한 최근접점은 그 뼈 body,
// overlap은 아무 body다.
TEST(SkeletalQuery_ComponentTargetQueriesPerBody) {
    constexpr double TraceReach = 100.0;
    constexpr double ProbeX = 30.0;
    constexpr double ProbeRadius = 1.0;
    // GJK 거리 허용 오차(cm — 11.2.4절 DistanceToBodyTolerance 0.01 + float)다.
    constexpr double GjkTolerance = 0.05;
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    REQUIRE(!mesh.IsNull());
    const Name hand = rig.assets.Intern("hand");
    const Name arm = rig.assets.Intern("arm");

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        HitResult fromFront;
        REQUIRE(component.LineTraceComponent(fromFront, Vec3d(TraceReach, 0.0, 0.0),
                                             Vec3d(-TraceReach, 0.0, 0.0)));
        CHECK(fromFront.component == mesh);
        CHECK(fromFront.boneName == hand);
        CHECK(Near(fromFront.impactPoint.x, HandX + BodyRadius));
        CHECK(Near(fromFront.time * 2.0 * TraceReach, TraceReach - HandX - BodyRadius));
        CHECK(!fromFront.blockingHit);
        HitResult fromBack;
        REQUIRE(component.LineTraceComponent(fromBack, Vec3d(-TraceReach, 0.0, 0.0),
                                             Vec3d(TraceReach, 0.0, 0.0)));
        CHECK(Near(fromBack.impactPoint.x, -BodyRadius));
        HitResult sweep;
        REQUIRE(component.SweepComponent(sweep, Vec3d(TraceReach, 0.0, 0.0),
                                         Vec3d(-TraceReach, 0.0, 0.0), Quatd(),
                                         CollisionShape::Sphere(ProbeRadius)));
        CHECK(sweep.boneName == hand);
        CHECK(Near(sweep.impactPoint.x, HandX + BodyRadius));

        const Vec3d probe(ProbeX, 0.0, 0.0);
        double squared = -1.0;
        Vec3d closest;
        REQUIRE(component.GetSquaredDistanceToCollision(probe, squared, closest));
        const double handGap = ProbeX - HandX - BodyRadius;
        CHECK(math::Abs(math::Sqrt(squared) - handGap) <= GjkTolerance);
        CHECK(math::Abs(closest.x - (HandX + BodyRadius)) <= GjkTolerance);
        Vec3d onArm;
        const double armDistance = component.GetClosestPointOnCollision(probe, onArm, arm);
        CHECK(math::Abs(armDistance - (ProbeX - BoneSpacing - BodyRadius)) <= GjkTolerance);
        CHECK(math::Abs(onArm.x - (BoneSpacing + BodyRadius)) <= GjkTolerance);

        CHECK(component.OverlapComponent(Vec3d(BoneSpacing, 0.0, 0.0), Quatd(),
                                         CollisionShape::Sphere(ProbeRadius)));
        CHECK(!component.OverlapComponent(Vec3d(BoneSpacing * 0.5, 0.0, 0.0), Quatd(),
                                          CollisionShape::Sphere(ProbeRadius)));
    });
}

// 11.2.2절 2: time이 같으면 먼저 본 body다(UE SMP:2998-3011 — body 순서). root(x 0)와 arm(x 10)
// 사이에서 둘 다 겹쳐 시작한 sweep은 둘 다 time 0이고 body 순서 0번인 arm이다. 뼈 body 안의 점은
// 거리 0·점 그대로이고(UE Phi ≤ 0에서 멈춘다), 컴포넌트가 NoCollision이면 거리를 잴 수 없다
// (UE SMP:2873-2908).
TEST(SkeletalQuery_ComponentTargetTiesAndCollisionOff) {
    // 사이 점에서 두 body 면까지 3 cm라 반경 4 구는 둘 다 1 cm 겹친다.
    constexpr double BetweenX = BoneSpacing * 0.5;
    constexpr double StraddleRadius = 4.0;
    constexpr double SweepReach = 100.0;
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    REQUIRE(!mesh.IsNull());
    const Name arm = rig.assets.Intern("arm");

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(ArmBody));
        HitResult straddle;
        REQUIRE(component.SweepComponent(straddle, Vec3d(BetweenX, 0.0, 0.0),
                                         Vec3d(BetweenX, 0.0, SweepReach), Quatd(),
                                         CollisionShape::Sphere(StraddleRadius)));
        CHECK(straddle.startPenetrating);
        CHECK(straddle.time == 0.0);
        CHECK(straddle.boneName == arm);

        const Vec3d insideArm(BoneSpacing, 0.0, 0.0);
        Vec3d closest;
        CHECK(component.GetDistanceToCollision(insideArm, closest) == 0.0);
        CHECK(closest == insideArm);

        REQUIRE(component.SetCollisionEnabled(CollisionEnabled::NoCollision).IsOk());
        Vec3d untouched;
        CHECK(component.GetDistanceToCollision(Vec3d(BetweenX, 0.0, 0.0), untouched) == -1.0);
        CHECK(untouched == Vec3d(BetweenX, 0.0, 0.0));
    });
}

// PhysicsModule 11.3.8절 6·9: 묶은 이동 갱신 범위 안에서 body별 컴포넌트 sweep은 body 실제
// 자리(범위 시작 월드 transform 기준 상대 자세)로 쓸려, 범위 밖 sweep과 같은 자리에서 막힌다.
// 순간이동 통지(physicsTeleported)는 범위 안에서도 이동마다 바로 나고, 뼈 body는 범위 끝에서
// 따라간다.
TEST(SkeletalQuery_ScopedMovementSweepsFromBodyPose) {
    constexpr double Lead = 10.0;
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    const ObjectHandle obstacle = SpawnObstacle(rig, Vec3d(HandX, FarObstacle, 0.0));
    REQUIRE(!mesh.IsNull() && !obstacle.IsNull());
    PhysicsBodyHandle hand;
    int teleported = 0;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(HandBody));
        hand = component.PhysicsBodies()[HandBody];
        REQUIRE(component.physicsTeleported.TryAddLambda(
            [&teleported](WeakObjectRef<SkeletalMeshComponent>) noexcept { ++teleported; }));
    });
    REQUIRE(!hand.IsNull());

    MoveOptions teleport;
    teleport.teleport = TeleportMode::TeleportPhysics;
    {
        const ScopedMovementUpdate scope(*rig.fixture.world, mesh);
        REQUIRE(scope.IsDeferringUpdates());
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            auto led = component.MoveComponent(Vec3d(0.0, Lead, 0.0), component.WorldQuaternion(),
                                               false, nullptr, teleport);
            CHECK(led && led.Value());
            CHECK(teleported == 1);
            HitResult hit;
            auto moved = component.MoveComponent(Vec3d(0.0, SweepDistance, 0.0), Quatd(), true,
                                                 &hit, MoveOptions{});
            CHECK(moved && moved.Value());
            CHECK(hit.blockingHit);
            CHECK(hit.component == obstacle);
            CHECK(component.WorldLocation().y < ContactDistance(FarObstacle));
            CHECK(component.WorldLocation().y > ContactDistance(FarObstacle) - BodyRadius);
        });
        CHECK(Near(rig.Read(hand).location.y, 0.0));
        CHECK(scope.GetTeleport() == TeleportMode::TeleportPhysics);
    }

    CHECK(teleported == 1);
    CHECK(rig.Read(hand).location.y < ContactDistance(FarObstacle));
    CHECK(rig.Read(hand).location.y > ContactDistance(FarObstacle) - BodyRadius);
    CHECK(Near(rig.Read(hand).location.x, HandX));
}

// PhysicsModule 11.3.8절 9: body 기준 자세는 body와 맞춘 때(생성·뼈 넘김) 기록한 값이라, 범위가
// 부착 부모에만 열려 부모가 움직여도(자기 통지가 미뤄져 body가 옛 자세), 자기 범위 안에서 body를
// 다시 만들어도(새 body는 지금 자세), 범위 밖에서 skipPhysicsMove로 옮겨도(body가 따라가지 않음)
// body별 sweep이 범위 밖 sweep과 같은 자리에서 막힌다.
TEST(SkeletalQuery_ScopedBodyReferenceRecorded) {
    constexpr double Lead = 10.0;
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    const ObjectHandle obstacle = SpawnObstacle(rig, Vec3d(HandX, FarObstacle, 0.0));
    REQUIRE(!obstacle.IsNull());

    // 부착 부모에만 범위를 연다.
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    REQUIRE(!mesh.IsNull());
    auto holder = world.SpawnActor<EmptyActor>(SpawnParams{});
    REQUIRE(holder);
    auto parent = world.AddComponent<SceneComponent>(holder.Value());
    REQUIRE(parent);
    const ObjectHandle parentHandle = parent.Value();
    REQUIRE(world.With<SceneComponent>(mesh, [parentHandle](SceneComponent& scene) noexcept {
        return scene.AttachTo(parentHandle, AttachmentRules::KeepWorldTransform());
    }));
    {
        const ScopedMovementUpdate scope(world, parentHandle);
        REQUIRE(scope.IsDeferringUpdates());
        REQUIRE(world.With<SceneComponent>(parentHandle, [](SceneComponent& scene) noexcept {
            return scene.SetRelativeLocation(Vec3d(0.0, Lead, 0.0));
        }));
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(!component.IsDeferringMovementUpdates());
            HitResult hit;
            auto moved = component.MoveComponent(Vec3d(0.0, SweepDistance, 0.0), Quatd(), true,
                                                 &hit, MoveOptions{});
            CHECK(moved && moved.Value());
            CHECK(hit.blockingHit);
            CHECK(hit.component == obstacle);
            CHECK(component.WorldLocation().y < ContactDistance(FarObstacle));
            CHECK(component.WorldLocation().y > ContactDistance(FarObstacle) - BodyRadius);
        });
    }

    // 자기 범위 안에서 body를 다시 만든다(앞 메시와 떨어진 높이에서).
    const ObjectHandle rebuilt = SpawnQueryRagdoll(rig);
    const ObjectHandle raised = SpawnObstacle(rig, Vec3d(HandX, FarObstacle, QueryHeight));
    REQUIRE(!rebuilt.IsNull() && !raised.IsNull());
    REQUIRE(world.With<SceneComponent>(rebuilt, [](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(Vec3d(0.0, 0.0, QueryHeight), Quatd());
    }));
    {
        const ScopedMovementUpdate scope(world, rebuilt);
        REQUIRE(scope.IsDeferringUpdates());
        rig.Inspect(rebuilt, [&](SkeletalMeshComponent& component) noexcept {
            auto led = component.MoveComponent(Vec3d(0.0, Lead, 0.0), component.WorldQuaternion(),
                                               false, nullptr, MoveOptions{});
            CHECK(led && led.Value());
            CHECK(component.RecreateSystemStateNow(SystemStateKind::Physics));
            HitResult hit;
            auto moved = component.MoveComponent(Vec3d(0.0, SweepDistance, 0.0), Quatd(), true,
                                                 &hit, MoveOptions{});
            CHECK(moved && moved.Value());
            CHECK(hit.blockingHit);
            CHECK(hit.component == raised);
            CHECK(component.WorldLocation().y < ContactDistance(FarObstacle));
            CHECK(component.WorldLocation().y > ContactDistance(FarObstacle) - BodyRadius);
        });
    }

    // 범위 밖 skipPhysicsMove 이동은 body에 넘기지 않으므로 기준도 그대로다(앞 둘과 떨어진 높이).
    const ObjectHandle skipped = SpawnQueryRagdoll(rig);
    const ObjectHandle lowered = SpawnObstacle(rig, Vec3d(HandX, FarObstacle, -QueryHeight));
    REQUIRE(!skipped.IsNull() && !lowered.IsNull());
    REQUIRE(world.With<SceneComponent>(skipped, [](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(Vec3d(0.0, 0.0, -QueryHeight), Quatd());
    }));
    rig.Inspect(skipped, [&](SkeletalMeshComponent& component) noexcept {
        MoveOptions skip;
        skip.skipPhysicsMove = true;
        auto led = component.MoveComponent(Vec3d(0.0, Lead, 0.0), component.WorldQuaternion(),
                                           false, nullptr, skip);
        CHECK(led && led.Value());
        HitResult hit;
        auto moved = component.MoveComponent(Vec3d(0.0, SweepDistance, 0.0), Quatd(), true, &hit,
                                             MoveOptions{});
        CHECK(moved && moved.Value());
        CHECK(hit.blockingHit);
        CHECK(hit.component == lowered);
        CHECK(component.WorldLocation().y < ContactDistance(FarObstacle));
        CHECK(component.WorldLocation().y > ContactDistance(FarObstacle) - BodyRadius);
    });
}

// PhysicsModule 11.4.4절 3: 받는 쪽 skeletal은 뼈 body마다 재고 하나라도 겹치면 참이다(UE SMP
// OverlapTestForBodies). 놓는 쪽 skeletal(여러 body)은 Warning ComponentOverlapUnsupported와
// 거짓이다 (UE ComponentOverlapComponentImpl).
TEST(SkeletalQuery_ComponentOverlapComponentPerBody) {
    // 상자(반폭 5)가 hand 구(x 18..22)와 1 cm 겹치는 중심 x와, 1 cm 떨어지는 중심 x다.
    constexpr double OverlapHandX = HandX + BodyRadius + ObstacleHalf - 1.0;
    constexpr double ClearHandX = HandX + BodyRadius + ObstacleHalf + 1.0;
    ComponentOverlapWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnQueryRagdoll(rig);
    const ObjectHandle obstacle = SpawnObstacle(rig, Vec3d(0.0, FarPoseY, 0.0));
    REQUIRE(!mesh.IsNull() && !obstacle.IsNull());

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(
            component.ComponentOverlapComponent(obstacle, Vec3d(OverlapHandX, 0.0, 0.0), Quatd()));
        CHECK(!component.ComponentOverlapComponent(obstacle, Vec3d(ClearHandX, 0.0, 0.0), Quatd()));
    });
    (void)logs.Pump();
    const uint32 before = warnings.count;
    auto placedSkeletal = rig.fixture.world->With<PrimitiveComponent>(
        obstacle, [&](PrimitiveComponent& box) noexcept {
            return box.ComponentOverlapComponent(mesh, Vec3d(0.0, FarPoseY, 0.0), Quatd());
        });
    CHECK(placedSkeletal && !placedSkeletal.Value());
    (void)logs.Pump();
    CHECK(warnings.count == before + 1u);
}

} // namespace rocks::test::skeletal_mesh_component_query_tests_file
