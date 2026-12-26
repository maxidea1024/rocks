// PhysicalAnimationComponent 시험이다(Docs/Design/EngineRuntime 36.11절 CM14c1): 기본값·리플렉션,
// Tick 설정·메시 뒤 선행, Apply 셋(이름·None·includeSelf·프로필·clearNotFound·덮기·값 검사·메시
// 없음), 사본 전 Apply 대기(순서·실패 Warning), drive 값(회전 1.5배·local 선형 0·최대 힘 배율
// 없음), 배율 검사, 메시 바꿈·죽은 메시, 물리 상태 생성 통지, GetBodyTargetTransform, body 없는 뼈
// 아래 Below·물리 상태 전 Below 대기·지연 spawn 연결. CM14c2: constraint desc, instance
// 생성(월드·local 목표·body 없는 항목), Tick 목표 옮기기·순간이동, 물리 상태 재생성, 해제, Jolt
// 끌림.
#include "RagdollTestSupport.h"

#include <Base/Compiler.h>
#include <PhysicsAssets/PhysicsAsset/PhysicalAnimationData.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicalAnimationProfile.generated.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <WorldIntegration/Components/PhysicalAnimationComponent.generated.h>
#include <WorldIntegration/Components/PhysicalAnimationComponent.h>

namespace rocks::test::physical_animation_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::RootBody;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::ErrorOf;
using skinned_mesh_component_tests_file::Fixture;

namespace {

constexpr float Multiplier = 2.0f;
constexpr float Orientation = 100.0f;
constexpr float AngularVelocity = 10.0f;
constexpr float Position = 50.0f;
constexpr float Velocity = 5.0f;
constexpr float MaxLinear = 7.0f;
constexpr float MaxAngular = 9.0f;
constexpr float ProfileOrientation = 30.0f;
constexpr int WarmFrames = 2;
constexpr double MoveHeight = 50.0;  // cm
constexpr double Step = 10.0;        // cm
constexpr double MovingSpeed = 1.0;  // cm/s(kinematic 이동 속도 하한 — 실제는 Step / 프레임)
constexpr double QuarterTurn = 90.0; // 도
// Jolt 끌림 시험: 강한 월드 drive(가속도 방식 — 중력 980 cm/s²에 0.1 cm 남짓 처짐)와 시간.
constexpr float HoldStrength = 10000.0f;
constexpr float HoldDamping = 200.0f;
constexpr int SwingFrames = 30;
constexpr double HeldTolerance = 1.0;  // cm
constexpr double SwungDistance = 50.0; // cm(drive 없이 0.5초 떨어지는 최소 거리 — 약 120 cm)

PhysicalAnimationData Strength(float orientation, bool local = true) noexcept {
    PhysicalAnimationData data;
    data.isLocalSimulation = local;
    data.orientationStrength = orientation;
    data.angularVelocityStrength = AngularVelocity;
    data.positionStrength = Position;
    data.velocityStrength = Velocity;
    data.maxLinearForce = MaxLinear;
    data.maxAngularForce = MaxAngular;
    return data;
}

// 메시의 Actor에 physical animation 컴포넌트를 더하고 메시를 잇는다. 실패하면 빈 handle이다.
ObjectHandle AddAnimation(Ragdoll& rig, ObjectHandle mesh) noexcept {
    World& world = *rig.fixture.world;
    auto owner = world.With<SkeletalMeshComponent>(
        mesh, [](SkeletalMeshComponent& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        return {};
    }

    auto added = world.AddComponent<PhysicalAnimationComponent>(owner.Value());
    if (!added) {
        return {};
    }

    auto linked = world.With<PhysicalAnimationComponent>(
        added.Value(), [&](PhysicalAnimationComponent& value) noexcept {
            return value.SetSkeletalMeshComponent(mesh).IsOk();
        });
    return linked && linked.Value() ? added.Value() : ObjectHandle{};
}

// 래그돌 장면에 physical animation 컴포넌트를 더한다(메시와 같은 Actor).
struct Animated {
    Animated() noexcept {
        if (!rig.ready) {
            return;
        }

        mesh = rig.Spawn();
        if (mesh.IsNull()) {
            return;
        }

        auto owner = rig.fixture.world->With<SkeletalMeshComponent>(
            mesh, [](SkeletalMeshComponent& value) noexcept { return value.GetOwner(); });
        if (!owner) {
            return;
        }

        auto added = rig.fixture.world->AddComponent<PhysicalAnimationComponent>(owner.Value());
        if (!added) {
            return;
        }

        animation = added.Value();
        ready = !animation.IsNull() && Do([&](PhysicalAnimationComponent& value) noexcept {
            return value.SetSkeletalMeshComponent(mesh).IsOk();
        });
    }

    template <class Fn>
    bool Do(Fn&& fn) noexcept {
        auto called = rig.fixture.world->With<PhysicalAnimationComponent>(animation, fn);
        return called && called.Value();
    }

    template <class Fn>
    void Inspect(Fn&& fn) noexcept {
        CHECK(Do([&](PhysicalAnimationComponent& value) noexcept {
            fn(value);
            return true;
        }));
    }

    Name Bone(const char* name) noexcept {
        return rig.assets.Intern(name);
    }

    Ragdoll rig;
    ObjectHandle mesh;
    ObjectHandle animation;
    bool ready = false;
};

// 중력 없이 떠 있는 래그돌(physics asset constraint 없음)에 physical animation을 붙인다.
struct Floating {
    Floating() noexcept {
        if (!rig.ready) {
            return;
        }

        mesh = rig.Spawn(
            [](SkeletalMeshComponent& component) noexcept { component.SetEnableGravity(false); },
            rig.MakePhysics(BodyCollisionResponse::Enabled, false));
        animation = mesh.IsNull() ? ObjectHandle{} : AddAnimation(rig, mesh);
        ready = !animation.IsNull();
    }

    template <class Fn>
    void Inspect(Fn&& fn) noexcept {
        CHECK(rig.fixture.world->With<PhysicalAnimationComponent>(
            animation, [&](PhysicalAnimationComponent& value) noexcept { fn(value); }));
    }

    // 메시를 위로 dz만큼 옮긴다.
    void Move(double dz, TeleportMode teleport) noexcept {
        MoveOptions options;
        options.teleport = teleport;
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            auto moved = component.MoveComponent(Vec3d(0.0, 0.0, dz), component.WorldQuaternion(),
                                                 false, nullptr, options);
            CHECK(moved && moved.Value());
        });
    }

