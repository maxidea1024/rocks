// 뼈 이름으로 skeletal body를 고르는 물리 보조 컴포넌트 시험이다(Docs/Design/EngineRuntime 36.7·
// 36.10절 CM14d): PhysicsHandleComponent 뼈 잡기(끌림·root 그대로·None 루트·없는 뼈·놓으면 떨어짐),
// PhysicsConstraintComponent 대상 뼈(자식·부모 뼈로 묶으면 머묾·뼈 이름 읽기·물리 상태 재생성 뒤
// 다시 묶음·없는 뼈는 묶지 않음).
#include "RagdollTestSupport.h"

#include <Collision/ConstraintLimits.h>
#include <Collision/ConstraintMotion.h>
#include <World/Physics/PhysicsConstraintComponent.generated.h>
#include <World/Physics/PhysicsConstraintComponent.h>
#include <World/Physics/PhysicsHandleComponent.generated.h>
#include <World/Physics/PhysicsHandleComponent.h>

namespace rocks::test::physics_bone_target_tests_file {

using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;

namespace {

constexpr double LiftHeight = 20.0; // cm(handle이 arm을 끌어 올리는 거리)
constexpr int PullFrames = 90;
constexpr double PullTolerance = 3.0; // cm
constexpr int FallFrames = 30;
constexpr double FallDistance = 50.0; // cm(0.5초 자유 낙하 약 120 cm의 하한)
constexpr double HeldTolerance = 1.0; // cm

// 중력 아래 arm(Simulated, physics asset constraint 없음 — 놓아 두면 떨어진다) 래그돌이다.
struct Scene {
    Scene() noexcept {
        if (!rig.ready) {
            return;
        }

        mesh = rig.Spawn([](SkeletalMeshComponent&) noexcept {},
                         rig.MakePhysics(BodyCollisionResponse::Enabled, false));
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            owner = component.GetOwner();
            arm = component.GetBodyHandle(Bone("arm"));
            root = component.GetBodyHandle(Name());
        });
        ready = !mesh.IsNull() && !owner.IsNull() && !arm.IsNull() && !root.IsNull();
    }

    template <class T>
    ObjectHandle Add() noexcept {
        auto added = rig.fixture.world->AddComponent<T>(owner);
        CHECK(added);
        return added ? added.Value() : ObjectHandle{};
    }

    template <class T, class Fn>
    void Use(ObjectHandle component, Fn&& fn) noexcept {
        CHECK(rig.fixture.world->With<T>(component, [&](T& value) noexcept { fn(value); }));
    }

    Name Bone(const char* name) noexcept {
        return rig.assets.Intern(name);
    }

    Vec3d Location(PhysicsBodyHandle body) noexcept {
        return rig.Read(body).location;
    }

    Ragdoll rig;
    ObjectHandle mesh;
    ObjectHandle owner;
    PhysicsBodyHandle arm;
    PhysicsBodyHandle root;
    bool ready = false;
};

} // namespace

// 36.10절: arm 뼈를 잡으면 arm body가 목표로 끌려가 머물고 root body는 그대로다. 놓으면 잡은 arm
// body를 깨워(재워 둔 것도) 떨어진다. 회전 잡기도 뼈를 받는다. None은 루트 body를 잡고, 없는
// 뼈·body 없는 뼈는 잡지 않는다.
TEST(PhysicsBoneTarget_HandleGrabsBone) {
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle handle = scene.Add<PhysicsHandleComponent>();
    REQUIRE(!handle.IsNull());
    const Vec3d armStart = scene.Location(scene.arm);
    const Vec3d rootStart = scene.Location(scene.root);
    const Vec3d target = armStart + Vec3d(0.0, 0.0, LiftHeight);
    scene.Use<PhysicsHandleComponent>(handle, [&](PhysicsHandleComponent& value) noexcept {
        value.SetInterpolateTarget(false);
        CHECK(value.GrabComponentAtLocation(scene.mesh, scene.Bone("arm"), armStart));
        CHECK(value.GetGrabbedComponent() == scene.mesh);
        CHECK(value.GrabbedBoneName() == scene.Bone("arm"));
        CHECK(value.SetTargetLocation(target));
    });
    scene.rig.Frames(PullFrames);
    CHECK((scene.Location(scene.arm) - target).Length() < PullTolerance);
    const Vec3d rootNow = scene.Location(scene.root);
    CHECK(Near(rootNow.x, rootStart.x) && Near(rootNow.y, rootStart.y) &&
          Near(rootNow.z, rootStart.z));

    // 재워 둔 arm도 놓으면 깨어난다(UE는 루트 body만 깨운다 — 36.10절 차이 4항).
    scene.rig.Scene().SetBodyAwake(scene.arm, false);
    CHECK(!scene.rig.Read(scene.arm).awake);
    scene.Use<PhysicsHandleComponent>(handle, [&](PhysicsHandleComponent& value) noexcept {
        value.ReleaseComponent();
        CHECK(value.GetGrabbedComponent().IsNull());
        CHECK(value.GrabbedBoneName().IsNone());
    });
    CHECK(scene.rig.Read(scene.arm).awake);
    scene.rig.Frames(FallFrames);
    CHECK(scene.Location(scene.arm).z < target.z - FallDistance);

    scene.Use<PhysicsHandleComponent>(handle, [&](PhysicsHandleComponent& value) noexcept {
        CHECK(value.GrabComponentAtLocationWithRotation(
            scene.mesh, scene.Bone("arm"), scene.Location(scene.arm), Rotator<double>()));
        CHECK(value.GrabbedBoneName() == scene.Bone("arm"));
        // 메시에 없는 뼈의 body(missing)·physics asset에 없는 이름은 body가 없다(앞의 것은 놓는다).
        CHECK(!value.GrabComponentAtLocation(scene.mesh, scene.Bone("missing"), rootStart));
        CHECK(!value.GrabComponentAtLocation(scene.mesh, scene.Bone("nope"), rootStart));
        CHECK(value.GetGrabbedComponent().IsNull());
        CHECK(value.GrabComponentAtLocation(scene.mesh, Name(), rootStart));
        CHECK(value.GetGrabbedComponent() == scene.mesh && value.GrabbedBoneName().IsNone());
        value.ReleaseComponent();
    });
}

