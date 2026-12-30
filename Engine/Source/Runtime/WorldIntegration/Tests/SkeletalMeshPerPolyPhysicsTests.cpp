// SkeletalMeshComponent per-poly 충돌 물리 상태 시험이다(Docs/Design/PhysicsModule 9.9.1절
// PH9e2b2 — UE bEnablePerPolyCollision): physics asset이 없어도 메시 삼각형 body 하나를 만들고 뼈
// body는 없다. line trace가 삼각형과 만나고, 원천이 없으면 Warning 한 번 뒤 body가 없다. 모드
// 전환은 다시 만들고, follower에는 상태가 없다. 컴포넌트 단위 API는 body에 닿지 않지만 object
// type은 들어간다. 자기 overlap은 없고 다른 질의는 만난다. weld하지 않는다(Warning). 시뮬레이션하는
// body의 결과도 컴포넌트에 되돌리지 않는다. 삼각형 재질은 슬롯 물리 재질이고 body 대체 재질은
// 슬롯 0이다. 공용 도우미는 SkeletalMeshPerPolyTestSupport.h다.
#include "SkeletalMeshPerPolyTestSupport.h"

#include <Collision/CollisionShape.h>
#include <World/ActorPlacement.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MtdResult.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>

namespace rocks::test::skeletal_mesh_per_poly_physics_tests_file {

using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::TestBodies;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::HeroAsset;
using namespace skeletal_mesh_per_poly_test_support;

// 9.9.1절 PH9e2b2: physics asset이 없어도 body 하나를 만들고 뼈 body·constraint는 없다(뼈 이름
// API는 body 없음). physics asset이 있어도 그 body를 만들지 않는다. line trace가 삼각형 자리에서
// 컴포넌트를 맞힌다.
TEST(SkeletalPerPoly_OneBodyWithoutPhysicsAsset) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh = SpawnPerPoly(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        CHECK(!component.BodyHandle().IsNull());
        CHECK(component.PhysicsBodies().IsEmpty() && component.PhysicsConstraints().IsEmpty());
        CHECK(component.RootBodyIndex() == SkeletalMeshComponent::NoPhysicsBody);
        CHECK(component.GetBodyHandle(Name()).IsNull());
        CHECK(component.GetBodyHandle(rig.assets.Intern("arm")).IsNull());
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies + 1u);

    HitResult hit;
    REQUIRE(TracePerPoly(rig, QueryFilter::ByChannel(CollisionChannel::Visibility), hit));
    CHECK(hit.component == mesh);
    CHECK(Near(hit.impactPoint.x, PerPolyX));

    const ObjectHandle withAsset = SpawnPerPoly(rig, true, rig.MakePhysics());
    REQUIRE(!withAsset.IsNull());
    rig.Inspect(withAsset, [](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.BodyHandle().IsNull());
        CHECK(component.PhysicsBodies().IsEmpty());
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies + 2u);
}

// 9.9.1절 PH9e2b2: 원천이 없으면(메시 칸 끔) physics asset이 있어도 그 body로 바꾸지 않는다.
// Warning PerPolyCollisionUnavailable은 컴포넌트마다 한 번이고 상태는 있지만 body가 없다.
TEST(SkeletalPerPoly_NoSourceWarnsOnce) {
    PerPolyLogs logs("(PerPolyCollisionUnavailable)");
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh = SpawnPerPoly(rig, false, rig.MakePhysics());
    REQUIRE(!mesh.IsNull());
    CHECK(logs.Count() == 1u);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.BodyHandle().IsNull());
        CHECK(component.PhysicsBodies().IsEmpty());
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
        CHECK(component.HasSystemState(SystemStateKind::Physics));
    });
    CHECK(logs.Count() == 1u);
    CHECK(rig.Scene().Stats().bodies == sceneBodies);
}