    // 메시를 yaw 도만큼 돌린다(순간이동 — 시뮬레이션하는 body도 함께 돈다).
    void Turn(double yaw) noexcept {
        MoveOptions options;
        options.teleport = TeleportMode::TeleportPhysics;
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            auto moved = component.MoveComponent(Vec3d::Zero(),
                                                 Rotator<double>(0.0, yaw, 0.0).ToQuaternion(),
                                                 false, nullptr, options);
            CHECK(moved && moved.Value());
        });
    }

    Vec3d AnchorVelocity(usize index) noexcept {
        PhysicsBodyHandle anchor;
        Inspect(
            [&](PhysicalAnimationComponent& value) noexcept { anchor = value.AnchorBody(index); });
        CHECK(!anchor.IsNull());
        return anchor.IsNull() ? Vec3d::Zero() : rig.Read(anchor).linearVelocity;
    }

    Vec3d AnchorLocation(usize index) noexcept {
        PhysicsBodyHandle anchor;
        Inspect(
            [&](PhysicalAnimationComponent& value) noexcept { anchor = value.AnchorBody(index); });
        CHECK(!anchor.IsNull());
        return anchor.IsNull() ? Vec3d::Zero() : rig.Read(anchor).location;
    }

    Name Bone(const char* name) noexcept {
        return rig.assets.Intern(name);
    }

    Ragdoll rig;
    ObjectHandle mesh;
    ObjectHandle animation;
    bool ready = false;
};

bool NearVec(const Vec3d& value, double x, double z) noexcept {
    return Near(value.x, x) && Near(value.y, 0.0) && Near(value.z, z);
}

// 중력 아래 arm(Simulated, physics asset constraint 없음 — 떨어진다)을 drive 있이·없이
// SwingFrames 동안 돌리고 arm body z를 돌려준다. edit(rig, animation)는 constraint가 생긴 뒤
// 부른다.
template <class Edit>
double SwingArm(bool driven, Edit&& edit) noexcept {
    Ragdoll rig;
    CHECK(rig.ready);
    const ObjectHandle mesh =
        rig.ready ? rig.Spawn([](SkeletalMeshComponent&) noexcept {},
                              rig.MakePhysics(BodyCollisionResponse::Enabled, false))
                  : ObjectHandle{};
    const ObjectHandle animation = mesh.IsNull() ? ObjectHandle{} : AddAnimation(rig, mesh);
    CHECK(!animation.IsNull());
    if (animation.IsNull()) {
        return 0.0;
    }

    if (driven) {
        PhysicalAnimationData hold;
        hold.isLocalSimulation = false;
        hold.orientationStrength = HoldStrength;
        hold.angularVelocityStrength = HoldDamping;
        hold.positionStrength = HoldStrength;
        hold.velocityStrength = HoldDamping;
        CHECK(rig.fixture.world->With<PhysicalAnimationComponent>(
            animation, [&](PhysicalAnimationComponent& value) noexcept {
                CHECK(value.ApplyPhysicalAnimationSettings(rig.assets.Intern("arm"), hold));
            }));
    }

    rig.Frames(WarmFrames);
    edit(rig, animation);
    rig.Frames(SwingFrames);
    PhysicsBodyHandle arm;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        arm = component.GetBodyHandle(rig.assets.Intern("arm"));
    });
    CHECK(!arm.IsNull());
    return arm.IsNull() ? 0.0 : rig.Read(arm).location.z;
}

double SwingArm(bool driven) noexcept {
    return SwingArm(driven, [](Ragdoll&, ObjectHandle) noexcept {});
}

} // namespace

