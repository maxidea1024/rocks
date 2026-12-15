// PhysicsHandleComponent 시험이다(Docs/Design/EngineRuntime 36.10절, CM14b2): UE 기본값, 목표로
// 끌기(보간 켬·끔), 잡은 지점 offset, 회전 잡기, 놓기·다시 잡기, body 없는 컴포넌트, 잡은 body
// 재생성, 컴포넌트 해제, setter 검사. World·컴포넌트 공개 API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Collision/CollisionTypes.h>
#include <Core/Math/Quaternion.h>
#include <Platform/PlatformMath.h>
#include <World/Physics/PhysicsHandleComponent.generated.h>
#include <World/Physics/PhysicsHandleComponent.h>

using namespace rocks;
namespace physics_handle_component_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 20.0;     // cm
constexpr double HangHeight = 500.0; // cm
constexpr double LiftHeight = 100.0; // cm(끌어 올리는 거리)
constexpr int HoldSteps = 30;
// 목표에 닿을 만큼 도는 step 수(보간 50/s·drive 750 — 1.5초)다.
constexpr int PullSteps = 90;
// 목표에 닿은 위치 허용 오차(cm — 중력 처짐 g / 750 ≈ 1.3 cm 포함)다.
constexpr double PullTolerance = 3.0;
// 흔들리며 매달린 잡은 점의 허용 오차(cm — 처짐 1.3 cm에 흔들림 하중이 더해진다)다.
constexpr double SwingTolerance = 5.0;
// 묶지 않은 body가 HoldSteps 동안 떨어진 거리의 하한(cm — ½·g·t² ≈ 122)이다.
constexpr double FreeFallMin = 50.0;
// 움직이지 않았다고 보는 거리(cm)다.
constexpr double StillTolerance = 1.0;
// 목표 yaw(도)와 회전 허용 오차(도)다.
constexpr double TargetYawDegrees = 90.0;
// 미리 돌려 둔 상자 yaw(도)다 — 잡은 body 공간 역회전을 시험한다.
constexpr double PreYawDegrees = 30.0;
// 느린 보간 속도(1/s)와 그 보간으로 30 step 뒤 남은 거리 하한(cm — 끝점은 약 40%만 갔다)이다.
constexpr double SlowInterpolationSpeed = 1.0;
constexpr double SlowLagMin = 30.0;
// drive가 약하면 처지는 거리를 보는 stiffness(처짐 g / 10 ≈ 98 cm)다.
constexpr double WeakStiffness = 10.0;
constexpr double RotationTolerance = 3.0;
// 장면이 거부하는 너무 큰 drive 값이다(장면 상한 1e30 위 — PhysicsModule 8.2절).
constexpr double TooLargeDriveValue = 1.0e31;

bool StartWorld(BodyWorldFixture& fixture) noexcept {
    return fixture.registered && fixture.world && fixture.world->Initialize() &&
           fixture.world->BeginPlay();
}

ObjectHandle SpawnBox(BodyWorldFixture& fixture, const Vec3d& at, bool simulate = true,
                      const Quatd& rotation = Quatd::Identity()) noexcept {
    return fixture.SpawnShape<BoxComponent>([&](BoxComponent& value) noexcept {
        (void)value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        (void)value.SetRelativeLocation(at);
        (void)value.SetRelativeRotation(rotation);
        if (simulate) {
            value.SetSimulatePhysics(true);
        } else {
            value.SetMobility(ComponentMobility::Static);
        }
    });
}

template <class Configure>
ObjectHandle SpawnHandle(BodyWorldFixture& fixture, Configure&& configure) noexcept {
    return fixture.SpawnShape<PhysicsHandleComponent>(
        [&](PhysicsHandleComponent& value) noexcept { configure(value); });
}

ObjectHandle SpawnHandle(BodyWorldFixture& fixture) noexcept {
    return SpawnHandle(fixture, [](PhysicsHandleComponent&) noexcept {});
}

template <class Call>
bool WithHandle(World& world, ObjectHandle handle, Call&& call) noexcept {
    return Apply<PhysicsHandleComponent>(world, handle, static_cast<Call&&>(call));
}

Vec3d LocationOf(BodyWorldFixture& fixture, ObjectHandle component) noexcept {
    return fixture.ComponentPose(component).translation;
}

double DegreesBetween(const Quatd& a, const Quatd& b) noexcept {
    return math::RadiansToDegrees(AngularDistance(a, b));
}

Quatd Yaw(double degrees) noexcept {
    return Rotator<double>(0.0, degrees, 0.0).ToQuaternion();
}