// 9.9.1절 PH9e2b2: 모드를 켜면 뼈 body를 지우고 삼각형 body를 만들고, 끄면 되돌린다(등록 중
// 다시 만들기). follower에는 per-poly여도 물리 상태가 없다.
TEST(SkeletalPerPoly_ToggleAndFollower) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh =
        SpawnPerPoly(rig, false, true, rig.MakePhysics(), [](SkeletalMeshComponent&) noexcept {});
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.BodyHandle().IsNull());
        component.SetEnablePerPolyCollision(true);
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().IsEmpty());
        CHECK(!component.BodyHandle().IsNull());
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies + 1u);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetEnablePerPolyCollision(false);
        CHECK(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.BodyHandle().IsNull());
    });

    const ObjectHandle leader = SpawnPerPoly(rig);
    const ObjectHandle follower = SpawnPerPoly(rig);
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    rig.Inspect(follower, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.BodyHandle().IsNull());
        REQUIRE(component.SetLeaderPoseComponent(leader));
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.BodyHandle().IsNull());
        component.SetEnablePerPolyCollision(false);
        component.SetEnablePerPolyCollision(true);
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
    });
}

// 9.9.1절 PH9e2b2: 컴포넌트 단위 API(시뮬레이션·충격량)는 루트 body 경로라 body에 닿지 않는다
// (body는 Kinematic 그대로 — 떨어지지 않고 속도 0). object type은 body에 들어간다. 컴포넌트
// 이동은 PH9e2c 시험(SkeletalMeshPerPolySkinningTests)이 본다.
TEST(SkeletalPerPoly_ComponentApi) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnPerPoly(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    const BodyKinematics before = rig.Read(body);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        CHECK(!component.IsSimulatingPhysics());
        component.AddImpulse(Vec3d(0.0, 0.0, PerPolyImpulse), true);
    });
    rig.Frames(PerPolyFrames);
    const BodyKinematics after = rig.Read(body);
    CHECK(after.location == before.location);
    CHECK(after.linearVelocity == Vec3d::Zero());

    const QueryFilter physicsBodies =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::PhysicsBody));
    HitResult hit;
    CHECK(!TracePerPoly(rig, physicsBodies, hit));
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionObjectType(CollisionChannel::PhysicsBody));
    });
    REQUIRE(TracePerPoly(rig, physicsBodies, hit));
    CHECK(hit.component == mesh);
}

// 9.9.1절 PH9e2b2: 컴포넌트 자기 overlap은 결과가 없다(UE — 삼각형 메시는 질의 형상이 아니다).
// 다른 질의(구 overlap)는 이 body를 만난다.
TEST(SkeletalPerPoly_NoSelfOverlap) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnPerPoly(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionObjectType(CollisionChannel::PhysicsBody));
    });
    World& world = *rig.fixture.world;
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    auto own = ComponentOverlapAll(world, mesh, Vec3d::Zero(), Quatd(), {}, overlaps);
    REQUIRE(own);
    CHECK(!own.Value());
    CHECK(overlaps.IsEmpty());
    // 컴포넌트 body(루트 body 경로)가 없어 침투 계산도 거짓이다(UE GetBodyInstance null).
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        MtdResult mtd;
        CHECK(!component.ComputePenetration(mtd, CollisionShape::Sphere(PerPolySphere),
                                            Vec3d(PerPolyX, 0.0, 0.0), Quatd()));
    });

    const QueryFilter physicsBodies =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::PhysicsBody));
    auto found = OverlapAll(world, Vec3d(PerPolyX, 0.0, 0.0), Quatd(),
                            CollisionShape::Sphere(PerPolySphere), physicsBodies, {}, overlaps);
    REQUIRE(found);
    bool met = false;
    for (const OverlapResult& overlap : overlaps) {
        met = met || overlap.component == mesh;
    }

    CHECK(met);
}