// 기본값·리플렉션(배율·메시 참조 둘)·Tick 설정, 메시 없음·잘못된 값 거부.
TEST(PhysicalAnimation_DefaultsAndValidation) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    {
        auto base = rig.fixture.types.Acquire(ObjectTypeIdOf<Component>());
        auto lease = rig.fixture.types.Acquire(ObjectTypeIdOf<PhysicalAnimationComponent>());
        REQUIRE(base && lease);
        CHECK(lease.Value().Schema().fields.Size() == base.Value().Schema().fields.Size() + 2);
    }

    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    REQUIRE(actor);
    auto added = rig.fixture.world->AddComponent<PhysicalAnimationComponent>(actor.Value());
    REQUIRE(added);
    auto other = rig.fixture.world->AddComponent<PhysicalAnimationComponent>(actor.Value());
    REQUIRE(other);
    CHECK(rig.fixture.world->With<PhysicalAnimationComponent>(
        added.Value(), [&](PhysicalAnimationComponent& value) noexcept {
            CHECK(value.StrengthMultiplier() == 1.0f);
            CHECK(value.DrivenMesh().IsNull());
            CHECK(value.Drives().IsEmpty());
            CHECK(!value.NeedsPhysicsUpdate());
            CHECK(value.GetTickSettings().tick);
            CHECK(value.GetTickSettings().phase == TickPhase::PrePhysics);
            CHECK(value.GetTickSettings().tickWhenPaused);
            const PhysicalAnimationData data = Strength(Orientation);
            CHECK(ErrorOf(value.ApplyPhysicalAnimationSettings(rig.assets.Intern("arm"), data)) ==
                  ErrorCode::WrongContext);
            CHECK(ErrorOf(value.ApplyPhysicalAnimationProfileBelow({}, {})) ==
                  ErrorCode::WrongContext);
            CHECK(ErrorOf(value.SetStrengthMultiplier(-1.0f)) == ErrorCode::InvalidArgument);
            CHECK(ErrorOf(value.SetStrengthMultiplier(platform::PlatformMath::QuietNaN<float>())) ==
                  ErrorCode::InvalidArgument);
            CHECK(value.StrengthMultiplier() == 1.0f);
            CHECK(value.SetStrengthMultiplier(Multiplier));
            CHECK(value.StrengthMultiplier() == Multiplier);
            // SkeletalMeshComponent가 아닌 handle은 거부한다.
            CHECK(ErrorOf(value.SetSkeletalMeshComponent(other.Value())) ==
                  ErrorCode::InvalidArgument);
            CHECK(value.DrivenMesh().IsNull());
            // 메시 없으면 단위 transform이다.
            CHECK(value.GetBodyTargetTransform(rig.assets.Intern("arm")).translation ==
                  Vec3d::Zero());
        }));
}

// drive 값(36.11절 SetMotorStrength): 회전은 강도 × 배율 × 1.5(최대 힘은 배율만), local이면 선형
// 0, 월드면 선형 강도 × 배율, 가속도 방식, solverValues 거짓(장면이 한 번 더 1.5).
TEST(PhysicalAnimation_MotorDrives) {
    const ConstraintDrives local =
        PhysicalAnimationComponent::MotorDrives(Strength(Orientation), Multiplier);
    const double angular = PhysicalAnimationComponent::AngularDriveScale;
    CHECK(local.slerp.positionDrive && local.slerp.velocityDrive);
    CHECK(Near(local.slerp.stiffness, Orientation * Multiplier * angular));
    CHECK(Near(local.slerp.damping, AngularVelocity * Multiplier * angular));
    CHECK(Near(local.slerp.maxForce, MaxAngular * Multiplier));
    CHECK(Near(local.twist.stiffness, local.slerp.stiffness) &&
          Near(local.swing.damping, local.slerp.damping));
    CHECK(local.angularMode == AngularDriveMode::Slerp);
    CHECK(local.linearAccelerationMode && local.angularAccelerationMode && !local.solverValues);
    CHECK(local.linearX.positionDrive && local.linearY.velocityDrive &&
          local.linearZ.positionDrive);
    CHECK(local.linearX.stiffness == 0.0 && local.linearY.damping == 0.0 &&
          local.linearZ.maxForce == 0.0);
    CHECK(local.positionTarget == Vec3d::Zero() && local.angularVelocityTarget == Vec3d::Zero());

    const ConstraintDrives world =
        PhysicalAnimationComponent::MotorDrives(Strength(Orientation, false), Multiplier);
    const double linear = PhysicalAnimationComponent::LinearDriveScale;
    CHECK(Near(world.linearX.stiffness, Position * Multiplier * linear));
    CHECK(Near(world.linearY.damping, Velocity * Multiplier * linear));
    CHECK(Near(world.linearZ.maxForce, MaxLinear * Multiplier));
}

