// SkeletalMeshComponent 래그돌 body 물리 끔 시험이다(Docs/Design/PhysicsModule 9.9.5절 PH9e6b):
// bone 아래 끔(자기 포함·제외, None은 모든 body), 끈 body는 시뮬레이션하지 않고 컴포넌트 질의에서
// 빠짐, 다시 켜면 뼈 자세로 순간이동·시뮬레이션 재개, 뼈 body 끔 읽기, 물리 상태를 다시 만들면
// 켜짐, 물리 상태가 없으면 Warning·무동작.
#include "RagdollTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>

namespace rocks::test::skeletal_mesh_physics_disable_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using skinned_mesh_component_tests_file::EmptyActor;

namespace {

// 떨어지는 프레임 수와 떨어졌다고 보는 거리(cm)다(0.5초 자유 낙하는 100 cm 넘게).
constexpr int FallFrames = 30;
constexpr double FallenDepth = 10.0;
// 끈 body를 다른 자리로 옮기는 거리(cm)다(다시 켜면 뼈 자세로 돌아온다).
constexpr double MovedAway = 50.0;
// arm 뼈만 덮는 상자의 반 크기(cm)다(body 반지름 2 cm, 뼈 간격 10 cm — root·hand와 겹치지 않는다).
constexpr double ArmBoxHalf = 3.0;

// 끈 동안 body를 돌려 두는 각(도)과 회전 비교 허용 오차(|dot| 기준)다.
constexpr double TurnDegrees = 90.0;
constexpr double RotationTolerance = 1.0e-6;
// 아래로 쓰는 컴포넌트 sweep의 반 길이(cm)다(arm 상자를 지나고 root·hand는 상자 밖).
constexpr double SweepHalfLength = 20.0;
// 끈 kinematic body가 따라갈 컴포넌트 이동(cm)이다.
constexpr double ComponentShift = 30.0;

bool NearLocation(const Vec3d& value, const Vec3d& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

bool SameRotation(const Quatd& a, const Quatd& b) noexcept {
    const double dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    return math::Abs(math::Abs(dot) - 1.0) <= RotationTolerance;
}

PhysicsBodyHandle BodyOf(Ragdoll& rig, ObjectHandle mesh, int32 body) noexcept {
    PhysicsBodyHandle handle;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(body));
        handle = component.PhysicsBodies()[static_cast<usize>(body)];
    });
    return handle;
}

// constraint 없는 래그돌이다(arm 시뮬레이션·root·hand kinematic). 모든 채널을 막는다.
ObjectHandle SpawnLoose(Ragdoll& rig, bool gravity) noexcept {
    SharedPtr<PhysicsAssetShared> physics =
        rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, false);
    if (!physics) {
        return {};
    }

    return rig.Spawn(
        [&](SkeletalMeshComponent& component) noexcept {
            component.SetEnableGravity(gravity);
            CHECK(component.SetCollisionResponseToAllChannels(CollisionResponse::Block));
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
}

// arm 뼈 자리만 덮는 Static 상자다(모든 채널 Block, WorldStatic).
ObjectHandle SpawnArmBox(Ragdoll& rig) noexcept {
    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return {};
    }

    auto added = rig.fixture.world->AddComponent<BoxComponent>(actor.Value());
    if (!added) {
        return {};
    }

    auto configured =
        rig.fixture.world->With<BoxComponent>(added.Value(), [](BoxComponent& box) noexcept {
            const bool placed =
                box.SetBoxExtent(Vec3d(ArmBoxHalf, ArmBoxHalf, ArmBoxHalf)).IsOk() &&
                box.SetRelativeLocation(Vec3d(BoneSpacing, 0.0, 0.0)).IsOk() &&
                box.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
                box.SetCollisionObjectType(CollisionChannel::WorldStatic).IsOk() &&
                box.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk();
            box.SetMobility(ComponentMobility::Static);
            return placed;
        });
    return configured && configured.Value() ? added.Value() : ObjectHandle{};
}

// 컴포넌트를 지금 자리 위에서 아래로 쓰는 sweep(body마다 — 9.9.2절)이 target을 맞힌 수다.
usize MeshSweepHits(Ragdoll& rig, ObjectHandle mesh, ObjectHandle target) noexcept {
    Vec3d location;
    Quatd rotation;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        location = component.WorldLocation();
        rotation = component.WorldQuaternion();
    });
    Array<HitResult> hits(rig.fixture.allocator);
    const Vec3d half(0.0, 0.0, SweepHalfLength);
    auto traced = ComponentTraceAll(*rig.fixture.world, mesh, location + half, location - half,
                                    rotation, {}, hits);
    CHECK(traced);
    usize count = 0;
    for (const HitResult& hit : hits) {
        if (hit.component == target) {
            ++count;
        }
    }

    return count;
}

// 컴포넌트 overlap(body마다 — 9.9.2절)의 겹침 수다.
usize MeshOverlaps(Ragdoll& rig, ObjectHandle mesh) noexcept {
    Vec3d location;
    Quatd rotation;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        location = component.WorldLocation();
        rotation = component.WorldQuaternion();
    });
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    auto overlapped =
        ComponentOverlapAll(*rig.fixture.world, mesh, location, rotation, {}, overlaps);
    CHECK(overlapped);
    return overlaps.Size();
}