// 잠든 채 놓아도 떨어지는지 보도록 상자를 재운다(놓기가 깨워야 한다 — 잠듦 시간에 기대지 않는다).
void PutBoxToSleep(World& world, ObjectHandle box) noexcept {
    CHECK(world.With<PrimitiveComponent>(box, [](PrimitiveComponent& value) noexcept {
        value.PutRigidBodyToSleep();
        CHECK(!value.RigidBodyIsAwake());
    }));
}

ObjectHandle Grabbed(World& world, ObjectHandle handle) noexcept {
    ObjectHandle grabbed;
    (void)WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
        grabbed = value.GetGrabbedComponent();
    });
    return grabbed;
}

} // namespace

// 36.10절: UE 기본값(750·200·1500·500·50, soft 둘·보간 참), 잡은 것 없음.
TEST(PhysicsHandle_Defaults) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    const ObjectHandle handle = SpawnHandle(fixture);
    REQUIRE(!handle.IsNull());
    CHECK(WithHandle(*fixture.world, handle, [](PhysicsHandleComponent& value) noexcept {
        CHECK(value.LinearStiffness() == 750.0 && value.LinearDamping() == 200.0);
        CHECK(value.AngularStiffness() == 1500.0 && value.AngularDamping() == 500.0);
        CHECK(value.InterpolationSpeed() == 50.0);
        CHECK(value.SoftLinearConstraint() && value.SoftAngularConstraint());
        CHECK(value.InterpolatesTarget());
        CHECK(value.GetGrabbedComponent().IsNull());
    }));
}

// 36.10절: 중심을 잡고 목표를 올리면 상자가 목표로 끌려가 머문다. 보간이 느리면 끝점이 늦게 따라가
// 같은 시간에 덜 올라간다(보간 끔과 비교).
TEST(PhysicsHandle_PullsToTarget) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle boxes[2];
    for (uint32 index = 0; index < 2; ++index) {
        const Vec3d at(static_cast<double>(index) * SideOffset, 0.0, HangHeight);
        boxes[index] = SpawnBox(fixture, at);
        REQUIRE(!boxes[index].IsNull());
        const bool slow = index == 0;
        const ObjectHandle handle =
            SpawnHandle(fixture, [&](PhysicsHandleComponent& value) noexcept {
                value.SetInterpolateTarget(slow);
                CHECK(value.SetInterpolationSpeed(SlowInterpolationSpeed));
            });
        REQUIRE(!handle.IsNull());
        CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
            CHECK(value.GrabComponentAtLocation(boxes[index], Name(), at));
            CHECK(value.GetGrabbedComponent() == boxes[index]);
            CHECK(value.SetTargetLocation(at + Vec3d(0.0, 0.0, LiftHeight)));
            Vec3d location;
            Rotator<double> rotation;
            value.GetTargetLocationAndRotation(location, rotation);
            CHECK((location - (at + Vec3d(0.0, 0.0, LiftHeight))).Length() < 1e-9);
        }));
    }

    fixture.Step(HoldSteps);
    const double slowRise = LocationOf(fixture, boxes[0]).z - HangHeight;
    const double directRise = LocationOf(fixture, boxes[1]).z - HangHeight;
    CHECK(slowRise > 0.0);
    CHECK(slowRise < directRise - SlowLagMin);
    fixture.Step(PullSteps);
    const Vec3d target(SideOffset, 0.0, HangHeight + LiftHeight);
    CHECK((LocationOf(fixture, boxes[1]) - target).Length() < PullTolerance);
}

// 36.10절: 돌려 둔 상자의 면 중심을 잡으면 그 점(잡은 body 공간)이 목표로 끌리고(회전 자유) 상자는
// 그 점에 매달린다.
TEST(PhysicsHandle_GrabOffsetHangs) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const Quatd turned = Yaw(TargetYawDegrees);
    const ObjectHandle box = SpawnBox(fixture, at, true, turned);
    const ObjectHandle handle = SpawnHandle(fixture);
    REQUIRE(!box.IsNull() && !handle.IsNull());
    const Vec3d grip = at + Vec3d(BoxHalf, 0.0, 0.0);
    const Vec3d target = grip + Vec3d(0.0, 0.0, LiftHeight);
    // 잡은 점의 상자 공간 위치다(yaw 90° 상자라 월드 +X는 상자 −Y).
    const Vec3d localGrip = turned.UnrotateVector(grip - at);
    CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
        CHECK(value.GrabComponentAtLocation(box, Name(), grip));
        CHECK(value.SetTargetLocation(target));
    }));
    fixture.Step(PullSteps * 2);
    const Transform pose = fixture.ComponentPose(box);
    const Vec3d gripNow = pose.translation + pose.rotation.RotateVector(localGrip);
    CHECK((gripNow - target).Length() < SwingTolerance);
    CHECK(pose.translation.z < target.z);
}