// Apply 셋: 같은 이름 덮기, 없는 이름 NotFound, None 무동작, 값 검사, Below(includeSelf·None 전체),
// 프로필(없으면 건너뜀·clearNotFound 기본값). 넣으면 갱신 대기가 서고 다음 Tick이 내린다.
TEST(PhysicalAnimation_ApplyRules) {
    Animated scene;
    REQUIRE(scene.ready);
    const Name arm = scene.Bone("arm");
    const Name root = scene.Bone("root");
    const Name hand = scene.Bone("hand");
    scene.rig.Frames(WarmFrames);
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(!value.NeedsPhysicsUpdate());
        CHECK(value.ApplyPhysicalAnimationSettings(arm, Strength(Orientation)));
        CHECK(value.NeedsPhysicsUpdate());
        CHECK(value.ApplyPhysicalAnimationSettings(arm, Strength(Orientation + 1.0f)));
        REQUIRE(value.Drives().Size() == 1u);
        CHECK(value.Drives()[0].bodyName == arm);
        CHECK(value.Drives()[0].orientationStrength == Orientation + 1.0f);
        CHECK(ErrorOf(value.ApplyPhysicalAnimationSettings(
                  scene.Bone("nope"), Strength(Orientation))) == ErrorCode::NotFound);
        CHECK(value.ApplyPhysicalAnimationSettings({}, Strength(Orientation)));
        PhysicalAnimationData bad = Strength(Orientation);
        bad.maxAngularForce = -1.0f;
        CHECK(ErrorOf(value.ApplyPhysicalAnimationSettings(arm, bad)) ==
              ErrorCode::InvalidArgument);
        CHECK(value.Drives().Size() == 1u);
        // arm 아래(자신 빼고)는 hand뿐이다.
        CHECK(value.ApplyPhysicalAnimationSettingsBelow(arm, Strength(Orientation), false));
        REQUIRE(value.Drives().Size() == 2u);
        CHECK(value.Drives()[1].bodyName == hand);
        CHECK(ErrorOf(value.ApplyPhysicalAnimationSettingsBelow(
                  scene.Bone("nope"), Strength(Orientation))) == ErrorCode::NotFound);
        // None은 모든 body다(메시에 없는 뼈의 body 포함 — body 번호 순).
        CHECK(value.ApplyPhysicalAnimationSettingsBelow({}, Strength(Orientation)));
        REQUIRE(value.Drives().Size() == 4u);
        CHECK(value.Drives()[2].bodyName == root);
        CHECK(value.Drives()[3].bodyName == scene.Bone("missing"));
    });
    scene.rig.Frames(1);
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(!value.NeedsPhysicsUpdate());
        // 프로필이 하나도 없으면 시작 body가 있어도 무동작 성공이다.
        CHECK(value.ApplyPhysicalAnimationProfileBelow(root, scene.Bone("Walk")));
        CHECK(!value.NeedsPhysicsUpdate());
        CHECK(ErrorOf(value.ApplyPhysicalAnimationProfileBelow(
                  scene.Bone("nope"), scene.Bone("Walk"))) == ErrorCode::NotFound);
        // clearNotFound면 기본값(모든 강도 0)을 넣는다.
        CHECK(value.ApplyPhysicalAnimationProfileBelow(root, scene.Bone("Walk"), true, true));
        CHECK(value.NeedsPhysicsUpdate());
        REQUIRE(value.Drives().Size() == 4u);
        CHECK(value.Drives()[0].orientationStrength == 0.0f);
        CHECK(value.Drives()[0].isLocalSimulation);
        CHECK(value.Drives()[3].orientationStrength == Orientation);
    });
}

// 프로필: body 프로필이 있는 body만 그 값을 받는다.
TEST(PhysicalAnimation_ProfileBelow) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    auto physics = rig.MakeMutablePhysics();
    REQUIRE(physics);
    PhysicalAnimationProfile walk;
    walk.profileName = rig.assets.Intern("Walk");
    walk.data = Strength(ProfileOrientation);
    REQUIRE(physics->bodies[ArmBody].physicalAnimationProfiles.TryPushBack(walk));
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent&) noexcept {},
                                        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    const ObjectHandle animation = AddAnimation(rig, mesh);
    REQUIRE(!animation.IsNull());
    CHECK(rig.fixture.world->With<PhysicalAnimationComponent>(
        animation, [&](PhysicalAnimationComponent& value) noexcept {
            CHECK(value.ApplyPhysicalAnimationProfileBelow(rig.assets.Intern("root"),
                                                           walk.profileName));
            REQUIRE(value.Drives().Size() == 1u);
            CHECK(value.Drives()[0].bodyName == rig.assets.Intern("arm"));
            CHECK(value.Drives()[0].orientationStrength == ProfileOrientation);
        }));
}

