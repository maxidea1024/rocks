// SkeletalMeshComponent 지연 kinematic 갱신 시험이다(Docs/Design/PhysicsModule 9.9.6절 PH9e7):
// deferKinematicBoneUpdate·PhysicsOnly면 컴포넌트 이동이 장면 표시만 하고 다음 물리 진행 전에
// 순간이동으로 반영됨, 표시 합치기 규칙, teleport 표시만 시뮬레이션 body를 옮김, pause 중 반영
// 없음, 물리 루프 뒤 부모 이동은 바로 갱신, 물리 상태를 지우면 표시도 지움, per-poly도 미룸.
#include "SkeletalMeshPerPolyTestSupport.h"

#include <World/Physics/MoveOptions.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>

namespace rocks::test::skeletal_mesh_deferred_kinematic_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using skeletal_mesh_per_poly_test_support::OwnBody;
using skeletal_mesh_per_poly_test_support::SpawnPerPoly;
using skinned_mesh_component_tests_file::EmptyActor;

namespace {

// 컴포넌트·부모를 옮기는 거리(cm)다.
constexpr double Shift = 30.0;

bool NearLocation(const Vec3d& value, const Vec3d& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

PhysicsBodyHandle BodyOf(Ragdoll& rig, ObjectHandle mesh, int32 body) noexcept {
    PhysicsBodyHandle handle;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(body));
        handle = component.PhysicsBodies()[static_cast<usize>(body)];
    });
    return handle;
}

// constraint 없는 래그돌이다(arm 시뮬레이션·root·hand kinematic, 중력 끔). setup은 메시를 넣기
// 전에 부른다.
template <class Setup>
ObjectHandle SpawnLoose(Ragdoll& rig, Setup&& setup) noexcept {
    SharedPtr<PhysicsAssetShared> physics =
        rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, false);
    if (!physics) {
        return {};
    }

    return rig.Spawn(
        [&](SkeletalMeshComponent& component) noexcept {
            component.SetEnableGravity(false);
            setup(component);
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
}

ObjectHandle SpawnDeferred(Ragdoll& rig) noexcept {
    return SpawnLoose(rig, [](SkeletalMeshComponent& component) noexcept {
        component.SetDeferKinematicBoneUpdate(true);
    });
}

// 컴포넌트를 y로 Shift만큼 옮긴다(options의 teleport).
void ShiftMesh(Ragdoll& rig, ObjectHandle mesh,
               TeleportMode teleport = TeleportMode::None) noexcept {
    MoveOptions options;
    options.teleport = teleport;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        auto moved = component.MoveComponent(Vec3d(0.0, Shift, 0.0), component.WorldQuaternion(),
                                             false, nullptr, options);
        CHECK(moved && moved.Value());
    });
}

bool Deferred(Ragdoll& rig, ObjectHandle mesh) noexcept {
    return rig.Scene().HasDeferredKinematicUpdate(mesh);
}

// 다른 Actor의 Box(충돌 없음)에 mesh를 붙이고 Box handle을 돌려준다.
ObjectHandle AttachToParent(Ragdoll& rig, ObjectHandle mesh) noexcept {
    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return {};
    }

    auto added = rig.fixture.world->AddComponent<BoxComponent>(actor.Value());
    if (!added) {
        return {};
    }

    const ObjectHandle parent = added.Value();
    auto configured = rig.fixture.world->With<BoxComponent>(parent, [](BoxComponent& box) noexcept {
        return box.SetCollisionEnabled(CollisionEnabled::NoCollision).IsOk();
    });
    if (!configured || !configured.Value()) {
        return {};
    }

    bool attached = false;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        attached = component.AttachTo(parent).IsOk();
    });
    return attached ? parent : ObjectHandle{};
}

void ShiftParent(World& world, ObjectHandle parent) noexcept {
    auto moved = world.With<BoxComponent>(parent, [](BoxComponent& box) noexcept {
        return box
            .SetWorldLocationAndRotation(box.WorldLocation() + Vec3d(0.0, Shift, 0.0),
                                         box.WorldQuaternion())
            .IsOk();
    });
    CHECK(moved && moved.Value());
}

// 물리 루프 뒤 엔진 단계(LateUpdate CameraUpdate 자리)에서 부모와 mesh를 옮기고 표시를 읽는다.
struct LateMoves {
    ObjectHandle mesh;
    ObjectHandle parent;
    bool ran = false;
    bool framePhysicsDone = false;
    bool deferredAfterParent = true;
    bool deferredAfterDirect = false;
};