// 물리 상태 없음 경고 수다(ForEachBodyBelow).
class NoBodiesWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (StringView(event.message)
                .Contains("has no ragdoll bodies", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

} // namespace

// arm 아래(arm·hand)를 끄면 그 body만 꺼지고 시뮬레이션하는 arm이 떨어지지 않는다. includeSelf
// 거짓은 hand만, None은 모든 body다. 다시 켜면 끈 동안 옮긴 body가 뼈 자세로 돌아오고 arm이
// 떨어진다.
TEST(SkeletalPhysics_DisableBelow) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, true);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Vec3d armStart = rig.Read(arm).location;
    const Vec3d handStart = rig.Read(hand).location;
    const Name rootName = rig.assets.Intern("root");
    const Name armName = rig.assets.Intern("arm");
    const Name handName = rig.assets.Intern("hand");

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(armName, true, false);
        CHECK(!component.IsBodyPhysicsDisabled(armName));
        CHECK(component.IsBodyPhysicsDisabled(handName));
        CHECK(!component.IsBodyPhysicsDisabled(rootName));
        component.SetAllBodiesBelowPhysicsDisabled(Name(), true);
        CHECK(component.IsBodyPhysicsDisabled(rootName));
        CHECK(component.IsBodyPhysicsDisabled(Name()));
        component.SetAllBodiesBelowPhysicsDisabled(rootName, false, false);
        CHECK(component.IsBodyPhysicsDisabled(rootName));
        CHECK(!component.IsBodyPhysicsDisabled(armName));
        CHECK(!component.IsBodyPhysicsDisabled(handName));
        component.SetAllBodiesBelowPhysicsDisabled(rootName, false);
        CHECK(!component.IsBodyPhysicsDisabled(rootName));
        CHECK(!component.IsBodyPhysicsDisabled(rig.assets.Intern("nobody")));

        component.SetAllBodiesBelowPhysicsDisabled(armName, true);
        CHECK(component.IsBodyPhysicsDisabled(armName));
        CHECK(component.IsBodyPhysicsDisabled(handName));
        CHECK(!component.IsBodyPhysicsDisabled(rootName));
    });
    rig.Frames(FallFrames);
    CHECK(NearLocation(rig.Read(arm).location, armStart));

    // 끈 동안 다른 자리·회전으로 옮겨도 다시 켜면 뼈 자세로 돌아온다(UE GetBoneMatrix
    // TeleportPhysics).
    auto turn = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(TurnDegrees));
    REQUIRE(turn);
    rig.Scene().SetBodyTransform(
        arm, Transform(turn.Value(), armStart + Vec3d(0.0, MovedAway, 0.0), Vec3d::One()),
        TeleportMode::TeleportPhysics);
    rig.Scene().SetBodyTransform(
        hand, Transform(turn.Value(), handStart + Vec3d(0.0, MovedAway, 0.0), Vec3d::One()),
        TeleportMode::TeleportPhysics);
    Vec3d armBone;
    Vec3d handBone;
    Quatd armBoneRotation;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const Transform3d world = Transform(component.WorldQuaternion(), component.WorldLocation(),
                                            component.WorldScale3D())
                                      .ToTransform3d();
        const Span<const Transform3f> pose = component.ComponentSpaceTransforms();
        const int32 armIndex = component.BoneIndex(armName);
        const int32 handIndex = component.BoneIndex(handName);
        REQUIRE(armIndex >= 0 && handIndex >= 0);
        const Transform3d armWorld = Transform3d::MultiplyDiscardShear(
            pose[static_cast<usize>(armIndex)].ToTransform3d(), world);
        armBone = armWorld.translation;
        armBoneRotation = armWorld.rotation;
        handBone = Transform3d::MultiplyDiscardShear(
                       pose[static_cast<usize>(handIndex)].ToTransform3d(), world)
                       .translation;
        component.SetAllBodiesBelowPhysicsDisabled(armName, false);
        CHECK(!component.IsBodyPhysicsDisabled(armName));
    });
    CHECK(NearLocation(rig.Read(arm).location, armBone));
    CHECK(SameRotation(rig.Read(arm).rotation, armBoneRotation));
    CHECK(!SameRotation(armBoneRotation, turn.Value()));
    CHECK(NearLocation(rig.Read(hand).location, handBone));
    CHECK(rig.Read(arm).awake);
    const double enabledZ = rig.Read(arm).location.z;
    rig.Frames(FallFrames);
    CHECK(rig.Read(arm).location.z < enabledZ - FallenDepth);
}