// 사본 전 Apply(ERD120): 메시에 physics asset이 없으면 부름을 대기 목록에 넣고 성공한다. 사본이
// 생기면 다음 Tick이 넣은 순서대로 다시 부르고(같은 이름은 뒤가 남는다), 실패한 부름은 Warning
// 뒤 건너뛴다. 메시를 바꾸면 대기 목록을 비운다.
TEST(PhysicalAnimation_DefersApplyUntilPhysicsAsset) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    REQUIRE(actor);
    auto mesh = rig.fixture.world->AddComponent<SkeletalMeshComponent>(actor.Value());
    auto animation = rig.fixture.world->AddComponent<PhysicalAnimationComponent>(actor.Value());
    REQUIRE(mesh && animation);
    const Name arm = rig.assets.Intern("arm");
    auto with = [&](auto&& fn) noexcept {
        CHECK(rig.fixture.world->With<PhysicalAnimationComponent>(
            animation.Value(), [&](PhysicalAnimationComponent& value) noexcept { fn(value); }));
    };
    with([&](PhysicalAnimationComponent& value) noexcept {
        REQUIRE(value.SetSkeletalMeshComponent(mesh.Value()));
        CHECK(value.ApplyPhysicalAnimationSettings(arm, Strength(Orientation)));
        CHECK(
            value.ApplyPhysicalAnimationSettings(rig.assets.Intern("nope"), Strength(Orientation)));
        CHECK(value.ApplyPhysicalAnimationSettings(arm, Strength(Orientation + 1.0f)));
        CHECK(value.ApplyPhysicalAnimationSettingsBelow(arm, Strength(Orientation), false));
        CHECK(value.PendingApplyCount() == 4u);
        CHECK(value.Drives().IsEmpty());
    });
    rig.Frames(1);
    with([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(value.PendingApplyCount() == 4u);
    });
    REQUIRE(rig.ApplyMesh(mesh.Value(), rig.MakePhysics()));
    rig.Frames(1);
    with([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(value.PendingApplyCount() == 0u);
        REQUIRE(value.Drives().Size() == 2u);
        CHECK(value.Drives()[0].bodyName == arm);
        CHECK(value.Drives()[0].orientationStrength == Orientation + 1.0f);
        CHECK(value.Drives()[1].bodyName == rig.assets.Intern("hand"));
        // 메시를 바꾸면 drive·대기 목록을 비운다.
        CHECK(value.SetSkeletalMeshComponent({}));
        CHECK(value.Drives().IsEmpty() && value.DrivenMesh().IsNull());
    });
}

// 연결: 이 Tick이 메시 Tick 뒤다(거꾸로 건 user 선행은 순환). 메시를 떼면 선행도 뗀다. 메시 물리
// 상태가 다시 만들어지면 갱신 대기가 선다. 메시가 파괴되면 Apply는 WrongContext다.
TEST(PhysicalAnimation_ConnectionAndPhysicsState) {
    Animated scene;
    REQUIRE(scene.ready);
    World& world = *scene.rig.fixture.world;
    CHECK(ErrorOf(world.AddTickPrerequisite(TickPoint{scene.mesh}, TickPoint{scene.animation})) ==
          ErrorCode::CycleDetected);
    scene.rig.Frames(WarmFrames);
    scene.Inspect(
        [](PhysicalAnimationComponent& value) noexcept { CHECK(!value.NeedsPhysicsUpdate()); });
    REQUIRE(scene.rig.With(scene.mesh, [](SkeletalMeshComponent& component) noexcept {
        return component.RecreateSystemStateNow(SystemStateKind::Physics).IsOk();
    }));
    scene.Inspect(
        [](PhysicalAnimationComponent& value) noexcept { CHECK(value.NeedsPhysicsUpdate()); });
    scene.rig.Frames(1);
    REQUIRE(scene.Do([](PhysicalAnimationComponent& value) noexcept {
        return value.SetSkeletalMeshComponent({}).IsOk();
    }));
    REQUIRE(world.AddTickPrerequisite(TickPoint{scene.mesh}, TickPoint{scene.animation}));
    REQUIRE(world.RemoveTickPrerequisite(TickPoint{scene.mesh}, TickPoint{scene.animation}));
    REQUIRE(scene.Do([&](PhysicalAnimationComponent& value) noexcept {
        return value.SetSkeletalMeshComponent(scene.mesh).IsOk();
    }));
    REQUIRE(world.DestroyComponent(scene.mesh));
    scene.rig.Frames(1);
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(ErrorOf(value.ApplyPhysicalAnimationSettings(
                  scene.Bone("arm"), Strength(Orientation))) == ErrorCode::WrongContext);
    });
}

// GetBodyTargetTransform: anchor가 없으면 메시 뼈 월드 transform, 없는 뼈는 단위다.
TEST(PhysicalAnimation_BodyTargetTransform) {
    Animated scene;
    REQUIRE(scene.ready);
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        const Transform arm = value.GetBodyTargetTransform(scene.Bone("arm"));
        CHECK(Near(arm.translation.x, ragdoll_test_support::BoneSpacing));
        CHECK(Near(arm.translation.y, 0.0) && Near(arm.translation.z, 0.0));
        const Transform none = value.GetBodyTargetTransform(scene.Bone("nope"));
        CHECK(none.translation == Vec3d::Zero());
    });
}