Result<void> MoveLate(World& world, const TickContext&, void* user) noexcept {
    LateMoves& late = *static_cast<LateMoves*>(user);
    late.ran = true;
    late.framePhysicsDone = world.FramePhysicsDone();
    PhysicsScene& scene = *world.GetPhysicsScene();
    ShiftParent(world, late.parent);
    late.deferredAfterParent = scene.HasDeferredKinematicUpdate(late.mesh);
    auto moved =
        world.With<SkeletalMeshComponent>(late.mesh, [](SkeletalMeshComponent& component) noexcept {
            return component
                .SetWorldLocationAndRotation(component.WorldLocation() + Vec3d(0.0, Shift, 0.0),
                                             component.WorldQuaternion())
                .IsOk();
        });
    CHECK(moved && moved.Value());
    late.deferredAfterDirect = scene.HasDeferredKinematicUpdate(late.mesh);
    return Result<void>::Success();
}

} // namespace

// 칸을 켜면 컴포넌트 이동은 표시만 하고 body는 옛 자리다. 다음 Tick의 물리 진행 전에 순간이동으로
// 반영돼 kinematic body가 새 자리에 속도 0으로 있다. 칸을 끄면 표시 없이 바로 갱신한다.
TEST(SkeletalPhysics_DeferredKinematicWaitsForPhysics) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnDeferred(rig);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Vec3d handStart = rig.Read(hand).location;
    CHECK(!Deferred(rig, mesh));

    ShiftMesh(rig, mesh);
    CHECK(Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(hand).location, handStart));
    rig.Frames(1);
    CHECK(!Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(hand).location, handStart + Vec3d(0.0, Shift, 0.0)));
    CHECK(NearLocation(rig.Read(hand).linearVelocity, Vec3d::Zero()));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetDeferKinematicBoneUpdate(false);
    });
    ShiftMesh(rig, mesh);
    CHECK(!Deferred(rig, mesh));
    rig.Frames(1);
    CHECK(NearLocation(rig.Read(hand).location, handStart + Vec3d(0.0, Shift * 2.0, 0.0)));
}

// 칸이 꺼져도 컴포넌트 충돌 켬이 PhysicsOnly면 미룬다(UE — 질의에 안 나오는 body).
TEST(SkeletalPhysics_DeferredKinematicPhysicsOnly) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::PhysicsOnly));
    });
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Vec3d handStart = rig.Read(hand).location;
    ShiftMesh(rig, mesh);
    CHECK(Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(hand).location, handStart));
    rig.Frames(1);
    CHECK(!Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(hand).location, handStart + Vec3d(0.0, Shift, 0.0)));
}

// 장면 표시 합치기(UE MarkForPreSimKinematicUpdate): None 뒤 TeleportPhysics는 올리고,
// ResetPhysics는 올리지 않으며 먼저 한 ResetPhysics는 남는다. needsSkinning은 OR, 순서는 처음
// 표시 순, 지우기·null handle.
TEST(SkeletalPhysics_DeferredKinematicMergeRules) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle first = rig.Spawn();
    const ObjectHandle second = rig.Spawn();
    REQUIRE(!first.IsNull() && !second.IsNull());
    PhysicsScene& scene = rig.Scene();
    (void)scene.TakeDeferredKinematicUpdates();

    CHECK(scene.MarkDeferredKinematicUpdate(first, TeleportMode::None, false));
    CHECK(scene.MarkDeferredKinematicUpdate(second, TeleportMode::ResetPhysics, false));
    CHECK(scene.MarkDeferredKinematicUpdate(first, TeleportMode::TeleportPhysics, false));
    CHECK(scene.MarkDeferredKinematicUpdate(second, TeleportMode::TeleportPhysics, true));
    CHECK(scene.MarkDeferredKinematicUpdate(first, TeleportMode::None, false));
    Span<const DeferredKinematicUpdate> taken = scene.TakeDeferredKinematicUpdates();
    REQUIRE(taken.Size() == 2u);
    CHECK(taken[0].component == first);
    CHECK(taken[0].teleport == TeleportMode::TeleportPhysics);
    CHECK(!taken[0].needsSkinning);
    CHECK(taken[1].component == second);
    CHECK(taken[1].teleport == TeleportMode::ResetPhysics);
    CHECK(taken[1].needsSkinning);
    CHECK(scene.TakeDeferredKinematicUpdates().IsEmpty());

    CHECK(scene.MarkDeferredKinematicUpdate(first, TeleportMode::None, true));
    CHECK(scene.MarkDeferredKinematicUpdate(second, TeleportMode::None, false));
    scene.ClearDeferredKinematicUpdate(first);
    scene.ClearDeferredKinematicUpdate(first);
    CHECK(!scene.HasDeferredKinematicUpdate(first));
    CHECK(scene.HasDeferredKinematicUpdate(second));
    taken = scene.TakeDeferredKinematicUpdates();
    REQUIRE(taken.Size() == 1u);
    CHECK(taken[0].component == second);

    auto rejected = scene.MarkDeferredKinematicUpdate(ObjectHandle{}, TeleportMode::None, false);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
}

