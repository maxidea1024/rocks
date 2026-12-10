// SkeletalMeshComponent 컴포넌트 질의의 body별 판정 시험이다(Docs/Design/PhysicsModule 9.9.2절
// PH9e3 — UE ComponentSweepMulti·ComponentOverlapMultiImpl): sweep 이동은 뼈 body의 실제 자리로
// 쓸려 컴포넌트 원점 경로 밖의 뼈 body로도 막히고, body마다 결과를 시간순으로 합친다. 컴포넌트를
// 돌리면 뼈 자리도 돈다. overlap·채널 overlap은 body마다 하고 같은 상대는 하나로 합친다. physics
// asset body가 없으면 결과가 없다. 시험 뼈는 root(0)·arm(x 10)·hand(x 20), body는 반경 2 구다.
#include "RagdollTestSupport.h"

#include <World/Physics/HitResult.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>

namespace rocks::test::skeletal_mesh_component_query_tests_file {

using ragdoll_test_support::BodyRadius;
using ragdoll_test_support::BoneSpacing;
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
// 돌린 컴포넌트의 yaw(도)다.
constexpr double TurnYaw = 90.0;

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

Result<bool> TraceRagdoll(Ragdoll& rig, ObjectHandle mesh, const Vec3d& delta,
                          Array<HitResult>& hits) noexcept {
    return ComponentTraceAll(*rig.fixture.world, mesh, Vec3d::Zero(), delta, Quatd(), {}, hits);
}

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

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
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

} // namespace rocks::test::skeletal_mesh_component_query_tests_file