// Below의 시작 이름은 뼈다: body 없는 뼈(tip) 아래 body(nail)에 넣는다. 단일 Apply는 body 이름이라
// tip은 NotFound다. 프로필 값이 잘못된 body는 Warning 뒤 건너뛴다.
TEST(PhysicalAnimation_BelowBodylessBone) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    {
        auto borrowed = rig.assets.Write();
        REQUIRE(borrowed);
        SkeletalMesh* skeletal = skinned_mesh_component_tests_file::Get(borrowed.Value());
        REQUIRE(skeletal != nullptr);
        const Vec3d offset(ragdoll_test_support::BoneSpacing, 0.0, 0.0);
        REQUIRE(rig.assets.AddBone(*skeletal, "tip", 2, offset));
        REQUIRE(rig.assets.AddBone(*skeletal, "nail", 3, offset));
    }

    auto physics = rig.MakeMutablePhysics();
    REQUIRE(physics);
    auto added = physics->bodies.TryEmplaceBack(rig.fixture.allocator);
    REQUIRE(added);
    PhysicsAssetBodyShared& nail = *added.Value();
    nail.boneName = rig.assets.Intern("nail");
    nail.physicsType = BodyPhysicsType::Kinematic;
    REQUIRE(nail.elements.TryPushBack(BodyShapeElement::Sphere(ragdoll_test_support::BodyRadius)));
    REQUIRE(physics->bodyIndices.Insert(nail.boneName,
                                        static_cast<int32>(ragdoll_test_support::TestBodies)));
    PhysicalAnimationProfile walk;
    walk.profileName = rig.assets.Intern("Walk");
    walk.data = Strength(ProfileOrientation);
    walk.data.positionStrength = -1.0f;
    REQUIRE(nail.physicalAnimationProfiles.TryPushBack(walk));
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent&) noexcept {},
                                        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    const ObjectHandle animation = AddAnimation(rig, mesh);
    REQUIRE(!animation.IsNull());
    const Name tip = rig.assets.Intern("tip");
    CHECK(rig.fixture.world->With<PhysicalAnimationComponent>(
        animation, [&](PhysicalAnimationComponent& value) noexcept {
            CHECK(ErrorOf(value.ApplyPhysicalAnimationSettings(tip, Strength(Orientation))) ==
                  ErrorCode::NotFound);
            // 프로필 값(음수 위치 강도)이 잘못돼 nail을 건너뛰므로 무동작 성공이다.
            CHECK(value.ApplyPhysicalAnimationProfileBelow(tip, walk.profileName));
            CHECK(value.Drives().IsEmpty());
            CHECK(value.ApplyPhysicalAnimationSettingsBelow(tip, Strength(Orientation)));
            REQUIRE(value.Drives().Size() == 1u);
            CHECK(value.Drives()[0].bodyName == rig.assets.Intern("nail"));
        }));
}

// 사본은 있어도 물리 상태가 없으면(충돌 끔) Below는 미루고 단일 Apply는 바로 넣는다. 물리 상태가
// 생기면 다음 Tick이 미룬 부름을 넣는다.
TEST(PhysicalAnimation_DefersBelowWithoutPhysicsState) {
    Animated scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.With(scene.mesh, [](SkeletalMeshComponent& component) noexcept {
        return component.SetCollisionEnabled(CollisionEnabled::NoCollision).IsOk() &&
               !component.HasSystemState(SystemStateKind::Physics);
    }));
    const Name arm = scene.Bone("arm");
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(value.ApplyPhysicalAnimationSettingsBelow(arm, Strength(Orientation), false));
        CHECK(value.PendingApplyCount() == 1u);
        CHECK(value.ApplyPhysicalAnimationSettings(arm, Strength(Orientation)));
        CHECK(value.PendingApplyCount() == 1u);
        REQUIRE(value.Drives().Size() == 1u);
    });
    scene.rig.Frames(1);
    scene.Inspect([](PhysicalAnimationComponent& value) noexcept {
        CHECK(value.PendingApplyCount() == 1u);
        CHECK(value.Drives().Size() == 1u);
    });
    REQUIRE(scene.rig.With(scene.mesh, [](SkeletalMeshComponent& component) noexcept {
        return component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
               component.HasSystemState(SystemStateKind::Physics);
    }));
    scene.rig.Frames(1);
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(value.PendingApplyCount() == 0u);
        REQUIRE(value.Drives().Size() == 2u);
        CHECK(value.Drives()[1].bodyName == scene.Bone("hand"));
    });
}