// 36.10절: 회전 잡기면 잡은 회전 기준으로 목표 회전을 따른다 — yaw 30° 상자를 회전 0으로 잡고 목표
// yaw 90°면 120°가 된다. 위치만 잡으면 회전은 그대로다. softAngularConstraint 거짓(회전 Locked)도
// 목표 회전을 따른다.
TEST(PhysicsHandle_RotationGrab) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    constexpr uint32 Count = 3;
    const Quatd starts[Count] = {Yaw(PreYawDegrees), Quatd::Identity(), Quatd::Identity()};
    ObjectHandle boxes[Count];
    for (uint32 index = 0; index < Count; ++index) {
        const Vec3d at(static_cast<double>(index) * SideOffset, 0.0, HangHeight);
        boxes[index] = SpawnBox(fixture, at, true, starts[index]);
        const ObjectHandle handle =
            SpawnHandle(fixture, [&](PhysicsHandleComponent& value) noexcept {
                CHECK(value.SetSoftAngularConstraint(index != 2));
            });
        REQUIRE(!boxes[index].IsNull() && !handle.IsNull());
        CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
            const bool grabbed =
                index == 1 ? value.GrabComponentAtLocation(boxes[index], Name(), at)
                           : value.GrabComponentAtLocationWithRotation(boxes[index], Name(), at,
                                                                       Rotator<double>());
            CHECK(grabbed);
            CHECK(value.SetTargetRotation(Rotator<double>(0.0, TargetYawDegrees, 0.0)));
        }));
    }

    fixture.Step(PullSteps);
    CHECK(DegreesBetween(fixture.ComponentPose(boxes[0]).rotation,
                         Yaw(TargetYawDegrees + PreYawDegrees)) < RotationTolerance);
    CHECK(DegreesBetween(fixture.ComponentPose(boxes[1]).rotation, Quatd::Identity()) <
          RotationTolerance);
    CHECK(DegreesBetween(fixture.ComponentPose(boxes[2]).rotation, Yaw(TargetYawDegrees)) <
          RotationTolerance);
}

// 36.10절: 놓으면 (깨워서) 떨어지고, 잡은 채 다른 것을 잡으면 앞의 것을 놓는다.
TEST(PhysicsHandle_ReleaseAndRegrab) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d first(0.0, 0.0, HangHeight);
    const Vec3d second(SideOffset, 0.0, HangHeight);
    const ObjectHandle a = SpawnBox(fixture, first);
    const ObjectHandle b = SpawnBox(fixture, second);
    const ObjectHandle handle = SpawnHandle(fixture);
    REQUIRE(!a.IsNull() && !b.IsNull() && !handle.IsNull());
    CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
        CHECK(value.GrabComponentAtLocation(a, Name(), first));
    }));
    fixture.Step(HoldSteps);
    CHECK((LocationOf(fixture, a) - first).Length() < PullTolerance);
    PutBoxToSleep(world, a);
    // b는 그 동안 떨어졌다 — 지금 자리에서 잡는다.
    const Vec3d caught = LocationOf(fixture, b);
    CHECK(caught.z < HangHeight - FreeFallMin);
    CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
        CHECK(value.GrabComponentAtLocation(b, Name(), caught));
        CHECK(value.GetGrabbedComponent() == b);
    }));
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, a).z < HangHeight - FreeFallMin);
    CHECK((LocationOf(fixture, b) - caught).Length() < PullTolerance);
    PutBoxToSleep(world, b);
    CHECK(WithHandle(world, handle, [](PhysicsHandleComponent& value) noexcept {
        value.ReleaseComponent();
        CHECK(value.GetGrabbedComponent().IsNull());
        value.ReleaseComponent(); // 잡은 것이 없으면 아무것도 하지 않는다.
    }));
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, b).z < caught.z - FreeFallMin);
}

