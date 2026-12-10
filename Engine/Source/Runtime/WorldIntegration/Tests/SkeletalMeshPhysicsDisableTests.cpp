// SkeletalMeshComponent 래그돌 body 물리 끔 시험이다(Docs/Design/PhysicsModule 9.9.5절 PH9e6b):
// bone 아래 끔(자기 포함·제외, None은 모든 body), 끈 body는 시뮬레이션하지 않고 컴포넌트 질의에서
// 빠짐, 다시 켜면 뼈 자세로 순간이동·시뮬레이션 재개, 뼈 body 끔 읽기, 물리 상태를 다시 만들면
// 켜짐, 물리 상태가 없으면 Warning·무동작.
#include "RagdollTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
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
bool SpawnArmBox(Ragdoll& rig) noexcept {
    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return false;
    }

    auto added = rig.fixture.world->AddComponent<BoxComponent>(actor.Value());
    if (!added) {
        return false;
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
    return configured && configured.Value();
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

    // 끈 동안 다른 자리로 옮겨도 다시 켜면 뼈 자세로 돌아온다(UE GetBoneMatrix TeleportPhysics).
    rig.Scene().SetBodyTransform(
        arm, Transform(Quatd::Identity(), armStart + Vec3d(0.0, MovedAway, 0.0), Vec3d::One()),
        TeleportMode::TeleportPhysics);
    rig.Scene().SetBodyTransform(
        hand, Transform(Quatd::Identity(), handStart + Vec3d(0.0, MovedAway, 0.0), Vec3d::One()),
        TeleportMode::TeleportPhysics);
    Vec3d armBone;
    Vec3d handBone;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const Transform3d world = Transform(component.WorldQuaternion(), component.WorldLocation(),
                                            component.WorldScale3D())
                                      .ToTransform3d();
        const Span<const Transform3f> pose = component.ComponentSpaceTransforms();
        const int32 armIndex = component.BoneIndex(armName);
        const int32 handIndex = component.BoneIndex(handName);
        REQUIRE(armIndex >= 0 && handIndex >= 0);
        armBone = Transform3d::MultiplyDiscardShear(
                      pose[static_cast<usize>(armIndex)].ToTransform3d(), world)
                      .translation;
        handBone = Transform3d::MultiplyDiscardShear(
                       pose[static_cast<usize>(handIndex)].ToTransform3d(), world)
                       .translation;
        component.SetAllBodiesBelowPhysicsDisabled(armName, false);
        CHECK(!component.IsBodyPhysicsDisabled(armName));
    });
    CHECK(NearLocation(rig.Read(arm).location, armBone));
    CHECK(NearLocation(rig.Read(hand).location, handBone));
    CHECK(rig.Read(arm).awake);
    const double enabledZ = rig.Read(arm).location.z;
    rig.Frames(FallFrames);
    CHECK(rig.Read(arm).location.z < enabledZ - FallenDepth);
}

// 컴포넌트 overlap(body마다)은 끈 body를 건너뛴다(UE AreAllDisabled 거르기).
TEST(SkeletalPhysics_DisabledBodySkipsComponentQuery) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false);
    REQUIRE(!mesh.IsNull());
    REQUIRE(SpawnArmBox(rig));
    const Name armName = rig.assets.Intern("arm");
    CHECK(MeshOverlaps(rig, mesh) == 1u);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(armName, true, false);
    });
    CHECK(MeshOverlaps(rig, mesh) == 1u);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(armName, true);
    });
    CHECK(MeshOverlaps(rig, mesh) == 0u);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesBelowPhysicsDisabled(armName, false);
    });
    CHECK(MeshOverlaps(rig, mesh) == 1u);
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