// 지연 spawn: OnAwake 전에 메시를 이으면 OnAwake가 연결한다(Tick 선행 — 거꾸로 건 선행은 순환).
TEST(PhysicalAnimation_ConnectsOnAwake) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActorDeferred<EmptyActor>();
    REQUIRE(actor);
    auto mesh = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    auto animation = world.AddComponent<PhysicalAnimationComponent>(actor.Value());
    REQUIRE(mesh && animation);
    const Name arm = rig.assets.Intern("arm");
    CHECK(world.With<PhysicalAnimationComponent>(
        animation.Value(), [&](PhysicalAnimationComponent& value) noexcept {
            REQUIRE(value.SetSkeletalMeshComponent(mesh.Value()));
            CHECK(value.ApplyPhysicalAnimationSettings(arm, Strength(Orientation)));
            CHECK(value.PendingApplyCount() == 1u);
        }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(ErrorOf(world.AddTickPrerequisite(
              TickPoint{mesh.Value()}, TickPoint{animation.Value()})) == ErrorCode::CycleDetected);
    REQUIRE(rig.ApplyMesh(mesh.Value(), rig.MakePhysics()));
    rig.Frames(1);
    CHECK(world.With<PhysicalAnimationComponent>(animation.Value(),
                                                 [&](PhysicalAnimationComponent& value) noexcept {
                                                     CHECK(value.PendingApplyCount() == 0u);
                                                     REQUIRE(value.Drives().Size() == 1u);
                                                     CHECK(value.Drives()[0].bodyName == arm);
                                                 }));
}

// constraint desc(36.11절): child = body, parent = anchor, 두 frame 단위, 모든 축 Free, 충돌 끔
// 없음, drive는 MotorDrives, 끊김 없음.
TEST(PhysicalAnimation_DriveConstraintDesc) {
    const PhysicsBodyHandle body{1, 1};
    const PhysicsBodyHandle anchor{2, 1};
    const PhysicsConstraintDesc desc = PhysicalAnimationComponent::DriveConstraintDesc(
        body, anchor, Strength(Orientation, false), Multiplier);
    CHECK(desc.child == body && desc.parent == anchor);
    CHECK(desc.childFrame.translation == Vec3d::Zero() &&
          desc.parentFrame.translation == Vec3d::Zero());
    CHECK(desc.childFrame.scale == Vec3d::One() && desc.parentFrame.scale == Vec3d::One());
    CHECK(desc.limits.linearX == ConstraintMotion::Free &&
          desc.limits.linearY == ConstraintMotion::Free &&
          desc.limits.linearZ == ConstraintMotion::Free);
    CHECK(desc.limits.swing1 == ConstraintMotion::Free &&
          desc.limits.swing2 == ConstraintMotion::Free &&
          desc.limits.twist == ConstraintMotion::Free);
    CHECK(!desc.disableCollision && desc.onBroken == nullptr);
    const ConstraintDrives expected =
        PhysicalAnimationComponent::MotorDrives(Strength(Orientation, false), Multiplier);
    CHECK(Near(desc.drives.slerp.stiffness, expected.slerp.stiffness));
    CHECK(Near(desc.drives.linearX.stiffness, expected.linearX.stiffness));
    CHECK(!desc.drives.solverValues);
}

// instance 생성: 다음 Tick에 anchor·constraint를 만든다. 월드 목표 = 애니메이션 pose × 컴포넌트
// 월드, local 목표 = local pose × 부모 body 월드(부모 body가 없으면 단위). 메시에 뼈가 없는 body는
// 만들지 않는다. Tick은 anchor를 따라 옮기고, 순간이동은 표지 뒤 다음 Tick에 옮긴다. 물리 상태
// 재생성은 instance를 놓고 다시 만든다. 해제는 anchor를 지운다.
TEST(PhysicalAnimation_InstancesAndTargets) {
    Floating scene;
    REQUIRE(scene.ready);
    // 시뮬레이션하는 arm body도 함께 옮기도록 순간이동한다.
    scene.Move(MoveHeight, TeleportMode::TeleportPhysics);
    scene.rig.Frames(WarmFrames);
    const double spacing = ragdoll_test_support::BoneSpacing;
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(
            value.ApplyPhysicalAnimationSettings(scene.Bone("arm"), Strength(Orientation, false)));
        CHECK(value.ApplyPhysicalAnimationSettings(scene.Bone("root"), Strength(Orientation)));
        CHECK(value.ApplyPhysicalAnimationSettings(scene.Bone("hand"), Strength(Orientation)));
        CHECK(value.ApplyPhysicalAnimationSettings(scene.Bone("missing"), Strength(Orientation)));
        CHECK(value.AnchorBody(0).IsNull() && value.NeedsPhysicsUpdate());
    });
    scene.rig.Frames(1);
    PhysicsBodyHandle oldAnchor;
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(!value.NeedsPhysicsUpdate());
        for (usize index = 0; index < 3u; ++index) {
            CHECK(!value.AnchorBody(index).IsNull() && !value.DriveConstraint(index).IsNull());
        }

        CHECK(value.AnchorBody(3).IsNull() && value.DriveConstraint(3).IsNull());
        oldAnchor = value.AnchorBody(0);
        CHECK(NearVec(value.GetBodyTargetTransform(scene.Bone("arm")).translation, spacing,
                      MoveHeight));
    });
    // arm 월드 목표, root local(부모 body 없음 — 단위), hand local × arm body 월드.
    CHECK(NearVec(scene.AnchorLocation(0), spacing, MoveHeight));
    CHECK(NearVec(scene.AnchorLocation(1), 0.0, 0.0));
    CHECK(NearVec(scene.AnchorLocation(2), spacing * 2.0, MoveHeight));

    // Tick은 kinematic 목표로 옮긴다.
    scene.Move(Step, TeleportMode::None);
    scene.Inspect(
        [](PhysicalAnimationComponent& value) noexcept { CHECK(!value.TeleportPending()); });
    scene.rig.Frames(1);
    CHECK(NearVec(scene.AnchorLocation(0), spacing, MoveHeight + Step));

    // kinematic 이동은 스텝이 속도를 준다.
    CHECK(scene.AnchorVelocity(0).z > MovingSpeed);

    // 순간이동은 PA Tick 뒤라도 통지 안에서 바로 옮긴다(속도 0, 표지 없음).
    scene.Move(Step, TeleportMode::TeleportPhysics);
    scene.Inspect(
        [](PhysicalAnimationComponent& value) noexcept { CHECK(!value.TeleportPending()); });
    CHECK(NearVec(scene.AnchorLocation(0), spacing, MoveHeight + Step * 2.0));
    CHECK(Near(scene.AnchorVelocity(0).z, 0.0));
    scene.rig.Frames(1);
    CHECK(NearVec(scene.AnchorLocation(0), spacing, MoveHeight + Step * 2.0));

    // 물리 상태 재생성: 파괴 통지가 instance를 놓고(옛 anchor 지움) 다음 Tick에 다시 만든다.
    REQUIRE(scene.rig.With(scene.mesh, [](SkeletalMeshComponent& component) noexcept {
        return component.RecreateSystemStateNow(SystemStateKind::Physics).IsOk();
    }));
    CHECK(!scene.rig.Scene().ReadKinematics(oldAnchor));
    scene.Inspect([](PhysicalAnimationComponent& value) noexcept {
        CHECK(value.AnchorBody(0).IsNull() && value.NeedsPhysicsUpdate());
    });
    scene.rig.Frames(1);
    PhysicsBodyHandle anchor;
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        anchor = value.AnchorBody(0);
        CHECK(!anchor.IsNull() && !value.DriveConstraint(0).IsNull());
    });
    CHECK(NearVec(scene.AnchorLocation(0), spacing, MoveHeight + Step * 2.0));

    // 해제가 anchor를 지운다.
    REQUIRE(scene.rig.fixture.world->DestroyComponent(scene.animation));
    scene.rig.Frames(1);
    CHECK(!scene.rig.Scene().ReadKinematics(anchor));
}