// 36.10절: body가 없는 컴포넌트(충돌 끔)·null은 잡지 않는다. 정적 상자는 잡지만 끌리지 않는다.
TEST(PhysicsHandle_NoBodyAndStatic) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle ghost = SpawnBox(fixture, at);
    const ObjectHandle wall = SpawnBox(fixture, at + Vec3d(SideOffset, 0.0, 0.0), false);
    const ObjectHandle handle = SpawnHandle(fixture);
    REQUIRE(!ghost.IsNull() && !wall.IsNull() && !handle.IsNull());
    CHECK(world.With<PrimitiveComponent>(ghost, [](PrimitiveComponent& value) noexcept {
        return value.SetCollisionEnabled(CollisionEnabled::NoCollision);
    }));
    fixture.Step(1);
    CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
        CHECK(!value.GrabComponentAtLocation(ghost, Name(), at));
        CHECK(!value.GrabComponentAtLocation(ObjectHandle{}, Name(), at));
        CHECK(value.GetGrabbedComponent().IsNull());
        // 정적 body도 잡지만(UE와 같다) 끌리지 않는다.
        CHECK(value.GrabComponentAtLocation(wall, Name(), at + Vec3d(SideOffset, 0.0, 0.0)));
        CHECK(value.GetGrabbedComponent() == wall);
        CHECK(value.SetTargetLocation(at + Vec3d(SideOffset, 0.0, LiftHeight)));
    }));
    fixture.Step(HoldSteps);
    CHECK((LocationOf(fixture, wall) - (at + Vec3d(SideOffset, 0.0, 0.0))).Length() <
          StillTolerance);
}

// 36.10절 차이 2항: 잡은 body가 다시 만들어지면 다음 Tick에 놓는다(떨어진다).
TEST(PhysicsHandle_BodyRecreationReleases) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    const ObjectHandle handle = SpawnHandle(fixture);
    REQUIRE(!box.IsNull() && !handle.IsNull());
    CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
        CHECK(value.GrabComponentAtLocation(box, Name(), at));
    }));
    fixture.Step(1);
    CHECK(Grabbed(world, handle) == box);
    CHECK(world.With<PrimitiveComponent>(box, [](PrimitiveComponent& value) noexcept {
        return value.RecreateSystemStateNow(SystemStateKind::Physics);
    }));
    fixture.Step(1);
    CHECK(Grabbed(world, handle).IsNull());
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, box).z < HangHeight - FreeFallMin);
}

// 36.10절: handle 컴포넌트가 해제되면(Actor 파괴) 놓는다.
TEST(PhysicsHandle_UnregisterReleases) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    const ObjectHandle handle = SpawnHandle(fixture);
    REQUIRE(!box.IsNull() && !handle.IsNull());
    CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
        CHECK(value.GrabComponentAtLocation(box, Name(), at));
    }));
    fixture.Step(HoldSteps);
    CHECK((LocationOf(fixture, box) - at).Length() < PullTolerance);
    auto owner =
        world.With<Component>(handle, [](Component& value) noexcept { return value.GetOwner(); });
    REQUIRE(owner);
    PutBoxToSleep(world, box);
    CHECK(world.DestroyActor(owner.Value()));
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, box).z < HangHeight - FreeFallMin);
}

// 36.10절: setter는 음수·비유한을 거부하고 값을 그대로 둔다. 잡고 있을 때 장면이 거부한 값도
// 그대로다.
TEST(PhysicsHandle_SetterChecks) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    const ObjectHandle handle = SpawnHandle(fixture);
    REQUIRE(!box.IsNull() && !handle.IsNull());
    CHECK(WithHandle(world, handle, [&](PhysicsHandleComponent& value) noexcept {
        const float nan = platform::PlatformMath::QuietNaN<float>();
        CHECK(!value.SetLinearStiffness(-1.0));
        CHECK(!value.SetLinearDamping(nan));
        CHECK(!value.SetAngularStiffness(-0.5));
        CHECK(!value.SetAngularDamping(nan));
        CHECK(!value.SetInterpolationSpeed(-1.0));
        CHECK(!value.SetTargetLocation(Vec3d(nan, 0.0, 0.0)));
        CHECK(!value.SetTargetRotation(Rotator<double>(nan, 0.0, 0.0)));
        CHECK(!value.SetTargetLocationAndRotation(Vec3d(), Rotator<double>(0.0, nan, 0.0)));
        CHECK(value.LinearStiffness() == 750.0 && value.InterpolationSpeed() == 50.0);
        CHECK(value.SetLinearStiffness(WeakStiffness) && value.LinearStiffness() == WeakStiffness);
        CHECK(value.GrabComponentAtLocation(box, Name(), at));
        CHECK(value.SetAngularDamping(300.0) && value.AngularDamping() == 300.0);
        CHECK(!value.SetLinearStiffness(TooLargeDriveValue));
        CHECK(value.LinearStiffness() == WeakStiffness);
        CHECK(value.SetSoftLinearConstraint(false));
        CHECK(!value.SoftLinearConstraint());
    }));
    // 약한 drive(처짐 약 98 cm) 대신 Locked로 바꿨으니 잡은 자리에 머문다.
    fixture.Step(HoldSteps);
    CHECK((LocationOf(fixture, box) - at).Length() < PullTolerance);
}

} // namespace physics_handle_component_tests_file