// teleport 없는 표시는 시뮬레이션 body(arm)를 두고, teleport 표시는 옮긴다(UE 반영 조건
// !simulating || teleport ≠ None).
TEST(SkeletalPhysics_DeferredKinematicTeleportMovesSimulating) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnDeferred(rig);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Vec3d armStart = rig.Read(arm).location;
    const Vec3d handStart = rig.Read(hand).location;

    ShiftMesh(rig, mesh);
    rig.Frames(1);
    CHECK(NearLocation(rig.Read(arm).location, armStart));
    CHECK(NearLocation(rig.Read(hand).location, handStart + Vec3d(0.0, Shift, 0.0)));

    ShiftMesh(rig, mesh, TeleportMode::TeleportPhysics);
    CHECK(Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(arm).location, armStart));
    rig.Frames(1);
    // 반영은 그 프레임 pose Tick(지난 섞기를 애니메이션 pose로 되돌림) 뒤라 arm은 애니메이션
    // 자세로 간다(UE도 PrePhysics 애니메이션 평가 뒤 StartPhysics 반영 — 바로 teleport는 섞인
    // 자세를 지킨다).
    CHECK(NearLocation(rig.Read(arm).location, armStart + Vec3d(0.0, Shift * 2.0, 0.0)));
    CHECK(NearLocation(rig.Read(hand).location, handStart + Vec3d(0.0, Shift * 2.0, 0.0)));
}

// pause 중 Tick은 반영하지 않는다(UE StartPhysics tick은 일시정지 중 돌지 않는다).
TEST(SkeletalPhysics_DeferredKinematicWaitsWhilePaused) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnDeferred(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Vec3d handStart = rig.Read(hand).location;
    ShiftMesh(rig, mesh);
    rig.fixture.world->SetPaused(true);
    rig.Frames(1);
    CHECK(Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(hand).location, handStart));
    rig.fixture.world->SetPaused(false);
    rig.Frames(1);
    CHECK(!Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(hand).location, handStart + Vec3d(0.0, Shift, 0.0)));
}

// 부모에서 전해진 이동은 Tick 밖이면 미루고, 그 프레임 물리 루프 뒤면 바로 갱신한다. 같은 자리의
// 직접 이동은 미룬다.
TEST(SkeletalPhysics_DeferredKinematicParentMoves) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnDeferred(rig);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle parent = AttachToParent(rig, mesh);
    REQUIRE(!parent.IsNull());
    rig.Frames(1);
    CHECK(!Deferred(rig, mesh));
    CHECK(!rig.fixture.world->FramePhysicsDone());

    ShiftParent(*rig.fixture.world, parent);
    CHECK(Deferred(rig, mesh));
    rig.Frames(1);
    CHECK(!Deferred(rig, mesh));

    LateMoves late;
    late.mesh = mesh;
    late.parent = parent;
    REQUIRE(rig.fixture.world->SetEngineStage(EngineStage::CameraUpdate, &MoveLate, &late));
    rig.Frames(1);
    rig.fixture.world->ClearEngineStage(EngineStage::CameraUpdate);
    CHECK(late.ran);
    CHECK(late.framePhysicsDone);
    CHECK(!late.deferredAfterParent);
    CHECK(late.deferredAfterDirect);
    CHECK(!rig.fixture.world->FramePhysicsDone());
}

// 물리 상태를 지우면(충돌 끔) 표시도 지운다.
TEST(SkeletalPhysics_DeferredKinematicClearedWithPhysicsState) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnDeferred(rig);
    REQUIRE(!mesh.IsNull());
    ShiftMesh(rig, mesh);
    CHECK(Deferred(rig, mesh));
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
    });
    CHECK(!Deferred(rig, mesh));
    rig.Frames(1);
}

// per-poly도 미루고 다음 물리 진행 전에 반영한다(UE는 per-poly 갈래 앞에서 미룬다).
TEST(SkeletalPhysics_DeferredKinematicPerPoly) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh =
        SpawnPerPoly(rig, true, true, {}, [](SkeletalMeshComponent& component) noexcept {
            component.SetDeferKinematicBoneUpdate(true);
        });
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    const Vec3d start = rig.Read(body).location;
    ShiftMesh(rig, mesh);
    CHECK(Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(body).location, start));
    rig.Frames(1);
    CHECK(!Deferred(rig, mesh));
    CHECK(NearLocation(rig.Read(body).location, start + Vec3d(0.0, Shift, 0.0)));
}

} // namespace rocks::test::skeletal_mesh_deferred_kinematic_tests_file