// Jolt 끌림: 중력 아래 arm은 drive가 없으면 떨어지고, 강한 월드 drive가 있으면 애니메이션 자리(z
// 0)에 머문다.
TEST(PhysicalAnimation_PullsBodyToAnimation) {
    const double free = SwingArm(false);
    const double held = SwingArm(true);
    CHECK(free < -SwungDistance);
    CHECK(math::Abs(held) < HeldTolerance);
}

// 곱 순서: 컴포넌트를 yaw 90° 돌리면 월드 목표는 pose × 컴포넌트 월드(arm x 10 → y 10)이고, local
// 목표는 local pose × 돌아간 부모 body 월드(hand → y 20)다.
TEST(PhysicalAnimation_RotatedTargets) {
    Floating scene;
    REQUIRE(scene.ready);
    scene.Turn(QuarterTurn);
    scene.rig.Frames(WarmFrames);
    const double spacing = ragdoll_test_support::BoneSpacing;
    scene.Inspect([&](PhysicalAnimationComponent& value) noexcept {
        CHECK(
            value.ApplyPhysicalAnimationSettings(scene.Bone("arm"), Strength(Orientation, false)));
        CHECK(value.ApplyPhysicalAnimationSettings(scene.Bone("hand"), Strength(Orientation)));
    });
    scene.rig.Frames(1);
    const Vec3d arm = scene.AnchorLocation(0);
    CHECK(Near(arm.x, 0.0) && Near(arm.y, spacing) && Near(arm.z, 0.0));
    const Vec3d hand = scene.AnchorLocation(1);
    CHECK(Near(hand.x, 0.0) && Near(hand.y, spacing * 2.0) && Near(hand.z, 0.0));
}

#if ROCKS_WITH_EDITOR_DATA
// 편집한 배율은 다음 편집 효과에서 있는 constraint에 간다. 0이면 arm이 떨어지고, undo하면 머문다.
TEST(PhysicalAnimation_EditedStrengthScalesTheDrives) {
    using component_edit_test_support::ComponentEditTarget;
    using component_edit_test_support::EditRecorder;
    const auto release = [](Ragdoll& rig, ObjectHandle animation, bool undo) noexcept {
        World& world = *rig.fixture.world;
        ComponentEditTarget target{&world, &rig.fixture.types, &rig.fixture.allocator, animation,
                                   GeneratedType<PhysicalAnimationComponent>::Id()};
        EditRecorder recorder(target);
        REQUIRE(target.Edit("strengthMultiplier", -2.0f));
        CHECK(target.Of<PhysicalAnimationComponent>(
            [](const PhysicalAnimationComponent& value) noexcept {
                return value.StrengthMultiplier() == 0.0f;
            }));
        world.FlushDeferredEditEffects();
        if (undo) {
            REQUIRE(recorder.ready && recorder.Undo());
            world.FlushDeferredEditEffects();
        }
    };
    const double fallen = SwingArm(true, [&](Ragdoll& rig, ObjectHandle animation) noexcept {
        release(rig, animation, false);
    });
    const double held = SwingArm(true, [&](Ragdoll& rig, ObjectHandle animation) noexcept {
        release(rig, animation, true);
    });
    CHECK(fallen < -SwungDistance);
    CHECK(math::Abs(held) < HeldTolerance);
}
#endif

} // namespace rocks::test::physical_animation_tests_file