// 36.7절: constraint 대상 뼈 arm을 월드에 묶으면 arm은 떨어지지 않는다(pivot은 arm 원점 — 지렛대
// 없이 무게만 받는다). GetConstrainedComponents는 해석한 대상과 뼈 이름이다. 메시 물리 상태를 다시
// 만들면 새 arm body에 다시 묶는다. 없는 뼈면 묶지 않고 arm이 떨어진다.
TEST(PhysicsBoneTarget_ConstraintBindsBone) {
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle constraint = scene.Add<PhysicsConstraintComponent>();
    REQUIRE(!constraint.IsNull());
    const Vec3d armStart = scene.Location(scene.arm);
    scene.Use<PhysicsConstraintComponent>(
        constraint, [&](PhysicsConstraintComponent& value) noexcept {
            (void)value.SetRelativeLocation(armStart);
            value.SetConstrainedComponents(scene.mesh, scene.Bone("arm"), {}, Name());
            CHECK(!value.ConstraintHandle().IsNull());
            ObjectHandle resolved[2];
            Name bones[2];
            value.GetConstrainedComponents(resolved[0], bones[0], resolved[1], bones[1]);
            CHECK(resolved[0] == scene.mesh && resolved[1].IsNull());
            CHECK(bones[0] == scene.Bone("arm") && bones[1].IsNone());
        });
    scene.rig.Frames(FallFrames);
    CHECK((scene.Location(scene.arm) - armStart).Length() < HeldTolerance);

    scene.rig.Inspect(scene.mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.RecreateSystemStateNow(SystemStateKind::Physics));
        scene.arm = component.GetBodyHandle(scene.Bone("arm"));
    });
    REQUIRE(!scene.arm.IsNull());
    scene.Use<PhysicsConstraintComponent>(constraint,
                                          [&](PhysicsConstraintComponent& value) noexcept {
                                              CHECK(!value.ConstraintHandle().IsNull());
                                          });
    scene.rig.Frames(FallFrames);
    CHECK((scene.Location(scene.arm) - armStart).Length() < HeldTolerance);

    // 없는 뼈: 대상 루트 body는 있지만 뼈 body가 없어 Warning 뒤 묶지 않는다.
    scene.Use<PhysicsConstraintComponent>(
        constraint, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstrainedComponents(scene.mesh, scene.Bone("nope"), {}, Name());
            CHECK(value.ConstraintHandle().IsNull());
            CHECK(value.ConstraintBone1() == scene.Bone("nope"));
        });
    scene.rig.Scene().SetBodyAwake(scene.arm, true);
    scene.rig.Frames(FallFrames);
    CHECK(scene.Location(scene.arm).z < armStart.z - FallDistance);
}

// 36.7절: 부모 쪽 뼈(constraintBone2)도 그 뼈 body를 고른다 — 자식을 월드로 두고 arm을 부모로
// 묶으면 arm이 떨어지지 않는다. SetConstraintBone2 뒤 InitComponentConstraint도 같은 뼈를 쓴다.
TEST(PhysicsBoneTarget_ConstraintParentBone) {
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle constraint = scene.Add<PhysicsConstraintComponent>();
    REQUIRE(!constraint.IsNull());
    const Vec3d armStart = scene.Location(scene.arm);
    scene.Use<PhysicsConstraintComponent>(
        constraint, [&](PhysicsConstraintComponent& value) noexcept {
            (void)value.SetRelativeLocation(armStart);
            value.SetConstrainedComponents({}, Name(), scene.mesh, scene.Bone("nope"));
            CHECK(value.ConstraintHandle().IsNull());
            value.SetConstraintBone2(scene.Bone("arm"));
            value.InitComponentConstraint();
            CHECK(!value.ConstraintHandle().IsNull());
            ObjectHandle resolved[2];
            Name bones[2];
            value.GetConstrainedComponents(resolved[0], bones[0], resolved[1], bones[1]);
            CHECK(resolved[0].IsNull() && resolved[1] == scene.mesh);
            CHECK(bones[0].IsNone() && bones[1] == scene.Bone("arm"));
        });
    scene.rig.Frames(FallFrames);
    CHECK((scene.Location(scene.arm) - armStart).Length() < HeldTolerance);
}

} // namespace rocks::test::physics_bone_target_tests_file