// 11.2.2절: per-poly 컴포넌트의 대상 질의(line·sweep·overlap·MTD·거리·최근접점)는 모두 찾지 않는다
// (UE GetBodyInstance null — 삼각형 body는 뼈 body 경로도 루트 body도 아니다). 장면 trace는 같은
// 자리에서 이 body를 맞힌다.
TEST(SkeletalPerPoly_ComponentTargetQueriesFindNothing) {
    PerPolyLogs logs("(ComponentOverlapUnsupported)");
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnPerPoly(rig, true, rig.MakePhysics());
    REQUIRE(!mesh.IsNull());
    HitResult sceneHit;
    REQUIRE(TracePerPoly(rig, QueryFilter::ByChannel(CollisionChannel::Visibility), sceneHit));
    CHECK(sceneHit.component == mesh);

    const Vec3d start(0.0, PerPolyProbe, PerPolyProbe);
    const Vec3d end(PerPolyRayEnd, PerPolyProbe, PerPolyProbe);
    const Vec3d onPlane(PerPolyX, PerPolyProbe, PerPolyProbe);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        HitResult hit;
        CHECK(!component.LineTraceComponent(hit, start, end));
        CHECK(!component.SweepComponent(hit, start, end, Quatd(),
                                        CollisionShape::Sphere(PerPolySphere)));
        CHECK(!component.OverlapComponent(onPlane, Quatd(), CollisionShape::Sphere(PerPolySphere)));
        MtdResult mtd;
        CHECK(!component.ComputePenetration(mtd, CollisionShape::Sphere(PerPolySphere), onPlane,
                                            Quatd()));
        Vec3d closest;
        CHECK(component.GetDistanceToCollision(start, closest) == -1.0);
        CHECK(component.GetClosestPointOnCollision(start, closest) == -1.0);
        CHECK(closest == start);
    });

    // 놓는 쪽 per-poly skeletal은 뼈 body가 없어도 skeletal 종류라 Warning
    // ComponentOverlapUnsupported와 거짓이다(PhysicsModule 11.4.2절 — UE 종류 검사).
    World& world = *rig.fixture.world;
    auto holder = world.SpawnActor<EmptyActor>(SpawnParams{});
    REQUIRE(holder);
    auto receiver = world.AddComponent<BoxComponent>(holder.Value());
    REQUIRE(receiver);
    auto placed = world.With<BoxComponent>(receiver.Value(), [&](BoxComponent& box) noexcept {
        return box.ComponentOverlapComponent(mesh, onPlane, Quatd());
    });
    REQUIRE(placed);
    CHECK(!placed.Value());
    CHECK(logs.Count() == 1u);
}

// 9.9.1절 PH9e2b2: per-poly 컴포넌트는 자동 weld·WeldTo 모두 하지 않고 Warning
// PerPolyWeldUnsupported를 컴포넌트마다 한 번 남기며 자기 body로 남는다. 자식의 weld 찾기는
// per-poly 컴포넌트에서 멈춘다(뼈 body가 없어 weld하지 않는다).
TEST(SkeletalPerPoly_DoesNotWeld) {
    PerPolyLogs logs("(PerPolyWeldUnsupported)");
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActorDeferred<EmptyActor>();
    REQUIRE(actor);
    auto rootAdded = world.AddComponent<BoxComponent>(actor.Value());
    auto meshAdded = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    auto leafAdded = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(rootAdded && meshAdded && leafAdded);
    const ObjectHandle root = rootAdded.Value();
    const ObjectHandle mesh = meshAdded.Value();
    const ObjectHandle leaf = leafAdded.Value();
    CHECK(world.With<BoxComponent>(root, [](BoxComponent& box) noexcept {
        CHECK(ConfigurePerPolyBox(box));
        box.SetSimulatePhysics(true);
        box.SetEnableGravity(false);
    }));
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetEnablePerPolyCollision(true);
        component.SetAutoWeld(true);
        CHECK(component.AttachTo(root));
    }));
    CHECK(world.With<BoxComponent>(leaf, [&](BoxComponent& box) noexcept {
        CHECK(ConfigurePerPolyBox(box));
        box.SetAutoWeld(true);
        CHECK(box.AttachTo(mesh));
    }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(logs.Count() == 0u);

    REQUIRE(ApplyPerPolyMesh(rig, mesh, true, {}));
    CHECK(logs.Count() == 1u);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.IsWelded());
        CHECK(!component.BodyHandle().IsNull());
        component.WeldTo(root);
        CHECK(!component.IsWelded());
        CHECK(!component.BodyHandle().IsNull());
    });
    CHECK(logs.Count() == 1u);
    CHECK(world.With<BoxComponent>(leaf, [](BoxComponent& box) noexcept {
        CHECK(!box.IsWelded());
        CHECK(!box.BodyHandle().IsNull());
    }));
}