// 컴포넌트 sweep(body마다)은 끈 body를 건너뛴다(UE ComponentSweepMulti의 AreAllDisabled 거르기).
// 컴포넌트 overlap은 끈 body도 본다(UE skeletal ComponentOverlapMultiImpl은 모든 body).
TEST(SkeletalPhysics_DisabledBodySkipsComponentSweep) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const ObjectHandle box = SpawnArmBox(rig);
    REQUIRE(!box.IsNull());
    const Name armName = rig.assets.Intern("arm");
    CHECK(MeshSweepHits(rig, mesh, box) == 1u);
    CHECK(MeshOverlaps(rig, mesh) == 1u);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(armName, true, false);
    });
    CHECK(MeshSweepHits(rig, mesh, box) == 1u);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(armName, true);
    });
    CHECK(MeshSweepHits(rig, mesh, box) == 0u);
    CHECK(MeshOverlaps(rig, mesh) == 1u);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(armName, false);
    });
    CHECK(MeshSweepHits(rig, mesh, box) == 1u);
}

// 끈 kinematic body(hand)는 컴포넌트를 옮기면 kinematic 뼈 갱신으로 목표 없이 그 자리로 옮겨지고
// 속도가 0이다. 다시 켜도 튀지 않는다.
TEST(SkeletalPhysics_DisabledKinematicFollowsBones) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Vec3d handStart = rig.Read(hand).location;
    const Vec3d moved = handStart + Vec3d(0.0, ComponentShift, 0.0);
    const Name handName = rig.assets.Intern("hand");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(handName, true);
        CHECK(component.SetWorldLocationAndRotation(component.WorldLocation() +
                                                        Vec3d(0.0, ComponentShift, 0.0),
                                                    component.WorldQuaternion()));
    });
    CHECK(NearLocation(rig.Read(hand).location, moved));
    rig.Frames(1);
    CHECK(NearLocation(rig.Read(hand).location, moved));
    CHECK(NearLocation(rig.Read(hand).linearVelocity, Vec3d::Zero()));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(handName, false);
    });
    rig.Frames(1);
    CHECK(NearLocation(rig.Read(hand).location, moved));
    CHECK(NearLocation(rig.Read(hand).linearVelocity, Vec3d::Zero()));
}

// 물리 상태를 다시 만들면 모든 body가 켜져 있다(UE: 새 body instance는 켜짐).
TEST(SkeletalPhysics_DisableResetsWithPhysicsState) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const Name armName = rig.assets.Intern("arm");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(Name(), true);
        CHECK(component.IsBodyPhysicsDisabled(armName));
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        CHECK(!component.IsBodyPhysicsDisabled(armName));
        CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
        REQUIRE(!component.PhysicsBodies().IsEmpty());
        CHECK(!component.IsBodyPhysicsDisabled(armName));
        CHECK(!component.IsBodyPhysicsDisabled(Name()));
    });
}

// WorldSettings 3.4.1절: Actor 충돌을 꺼도 뼈 body는 남는다(body 구조는 자기 값). 꺼진 동안 충돌
// 설정을 바꿔도 body가 지워지지 않고, 꺼진 채 메시를 넣어도 body가 생긴다. 켜도 그대로다.
TEST(SkeletalPhysics_ActorCollisionFlagKeepsBodies) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    auto setActorCollision = [&](ObjectHandle mesh, bool enable) noexcept {
        ObjectHandle owner;
        rig.Inspect(
            mesh, [&](SkeletalMeshComponent& component) noexcept { owner = component.GetOwner(); });
        return world
            .With<Actor>(
                owner,
                [enable](Actor& actor) noexcept { return actor.SetActorEnableCollision(enable); })
            .IsOk();
    };
    auto bodies = [&](ObjectHandle mesh) noexcept {
        usize count = 0;
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            count = component.PhysicsBodies().Size();
        });
        return count;
    };
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    const usize made = bodies(mesh);
    REQUIRE(made > 0);
    REQUIRE(setActorCollision(mesh, false));
    CHECK(bodies(mesh) == made);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryOnly));
        CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
    });
    CHECK(bodies(mesh) == made);
    REQUIRE(setActorCollision(mesh, true));
    CHECK(bodies(mesh) == made);

    const ObjectHandle late = rig.Spawn([&](SkeletalMeshComponent& component) noexcept {
        CHECK(world.With<Actor>(component.GetOwner(), [](Actor& actor) noexcept {
            return actor.SetActorEnableCollision(false);
        }));
    });
    REQUIRE(!late.IsNull());
    const usize lateMade = bodies(late);
    CHECK(lateMade > 0);
    REQUIRE(setActorCollision(late, true));
    CHECK(bodies(late) == lateMade);
}

// 물리 상태가 없으면(NoCollision) Below 끔은 ForEachBodyBelow의 Warning 뒤 무동작이고, 읽기는
// 거짓이다.
TEST(SkeletalPhysics_DisableWithoutPhysicsState) {
    NoBodiesWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
    });
    REQUIRE(!mesh.IsNull());
    (void)logs.Pump();
    const uint32 before = warnings.count;
    const Name armName = rig.assets.Intern("arm");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().IsEmpty());
        component.SetAllBodiesBelowPhysicsDisabled(armName, true);
        CHECK(!component.IsBodyPhysicsDisabled(armName));
    });
    (void)logs.Pump();
    CHECK(warnings.count == before + 1u);
}

} // namespace rocks::test::skeletal_mesh_physics_disable_tests_file