// 서버에서 용접됐다고 받아도 합칠 수 없으면 자기 body로 남는다. 놓아도 붙은 채다(게임 네트워킹
// 6.33절).
TEST(SkeletalPerPoly_ReceivedWeldIsRefused) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    auto holder = world.SpawnActor<EmptyActor>(SpawnParams{});
    auto actor = world.SpawnActorDeferred<EmptyActor>();
    REQUIRE(holder && actor && world.MarkActorReceived(actor.Value()));
    auto carrier = world.AddComponent<BoxComponent>(holder.Value());
    auto added = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    REQUIRE(carrier && added);
    CHECK(world.With<BoxComponent>(
        carrier.Value(), [](BoxComponent& box) noexcept { CHECK(ConfigurePerPolyBox(box)); }));
    const ObjectHandle mesh = added.Value();
    CHECK(world.With<SkeletalMeshComponent>(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetEnablePerPolyCollision(true);
        component.SetSimulatePhysics(true);
    }));
    REQUIRE(world.With<Actor>(actor.Value(),
                              [&](Actor& value) noexcept { return value.SetRootComponent(mesh); }));
    REQUIRE(world.SetActorMovedByServer(actor.Value(), true));
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(ApplyPerPolyMesh(rig, mesh, true, {}));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        ReceivedPlacement placement;
        placement.parent = carrier.Value();
        placement.welded = true;
        CHECK(component.ApplyReceivedPlacement(placement));
        CHECK(!component.IsWelded() && !component.BodyHandle().IsNull());
        CHECK(component.Parent() == carrier.Value() && !component.IsSimulatingPhysics());
    });
    REQUIRE(world.ReleaseReceivedActor(actor.Value()));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.IsMovedByServer() && !component.IsWelded());
        CHECK(component.Parent() == carrier.Value() && !component.BodyHandle().IsNull());
    });
}

// 9.9.1절 PH9e2b2·PH9e2c: 시뮬레이션을 켠 채 만들면 body는 Dynamic이지만 컴포넌트는 그 자리다(UE
// SyncComponentToRBPhysics — GetBodyInstance null). pose Tick이 body를 컴포넌트 자리로 되돌리고
// 속도는 그대로라 낙하 속도가 쌓인다(UE SetGlobalPose). 컴포넌트 충격량은 body에 닿지 않는다.
TEST(SkeletalPerPoly_SimulatedBodyResultsStayOff) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh =
        SpawnPerPoly(rig, true, true, {}, [](SkeletalMeshComponent& component) noexcept {
            component.SetSimulatePhysics(true);
        });
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    const BodyKinematics before = rig.Read(body);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.AddImpulse(Vec3d(PerPolyImpulse, 0.0, 0.0), true);
    });
    rig.Frames(PerPolyFrames);
    const BodyKinematics after = rig.Read(body);
    CHECK(after.location.z <= before.location.z);
    CHECK(after.location.z > before.location.z - PerPolySingleStepFallBound);
    CHECK(after.linearVelocity.z < -PerPolyAccumulatedFallSpeed);
    CHECK(after.linearVelocity.x == 0.0);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.WorldLocation() == Vec3d::Zero());
    });
}

// 9.9.1절 PH9e2b2: 삼각형 재질은 그 삼각형 슬롯의 물리 재질이고, body 대체 재질은 슬롯 0이다.
// 대체 재질은 모드와 상관없이 슬롯 0이다(9.9.12절 PH9e13a — 뼈 body도 body 재질이 없으면 쓴다).
TEST(SkeletalPerPoly_SlotMaterials) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    BodyMaterial slots[PerPolyTriangles];
    slots[0].source = PerPolySlotAsset0;
    slots[1].source = PerPolySlotAsset1;
    const ObjectHandle mesh = SpawnPerPoly(
        rig, false, true, {}, [](SkeletalMeshComponent&) noexcept {},
        Span<const BodyMaterial>(slots));
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.GetBodyMaterial().source == PerPolySlotAsset0);
        component.SetEnablePerPolyCollision(true);
        CHECK(component.GetBodyMaterial().source == PerPolySlotAsset0);
    });
    CHECK(TraceMaterialAt(rig, PerPolyOffDiagonal, -PerPolyOffDiagonal) == PerPolySlotAsset0);
    CHECK(TraceMaterialAt(rig, -PerPolyOffDiagonal, PerPolyOffDiagonal) == PerPolySlotAsset1);
}

} // namespace rocks::test::skeletal_mesh_per_poly_physics_tests_file
