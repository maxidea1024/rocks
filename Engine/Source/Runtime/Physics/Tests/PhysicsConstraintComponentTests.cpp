// PhysicsConstraintComponent 시험이다(Docs/Design/EngineRuntime 36.7절, CM14b1): 월드 고정,
// 진자(정적 body에 매단 body), 대상 해석(Actor root·소유 Actor·이름·SetConstrainedComponents
// 덮어쓰기), BreakConstraint, 대상 body 재생성 뒤 다시 묶기, 선형 축 풀기, constraint 컴포넌트
// 파괴, 늦게 생기는 body, 충돌 끔, 선형 한계 scale, 각 오프셋·각도 읽기, Spawn Transform 순서,
// frame·setter 검사, 끊김 문턱·constraintBroken·GetConstraintForce(CM14b3). World·컴포넌트 공개
// API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Collision/CollisionTypes.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Platform/PlatformMath.h>
#include <Collision/ConstraintBreakSettings.generated.h>
#include <Collision/ConstraintDrive.generated.h>
#include <Collision/ConstraintDrives.generated.h>
#include <Collision/ConstraintLimits.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Physics/PhysicsConstraintComponent.generated.h>
#include <World/Physics/PhysicsConstraintComponent.h>

using namespace rocks;
namespace physics_constraint_component_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 20.0;     // cm
constexpr double HangHeight = 500.0; // cm
constexpr double ArmLength = 100.0;  // cm(진자 팔)
constexpr int HoldSteps = 30;
// 고정한 body가 움직여도 되는 거리(cm — Jolt 위치 보정 여유)다.
constexpr double HoldTolerance = 1.0;
// 묶지 않은 body가 HoldSteps 동안 떨어진 거리의 하한(cm — ½·g·t² ≈ 122)이다.
constexpr double FreeFallMin = 50.0;
// 진자 팔 길이 허용 오차(cm)다.
constexpr double ArmTolerance = 2.0;
// 진자가 흔들려 내려간 높이의 하한(cm)이다.
constexpr double SwingDropMin = 10.0;
// 진자 anchor를 축 위로 올린 거리(cm)와 yaw(도)다 — 부모 frame 위치·회전 역변환을 시험한다.
constexpr double AnchorRise = 60.0;
constexpr double AnchorYawDegrees = 30.0;
// Limited 선형 한계(cm)와 constraint 컴포넌트 scale이다.
constexpr double LinearLimit = 10.0;
constexpr double ConstraintScale = 2.0;
// Limited 한계까지 내려간 위치 허용 오차(cm)다.
constexpr double LimitTolerance = 2.0;
// angularRotationOffset roll(도)과 각도 허용 오차(도)다.
constexpr double OffsetRollDegrees = 30.0;
constexpr double AngleTolerance = 2.0;
// 선형 위치 drive 값(가속도 방식 — 중력 처짐 g / (k × 1.5) ≈ 0.3 cm)과 목표 거리(cm)다.
constexpr double DriveStiffness = 2000.0;
constexpr double DriveDamping = 150.0;
constexpr double DriveRise = 50.0;
constexpr double DriveSide = 30.0;
// 목표에 닿은 위치 허용 오차(cm)다.
constexpr double DriveTolerance = 2.0;
// 각속도 drive: 목표(rev/s), damping, 재는 구간(step)과 그 동안 돈 각(도) 허용 오차다.
constexpr double SpinRevolutionsPerSecond = 0.5;
constexpr double SpinDamping = 200.0;
constexpr int SpinWindowSteps = 6;
constexpr double SpinTolerance = 2.5;
constexpr double DegreesPerRevolution = 360.0;
// 장면이 거부하는 너무 큰 drive 값이다(장면 상한 1e30 위 — PhysicsModule 8.2절).
constexpr double TooLargeDriveValue = 1.0e31;
// 매단 상자 무게에 곱한 끊김 문턱이다: 낮은 쪽은 무게로 끊기고 높은 쪽은 견딘다.
constexpr double WeakBreakFactor = 0.5;
constexpr double StrongBreakFactor = 3.0;
// 매단 상자 구속 힘의 무게 대비 허용 오차(비율)와 각 토크 상한(kg·cm²/s²)이다.
constexpr double ForceRelativeTolerance = 0.05;
constexpr double TorqueTolerance = 1.0;
constexpr double GravityAcceleration = 980.0; // cm/s²

bool StartWorld(BodyWorldFixture& fixture) noexcept {
    return fixture.registered && fixture.world && fixture.world->Initialize() &&
           fixture.world->BeginPlay();
}

ObjectHandle OwnerOf(World& world, ObjectHandle component) noexcept {
    auto owner = world.With<Component>(component,
                                       [](Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

// 상자 하나를 root로 둔 Actor다(Rocks는 첫 SceneComponent를 root로 자동 지정하지 않는다).
ObjectHandle SpawnBox(BodyWorldFixture& fixture, const Vec3d& at, bool simulate = true,
                      const Quatd& rotation = Quatd::Identity()) noexcept {
    const ObjectHandle box = fixture.SpawnShape<BoxComponent>([&](BoxComponent& value) noexcept {
        (void)value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        (void)value.SetRelativeLocation(at);
        (void)value.SetRelativeRotation(rotation);
        if (simulate) {
            value.SetSimulatePhysics(true);
        } else {
            value.SetMobility(ComponentMobility::Static);
        }
    });
    World& world = *fixture.world;
    if (box.IsNull() || !world.With<Actor>(OwnerOf(world, box), [&](Actor& actor) noexcept {
            return actor.SetRootComponent(box);
        })) {
        return {};
    }

    return box;
}

// at에 둔 constraint 컴포넌트 Actor다. configure는 등록(OnAwake의 묶기) 전에 부른다.
template <class Configure>
ObjectHandle SpawnConstraint(BodyWorldFixture& fixture, const Vec3d& at,
                             Configure&& configure) noexcept {
    return fixture.SpawnShape<PhysicsConstraintComponent>(
        [&](PhysicsConstraintComponent& constraint) noexcept {
            (void)constraint.SetRelativeLocation(at);
            configure(constraint);
        });
}

Vec3d LocationOf(BodyWorldFixture& fixture, ObjectHandle component) noexcept {
    return fixture.ComponentPose(component).translation;
}

template <class Call>
bool WithConstraint(World& world, ObjectHandle constraint, Call&& call) noexcept {
    return Apply<PhysicsConstraintComponent>(world, constraint, static_cast<Call&&>(call));
}

// constraint 제거는 잠든 body를 깨우지 않으므로(UE와 같다) 풀린 상자는 직접 깨운다.
bool WakeBox(World& world, ObjectHandle box) noexcept {
    return world
        .With<PrimitiveComponent>(box,
                                  [](PrimitiveComponent& value) noexcept { value.WakeRigidBody(); })
        .IsOk();
}

bool HasConstraint(World& world, ObjectHandle constraint) noexcept {
    bool has = false;
    (void)WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        has = !value.ConstraintHandle().IsNull();
    });
    return has;
}

// [-180, 180]으로 감은 각 차(도)다.
double WrappedDelta(double from, double to) noexcept {
    double delta = to - from;
    while (delta > DegreesPerRevolution * 0.5) {
        delta -= DegreesPerRevolution;
    }

    while (delta < -DegreesPerRevolution * 0.5) {
        delta += DegreesPerRevolution;
    }

    return delta;
}

// 선형 Free·각 Locked에 선형 위치·속도 drive를 켠 설정이다.
void ConfigureLinearDrive(PhysicsConstraintComponent& value) noexcept {
    ConstraintLimits limits;
    limits.linearX = limits.linearY = limits.linearZ = ConstraintMotion::Free;
    limits.swing1 = limits.swing2 = limits.twist = ConstraintMotion::Locked;
    CHECK(value.SetConstraintLimits(limits));
    CHECK(value.SetLinearPositionDrive(true, true, true));
    CHECK(value.SetLinearVelocityDrive(true, true, true));
    CHECK(value.SetLinearDriveParams(DriveStiffness, DriveDamping, 0.0));
}

// box 상자를 월드에 묶는 constraint다(상자 중심 — 선형 Locked 기본). configure는 묶기 전에 부른다.
template <class Configure>
ObjectHandle HangBox(BodyWorldFixture& fixture, ObjectHandle box, const Vec3d& at,
                     Configure&& configure) noexcept {
    World& world = *fixture.world;
    return SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
        value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, box)));
        configure(value);
    });
}

// 매단 상자의 무게(kg·cm/s²)다.
double WeightOf(World& world, ObjectHandle box) noexcept {
    auto mass = world.With<PrimitiveComponent>(
        box, [](PrimitiveComponent& value) noexcept { return value.GetMass(); });
    return mass ? static_cast<double>(mass.Value()) * GravityAcceleration : 0.0;
}

// constraintBroken을 세는 구독이다(인자가 그 컴포넌트인지도 본다).
bool CountBreaks(World& world, ObjectHandle constraint, int* count) noexcept {
    bool added = false;
    (void)WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        added = value.constraintBroken
                    .TryAddLambda([constraint, count](
                                      WeakObjectRef<PhysicsConstraintComponent> broken) noexcept {
                        CHECK(broken.Handle() == constraint);
                        ++*count;
                    })
                    .IsOk();
    });
    return added;
}

bool IsBroken(World& world, ObjectHandle constraint) noexcept {
    bool broken = false;
    (void)WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        broken = value.IsBroken();
    });
    return broken;
}

} // namespace

// 36.7절: constraintActor1만 둔 constraint는 그 Actor root body를 월드에 묶는다(선형 Locked 기본).
// 묶지 않은 상자는 떨어진다.
TEST(PhysicsConstraint_LocksBodyToWorld) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle held = SpawnBox(fixture, at);
    const ObjectHandle free = SpawnBox(fixture, at + Vec3d(SideOffset, 0.0, 0.0));
    REQUIRE(!held.IsNull() && !free.IsNull());
    const ObjectHandle owner = OwnerOf(world, held);
    const ObjectHandle constraint =
        SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(owner));
        });
    REQUIRE(!constraint.IsNull());
    CHECK(HasConstraint(world, constraint));
    ObjectHandle resolved[2];
    Name bones[2];
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        value.GetConstrainedComponents(resolved[0], bones[0], resolved[1], bones[1]);
    }));
    CHECK(resolved[0] == held && resolved[1].IsNull());
    // frame: 자식은 상자 원점 공간(constraint가 상자 중심이라 0), 월드 쪽은 월드 위치다. frame
    // setter는 값을 검사한다.
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        CHECK(value.ConstraintReferenceFrame(ConstraintFrame::Child).translation.Length() < 1e-6);
        CHECK((value.ConstraintReferenceFrame(ConstraintFrame::Parent).translation - at).Length() <
              1e-6);
        const float nan = platform::PlatformMath::QuietNaN<float>();
        CHECK(!value.SetConstraintReferencePosition(ConstraintFrame::Child, Vec3d(nan, 0.0, 0.0)));
        CHECK(!value.SetConstraintReferenceOrientation(ConstraintFrame::Child, Vec3d(1.0, 0.0, 0.0),
                                                       Vec3d(1.0, 0.0, 0.0)));
        CHECK(value.SetConstraintReferenceOrientation(ConstraintFrame::Child, Vec3d(1.0, 0.0, 0.0),
                                                      Vec3d(0.0, 1.0, 1.0)));
        CHECK(value.SetConstraintReferencePosition(ConstraintFrame::Child, Vec3d()));
    }));
    fixture.Step(HoldSteps);
    CHECK((LocationOf(fixture, held) - at).Length() < HoldTolerance);
    CHECK(LocationOf(fixture, free).z < HangHeight - FreeFallMin);
}

// 36.7절: 정적 상자에 매단 상자는 축(constraint 위치)까지 거리를 지키며 흔들려 내려간다.
TEST(PhysicsConstraint_PendulumKeepsArmLength) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d pivot(0.0, 0.0, HangHeight);
    // anchor는 축 위로 올리고 돌려 둔다 — 부모 frame이 anchor 원점 공간으로 옮겨져야 축이 맞다.
    const ObjectHandle anchor =
        SpawnBox(fixture, pivot + Vec3d(0.0, 0.0, AnchorRise), false,
                 Rotator<double>(0.0, AnchorYawDegrees, 0.0).ToQuaternion());
    const ObjectHandle bob = SpawnBox(fixture, pivot + Vec3d(ArmLength, 0.0, 0.0));
    REQUIRE(!anchor.IsNull() && !bob.IsNull());
    const ObjectHandle constraint =
        SpawnConstraint(fixture, pivot, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, bob)));
            value.SetConstraintActor2(WeakObjectRef<Actor>(OwnerOf(world, anchor)));
        });
    REQUIRE(!constraint.IsNull());
    CHECK(HasConstraint(world, constraint));
    ObjectHandle resolved[2];
    Name bones[2];
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        value.GetConstrainedComponents(resolved[0], bones[0], resolved[1], bones[1]);
    }));
    CHECK(resolved[0] == bob && resolved[1] == anchor);
    fixture.Step(HoldSteps);
    const Vec3d swung = LocationOf(fixture, bob);
    CHECK(Near((swung - pivot).Length(), ArmLength, ArmTolerance));
    CHECK(swung.z < HangHeight - SwingDropMin);
}

// 36.8절 9항: 대상 컴포넌트에 body가 없으면(충돌 끔) 기다렸다가 body가 생기면 그때 위치에서 묶는다.
TEST(PhysicsConstraint_WaitsForLateBody) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    REQUIRE(!box.IsNull());
    CHECK(world.With<PrimitiveComponent>(box, [](PrimitiveComponent& value) noexcept {
        return value.SetCollisionEnabled(CollisionEnabled::NoCollision);
    }));
    fixture.Step(1);
    const ObjectHandle constraint =
        SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, box)));
        });
    REQUIRE(!constraint.IsNull());
    CHECK(!HasConstraint(world, constraint));
    // 기다리는 동안 frame은 아직 없다 — frame setter는 거부한다(36.8절 16항).
    CHECK(WithConstraint(world, constraint, [](PhysicsConstraintComponent& value) noexcept {
        auto rejected = value.SetConstraintReferencePosition(ConstraintFrame::Child, Vec3d());
        CHECK(!rejected && rejected.Error() == ErrorCode::WrongContext);
    }));
    CHECK(world.With<PrimitiveComponent>(box, [](PrimitiveComponent& value) noexcept {
        return value.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics);
    }));
    fixture.Step(1);
    CHECK(HasConstraint(world, constraint));
    fixture.Step(HoldSteps);
    CHECK((LocationOf(fixture, box) - at).Length() < HoldTolerance);
}

// 36.7절: 겹친 두 상자(아래 정적)를 선형 Free·각 Locked로 묶으면 disableCollision이면 위 상자가
// 아래 상자를 통과해 떨어지고, 아니면 밀려나 얹힌다. 살아 있는 constraint에서 켜면 (깨운 뒤)
// 통과한다.
TEST(PhysicsConstraint_DisableCollision) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle tops[2];
    ObjectHandle constraints[2];
    for (uint32 index = 0; index < 2; ++index) {
        const Vec3d base(static_cast<double>(index) * SideOffset, 0.0, HangHeight);
        const Vec3d top = base + Vec3d(0.0, 0.0, BoxHalf);
        const ObjectHandle bottom = SpawnBox(fixture, base, false);
        tops[index] = SpawnBox(fixture, top);
        REQUIRE(!bottom.IsNull() && !tops[index].IsNull());
        constraints[index] =
            SpawnConstraint(fixture, top, [&](PhysicsConstraintComponent& value) noexcept {
                value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, tops[index])));
                value.SetConstraintActor2(WeakObjectRef<Actor>(OwnerOf(world, bottom)));
                ConstraintLimits limits;
                limits.linearX = limits.linearY = limits.linearZ = ConstraintMotion::Free;
                limits.swing1 = limits.swing2 = limits.twist = ConstraintMotion::Locked;
                CHECK(value.SetConstraintLimits(limits));
                value.SetDisableCollision(index == 0);
            });
        REQUIRE(HasConstraint(world, constraints[index]));
    }

    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, tops[0]).z < HangHeight - FreeFallMin);
    CHECK(LocationOf(fixture, tops[1]).z > HangHeight + BoxHalf);
    CHECK(WithConstraint(world, constraints[1], [](PhysicsConstraintComponent& value) noexcept {
        value.SetDisableCollision(true);
        CHECK(value.IsCollisionDisabled());
    }));
    CHECK(WakeBox(world, tops[1]));
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, tops[1]).z < HangHeight - FreeFallMin);
}

// 36.7절: scaleLinearLimits면 Limited 선형 한계에 컴포넌트 scale(가장 작은 축)을 곱한다 — scale 2
// constraint에 매단 상자는 한계 두 배까지, 끄면 한계까지 내려간다.
TEST(PhysicsConstraint_ScalesLinearLimit) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle boxes[2];
    for (uint32 index = 0; index < 2; ++index) {
        const bool scaled = index == 0;
        const Vec3d at(static_cast<double>(index) * SideOffset, 0.0, HangHeight);
        boxes[index] = SpawnBox(fixture, at);
        REQUIRE(!boxes[index].IsNull());
        const ObjectHandle constraint =
            SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
                value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, boxes[index])));
                (void)value.SetRelativeScale(
                    Vec3d(ConstraintScale, ConstraintScale * 2.0, ConstraintScale * 3.0));
                value.SetScaleLinearLimits(scaled);
                CHECK(value.SetLinearZLimit(ConstraintMotion::Limited, LinearLimit));
            });
        REQUIRE(HasConstraint(world, constraint));
    }

    fixture.Step(HoldSteps);
    CHECK(Near(LocationOf(fixture, boxes[0]).z, HangHeight - LinearLimit * ConstraintScale,
               LimitTolerance));
    CHECK(Near(LocationOf(fixture, boxes[1]).z, HangHeight - LinearLimit, LimitTolerance));
}

// 36.7절: 각을 모두 Locked로 두면 부모 frame이 angularRotationOffset만큼 더 돌아 있어 상자가 그만큼
// 돌아 맞춰진다. 묶은 직후 twist는 오프셋 크기, 맞춰진 뒤에는 0이다.
TEST(PhysicsConstraint_AngularOffsetAndAngles) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    REQUIRE(!box.IsNull());
    const ObjectHandle constraint =
        SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, box)));
            ConstraintLimits limits;
            limits.swing1 = limits.swing2 = limits.twist = ConstraintMotion::Locked;
            CHECK(value.SetConstraintLimits(limits));
            CHECK(value.SetAngularRotationOffset(Rotator<double>(0.0, 0.0, OffsetRollDegrees)));
        });
    REQUIRE(HasConstraint(world, constraint));
    CHECK(WithConstraint(world, constraint, [](PhysicsConstraintComponent& value) noexcept {
        CHECK(Near(math::Abs(value.GetCurrentTwist()), OffsetRollDegrees, AngleTolerance));
        CHECK(math::Abs(value.GetCurrentSwing1()) < AngleTolerance);
        CHECK(math::Abs(value.GetCurrentSwing2()) < AngleTolerance);
    }));
    fixture.Step(HoldSteps);
    const Quatd rotation = fixture.ComponentPose(box).rotation;
    const double turned =
        math::RadiansToDegrees(2.0 * math::Acos(math::Min(math::Abs(rotation.w), 1.0)));
    CHECK(Near(turned, OffsetRollDegrees, AngleTolerance));
    CHECK(WithConstraint(world, constraint, [](PhysicsConstraintComponent& value) noexcept {
        CHECK(math::Abs(value.GetCurrentTwist()) < AngleTolerance);
    }));
}

// 17.3절·36.7절: SpawnParams::At으로 놓은 constraint Actor는 Spawn Transform이 Component OnAwake
// 전에 적용되므로 그 위치에서 묶는다(놓기 전 원점으로 상자를 끌지 않는다).
TEST(PhysicsConstraint_SpawnTransformBeforeAwake) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    REQUIRE(!box.IsNull());
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>(
        SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d::One())));
    REQUIRE(actor);
    auto constraint = world.AddComponent<PhysicsConstraintComponent>(actor.Value());
    REQUIRE(constraint);
    CHECK(
        WithConstraint(world, constraint.Value(), [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, box)));
        }));
    CHECK(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(constraint.Value());
    }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(HasConstraint(world, constraint.Value()));
    CHECK(
        WithConstraint(world, constraint.Value(), [&](PhysicsConstraintComponent& value) noexcept {
            CHECK((value.ConstraintReferenceFrame(ConstraintFrame::Parent).translation - at)
                      .Length() < 1e-6);
        }));
    fixture.Step(HoldSteps);
    CHECK((LocationOf(fixture, box) - at).Length() < HoldTolerance);
}

// 36.7절: Actor가 비고 이름만 있으면 소유 Actor에서 이름으로 찾는다. 이름이 다르면 대상이 없어
// 묶지 않는다. SetConstrainedComponents는 대상을 덮어쓴다.
TEST(PhysicsConstraint_ResolvesNameAndOverride) {
    // 컴포넌트 이름은 이 World Registry의 이름 pool 토큰이어야 한다(World보다 오래 산다).
    SystemAllocator nameAllocator;
    NamePool pool(nameAllocator);
    REQUIRE(pool.Initialize());
    NamePool* names = &pool;
    BodyWorldFixture fixture(true, WorldKind::Game, nullptr, nullptr, names);
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    ObjectHandle box;
    ObjectHandle constraint;
    REQUIRE((fixture.SpawnAttached<BoxComponent, PhysicsConstraintComponent>(
        box, constraint,
        [&](BoxComponent& value) noexcept {
            (void)value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
            (void)value.SetRelativeLocation(at);
            value.SetSimulatePhysics(true);
        },
        [&](PhysicsConstraintComponent& value) noexcept {
            auto wrong = names->TryIntern("NoSuchComponent");
            REQUIRE(wrong);
            value.SetComponentName1(wrong.Value());
        })));
    // 이름이 맞지 않으면 대상이 없다(둘 다 월드라 묶지 않는다).
    CHECK(!HasConstraint(world, constraint));
    String boxName(fixture.allocator);
    REQUIRE(world.Objects().GetName(world.Access(), box, boxName));
    auto right = names->TryIntern(boxName.View());
    REQUIRE(right);
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        value.SetComponentName1(right.Value());
        value.InitComponentConstraint();
    }));
    CHECK(HasConstraint(world, constraint));
    fixture.Step(HoldSteps);
    CHECK((LocationOf(fixture, box) - at).Length() < HoldTolerance);

    // 덮어쓰기: 다른 Actor의 상자를 묶는다(이름은 그대로 두고 덮어쓰기가 먼저다). 뼈 이름은
    // 저장되지만 skeletal이 아닌 상자에서는 보지 않는다(36.7절 — UE GetBodyInstance 기본).
    const Vec3d other(SideOffset, 0.0, HangHeight);
    const ObjectHandle second = SpawnBox(fixture, other);
    REQUIRE(!second.IsNull());
    auto anyBone = names->TryIntern("AnyBone");
    REQUIRE(anyBone);
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        value.SetConstrainedComponents(second, anyBone.Value(), {}, Name());
        ObjectHandle resolved[2];
        Name bones[2];
        value.GetConstrainedComponents(resolved[0], bones[0], resolved[1], bones[1]);
        CHECK(resolved[0] == second && resolved[1].IsNull());
        CHECK(bones[0] == anyBone.Value() && bones[1].IsNone());
        CHECK(value.ConstraintBone1() == anyBone.Value());
        CHECK(value.ComponentName1() == right.Value());
    }));
    CHECK(HasConstraint(world, constraint));
    // 풀린 첫 상자는 잠든 채다(36.7절 — constraint 제거는 깨우지 않는다, UE와 같다).
    CHECK(WakeBox(world, box));
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, box).z < HangHeight - FreeFallMin);
    // 덮어쓰기 대상은 constraint 위치(첫 상자 자리)를 축으로 매달렸다(각은 기본 Free) — 축까지
    // 거리를 지키며 흔들려 내려간다.
    const Vec3d swung = LocationOf(fixture, second);
    CHECK(Near((swung - at).Length(), SideOffset, ArmTolerance));
    CHECK(swung.z < HangHeight - SwingDropMin);
}

// 이름이 자식 Actor 컴포넌트를 가리키면 그 자식의 루트를 묶는다. 자식이 없거나 루트가
// Primitive가 아니면 대상이 없다.
TEST(PhysicsConstraint_NamedChildActorUsesItsRoot) {
    SystemAllocator nameAllocator;
    NamePool pool(nameAllocator);
    REQUIRE(pool.Initialize());
    BodyWorldFixture fixture(true, WorldKind::Game, nullptr, nullptr, &pool);
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    auto owner = world.SpawnActor<PhysicsTestActor>();
    REQUIRE(owner);
    auto mount = world.AddComponent<ChildActorComponent>(owner.Value());
    auto constraint = world.AddComponent<PhysicsConstraintComponent>(owner.Value());
    REQUIRE(mount && constraint);
    String mountName(fixture.allocator);
    REQUIRE(world.Objects().GetName(world.Access(), mount.Value(), mountName));
    auto name = pool.TryIntern(mountName.View());
    REQUIRE(name);
    const auto target = [&]() noexcept {
        ObjectHandle resolved[2];
        CHECK(WithConstraint(
            world, constraint.Value(), [&](PhysicsConstraintComponent& value) noexcept {
                Name bones[2];
                value.SetComponentName1(name.Value());
                value.GetConstrainedComponents(resolved[0], bones[0], resolved[1], bones[1]);
            }));
        CHECK(resolved[1].IsNull());
        return resolved[0];
    };
    CHECK(target().IsNull());

    REQUIRE(world.With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<Actor>()));
    }));
    const ObjectHandle child = world.ChildActorOf(mount.Value());
    REQUIRE(!child.IsNull());
    CHECK(target().IsNull());

    auto box = world.AddComponent<BoxComponent>(child);
    REQUIRE(box);
    REQUIRE(world.With<BoxComponent>(
        box.Value(), [](BoxComponent& value) noexcept { value.SetSimulatePhysics(true); }));
    REQUIRE(world.With<Actor>(
        child, [&](Actor& value) noexcept { return value.SetRootComponent(box.Value()); }));
    CHECK(target() == box.Value());
    CHECK(WithConstraint(world, constraint.Value(), [](PhysicsConstraintComponent& value) noexcept {
        value.InitComponentConstraint();
    }));
    fixture.Step(1);
    CHECK(HasConstraint(world, constraint.Value()));
}

// 36.7절: BreakConstraint면 떨어지고, 대상 body가 다시 만들어져도 다시 묶지 않는다. 끊지 않은
// constraint는 대상 body 재생성 뒤 다시 묶는다.
TEST(PhysicsConstraint_BreakAndBodyRecreation) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle boxes[2];
    ObjectHandle constraints[2];
    for (uint32 index = 0; index < 2; ++index) {
        const Vec3d at(static_cast<double>(index) * SideOffset, 0.0, HangHeight);
        boxes[index] = SpawnBox(fixture, at);
        REQUIRE(!boxes[index].IsNull());
        constraints[index] =
            SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
                value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, boxes[index])));
            });
        REQUIRE(HasConstraint(world, constraints[index]));
    }

    const PhysicsConstraintHandle before = [&]() noexcept {
        PhysicsConstraintHandle handle;
        (void)WithConstraint(
            world, constraints[1],
            [&](PhysicsConstraintComponent& value) noexcept { handle = value.ConstraintHandle(); });
        return handle;
    }();
    CHECK(WithConstraint(world, constraints[0], [](PhysicsConstraintComponent& value) noexcept {
        value.BreakConstraint();
        CHECK(value.IsBroken());
        CHECK(value.ConstraintHandle().IsNull());
    }));
    for (const ObjectHandle box : boxes) {
        CHECK(world.With<PrimitiveComponent>(box, [](PrimitiveComponent& value) noexcept {
            return value.RecreateSystemStateNow(SystemStateKind::Physics);
        }));
    }

    CHECK(!HasConstraint(world, constraints[0]));
    CHECK(HasConstraint(world, constraints[1]));
    CHECK(WithConstraint(world, constraints[1], [&](PhysicsConstraintComponent& value) noexcept {
        CHECK(!(value.ConstraintHandle() == before));
    }));
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, boxes[0]).z < HangHeight - FreeFallMin);
    CHECK((LocationOf(fixture, boxes[1]) - Vec3d(SideOffset, 0.0, HangHeight)).Length() <
          HoldTolerance);
}

// 36.7절: SetLinearZLimit(Free)면 Z로만 떨어지고 X·Y는 묶인 채다. constraint 컴포넌트를 지우면
// 풀려서 (깨운 뒤) 떨어진다.
TEST(PhysicsConstraint_FreeAxisAndDestroy) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d slideAt(0.0, 0.0, HangHeight);
    const Vec3d heldAt(SideOffset, 0.0, HangHeight);
    const ObjectHandle slider = SpawnBox(fixture, slideAt);
    const ObjectHandle held = SpawnBox(fixture, heldAt);
    REQUIRE(!slider.IsNull() && !held.IsNull());
    const ObjectHandle slideConstraint =
        SpawnConstraint(fixture, slideAt, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, slider)));
        });
    const ObjectHandle heldConstraint =
        SpawnConstraint(fixture, heldAt, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, held)));
        });
    REQUIRE(HasConstraint(world, slideConstraint) && HasConstraint(world, heldConstraint));
    CHECK(WithConstraint(world, slideConstraint, [](PhysicsConstraintComponent& value) noexcept {
        CHECK(value.SetLinearZLimit(ConstraintMotion::Free, 0.0));
        CHECK(value.Limits().linearZ == ConstraintMotion::Free);
    }));
    // setter는 아직 body를 깨우지 않는다(PhysicsModule PMU7) — 고정된 채 잠들지 않았으니 바로 돈다.
    fixture.Step(HoldSteps);
    const Vec3d slid = LocationOf(fixture, slider);
    CHECK(slid.z < HangHeight - FreeFallMin);
    CHECK(Near(slid.x, slideAt.x, HoldTolerance) && Near(slid.y, slideAt.y, HoldTolerance));
    CHECK(world.DestroyActor(OwnerOf(world, heldConstraint)));
    CHECK(WakeBox(world, held));
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, held).z < HangHeight - FreeFallMin);
}

// 36.7절: setter는 비유한·음수·각 범위 밖·restitution 범위 밖을 거부하고 값을 그대로 둔다.
// constraint가 없으면 각도는 0이다. disableCollision 기본은 거짓이다.
TEST(PhysicsConstraint_SetterChecks) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    const ObjectHandle constraint =
        SpawnConstraint(fixture, Vec3d(), [](PhysicsConstraintComponent&) noexcept {});
    REQUIRE(!constraint.IsNull());
    CHECK(
        WithConstraint(*fixture.world, constraint, [](PhysicsConstraintComponent& value) noexcept {
            CHECK(value.ConstraintHandle().IsNull());
            CHECK(!value.IsCollisionDisabled() && value.ScalesLinearLimits());
            CHECK(value.Limits().linearX == ConstraintMotion::Locked);
            CHECK(value.Limits().twist == ConstraintMotion::Free);
            const float nan = platform::PlatformMath::QuietNaN<float>();
            CHECK(!value.SetLinearXLimit(ConstraintMotion::Limited, -1.0));
            CHECK(!value.SetLinearYLimit(ConstraintMotion::Limited, nan));
            CHECK(!value.SetAngularTwistLimit(ConstraintMotion::Limited, 181.0));
            CHECK(!value.SetAngularSwing1Limit(ConstraintMotion::Limited, -0.5));
            ConstraintLimits bouncy = value.Limits();
            bouncy.twistSoft.restitution = 1.5;
            CHECK(!value.SetConstraintLimits(bouncy));
            bouncy.twistSoft.restitution = 0.5;
            bouncy.swingSoft.stiffness = -1.0;
            CHECK(!value.SetConstraintLimits(bouncy));
            CHECK(value.Limits().linearX == ConstraintMotion::Locked);
            CHECK(value.Limits().linearLimit == 0.0);
            CHECK(value.Limits().twistLimitDegrees == DefaultConstraintAngularLimitDegrees);
            CHECK(value.SetAngularSwing2Limit(ConstraintMotion::Limited, 30.0));
            CHECK(value.Limits().swing2LimitDegrees == 30.0);
            CHECK(!value.SetAngularRotationOffset(Rotator<double>(nan, 0.0, 0.0)));
            // 묶을 대상이 없어 frame이 없다 — frame setter는 WrongContext, frame은 단위다.
            auto rejected = value.SetConstraintReferenceFrame(ConstraintFrame::Child, Transform{});
            CHECK(!rejected && rejected.Error() == ErrorCode::WrongContext);
            CHECK(value.ConstraintReferenceFrame(ConstraintFrame::Parent).translation.Length() ==
                  0.0);
            CHECK(value.GetCurrentTwist() == 0.0 && value.GetCurrentSwing1() == 0.0 &&
                  value.GetCurrentSwing2() == 0.0);
            value.SetDisableCollision(true);
            CHECK(value.IsCollisionDisabled());
        }));
}

// 36.7절 drive(CM14b2): 선형 Free·위치 drive면 목표 위치로 끌려가 머문다 — 묶은 뒤 바꾼 목표, 묶기
// 전에 둔 목표 둘 다. 위치·속도 drive를 끄면 (깨운 뒤) 떨어진다.
TEST(PhysicsConstraint_LinearPositionDrive) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const Vec3d preset(SideOffset, 0.0, HangHeight);
    const ObjectHandle lifted = SpawnBox(fixture, at);
    const ObjectHandle shifted = SpawnBox(fixture, preset);
    REQUIRE(!lifted.IsNull() && !shifted.IsNull());
    const ObjectHandle liftConstraint =
        SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, lifted)));
            ConfigureLinearDrive(value);
        });
    const ObjectHandle presetConstraint =
        SpawnConstraint(fixture, preset, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, shifted)));
            // 목표는 부모 frame 축이다 — yaw 90° constraint의 +Y는 월드 −X다.
            (void)value.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion());
            ConfigureLinearDrive(value);
            CHECK(value.SetLinearPositionTarget(Vec3d(0.0, DriveSide, 0.0)));
        });
    REQUIRE(HasConstraint(world, liftConstraint) && HasConstraint(world, presetConstraint));
    CHECK(WithConstraint(world, liftConstraint, [](PhysicsConstraintComponent& value) noexcept {
        CHECK(value.SetLinearPositionTarget(Vec3d(0.0, 0.0, DriveRise)));
        CHECK(value.Drives().positionTarget.z == DriveRise);
    }));
    fixture.Step(HoldSteps * 2);
    CHECK((LocationOf(fixture, lifted) - (at + Vec3d(0.0, 0.0, DriveRise))).Length() <
          DriveTolerance);
    CHECK((LocationOf(fixture, shifted) - (preset + Vec3d(-DriveSide, 0.0, 0.0))).Length() <
          DriveTolerance);

    CHECK(WithConstraint(world, liftConstraint, [](PhysicsConstraintComponent& value) noexcept {
        CHECK(value.SetLinearPositionDrive(false, false, false));
        CHECK(value.SetLinearVelocityDrive(false, false, false));
    }));
    CHECK(WakeBox(world, lifted));
    fixture.Step(HoldSteps);
    CHECK(LocationOf(fixture, lifted).z < HangHeight - FreeFallMin);
}

// 36.7절 drive(CM14b2): twist만 Free인 경첩에 TwistAndSwing 속도 drive를 걸면 목표 각속도(rev/s)로
// 돈다.
TEST(PhysicsConstraint_AngularVelocityDrive) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    REQUIRE(!box.IsNull());
    const ObjectHandle constraint =
        SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, box)));
            CHECK(value.SetAngularSwing1Limit(ConstraintMotion::Locked, 0.0));
            CHECK(value.SetAngularSwing2Limit(ConstraintMotion::Locked, 0.0));
            CHECK(value.SetAngularDriveMode(AngularDriveMode::TwistAndSwing));
            CHECK(value.SetAngularVelocityDriveTwistAndSwing(true, false));
            CHECK(value.SetAngularDriveParams(0.0, SpinDamping, 0.0));
            CHECK(value.SetAngularVelocityTarget(Vec3d(SpinRevolutionsPerSecond, 0.0, 0.0)));
        });
    REQUIRE(HasConstraint(world, constraint));
    fixture.Step(HoldSteps);
    double before = 0.0;
    double after = 0.0;
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        before = value.GetCurrentTwist();
    }));
    fixture.Step(SpinWindowSteps);
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        after = value.GetCurrentTwist();
    }));
    const double expected =
        SpinRevolutionsPerSecond * DegreesPerRevolution * SpinWindowSteps * StepSeconds;
    // twist는 목표 쪽(+X 둘레 양의 방향)으로 는다.
    CHECK(Near(WrappedDelta(before, after), expected, SpinTolerance));
    // 위치는 그대로다(선형 Locked).
    CHECK((LocationOf(fixture, box) - at).Length() < HoldTolerance);
}

// 36.7절 drive(CM14b2): UE 기본값, params setter는 세 축(각은 twist·swing·slerp)에 같은 값, 표지
// setter, 음수·비유한 거부, 장면이 거부한 값은 그대로다.
TEST(PhysicsConstraint_DriveSetterChecks) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    REQUIRE(!box.IsNull());
    const ObjectHandle constraint =
        SpawnConstraint(fixture, at, [&](PhysicsConstraintComponent& value) noexcept {
            value.SetConstraintActor1(WeakObjectRef<Actor>(OwnerOf(world, box)));
        });
    REQUIRE(HasConstraint(world, constraint));
    CHECK(WithConstraint(world, constraint, [](PhysicsConstraintComponent& value) noexcept {
        const ConstraintDrives& drives = value.Drives();
        CHECK(drives.linearX.stiffness == DefaultConstraintDriveStiffness);
        CHECK(drives.slerp.damping == DefaultConstraintDriveDamping);
        CHECK(!drives.linearX.positionDrive && !drives.twist.velocityDrive);
        CHECK(drives.angularMode == AngularDriveMode::Slerp);
        CHECK(drives.linearAccelerationMode && drives.angularAccelerationMode);

        CHECK(value.SetLinearDriveParams(10.0, 2.0, 3.0));
        for (const ConstraintDrive* drive : {&drives.linearX, &drives.linearY, &drives.linearZ}) {
            CHECK(drive->stiffness == 10.0 && drive->damping == 2.0 && drive->maxForce == 3.0);
        }

        CHECK(value.SetAngularDriveParams(20.0, 4.0, 6.0));
        for (const ConstraintDrive* drive : {&drives.twist, &drives.swing, &drives.slerp}) {
            CHECK(drive->stiffness == 20.0 && drive->damping == 4.0 && drive->maxForce == 6.0);
        }

        CHECK(value.SetOrientationDriveTwistAndSwing(true, false));
        CHECK(drives.twist.positionDrive && !drives.swing.positionDrive);
        CHECK(value.SetAngularVelocityDriveTwistAndSwing(false, true));
        CHECK(!drives.twist.velocityDrive && drives.swing.velocityDrive);
        CHECK(value.SetOrientationDriveSLERP(true) && value.SetAngularVelocityDriveSLERP(true));
        CHECK(drives.slerp.positionDrive && drives.slerp.velocityDrive);
        CHECK(value.SetLinearDriveAccelerationMode(false) &&
              value.SetAngularDriveAccelerationMode(false));
        CHECK(!drives.linearAccelerationMode && !drives.angularAccelerationMode);
        CHECK(value.SetAngularOrientationTarget(Rotator<double>(0.0, 45.0, 0.0)));
        CHECK(drives.orientationTarget.yaw == 45.0);
        CHECK(value.SetLinearVelocityTarget(Vec3d(1.0, 2.0, 3.0)));
        CHECK(drives.velocityTarget.y == 2.0);

        const float nan = platform::PlatformMath::QuietNaN<float>();
        CHECK(!value.SetLinearDriveParams(-1.0, 0.0, 0.0));
        CHECK(!value.SetAngularDriveParams(0.0, nan, 0.0));
        CHECK(!value.SetLinearPositionTarget(Vec3d(nan, 0.0, 0.0)));
        CHECK(!value.SetAngularOrientationTarget(Rotator<double>(0.0, nan, 0.0)));
        CHECK(!value.SetAngularVelocityTarget(Vec3d(0.0, 0.0, nan)));
        CHECK(drives.linearX.stiffness == 10.0 && drives.twist.damping == 4.0);
        // 장면 상한 위 값은 장면이 거부하고 값은 그대로다.
        CHECK(!value.SetLinearDriveParams(TooLargeDriveValue, 0.0, 0.0));
        CHECK(drives.linearX.stiffness == 10.0);
    }));
}

// 36.7절(CM14b3): UE 기본 끊김 값, 매단 상자의 구속 힘은 위쪽 무게다. 무게보다 낮은 문턱이면
// 끊겨 떨어지고 constraintBroken이 한 번 나며, 높은 문턱이면 매달린 채다가 문턱을 낮추면 끊긴다.
// BreakConstraint는 이벤트를 내지 않는다.
TEST(PhysicsConstraint_BreakThresholdAndForce) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle boxes[3];
    Vec3d at[3];
    for (uint32 index = 0; index < 3; ++index) {
        at[index] = Vec3d(static_cast<double>(index) * SideOffset, 0.0, HangHeight);
        boxes[index] = SpawnBox(fixture, at[index]);
        REQUIRE(!boxes[index].IsNull());
    }

    const double weight = WeightOf(world, boxes[0]);
    REQUIRE(weight > 0.0);
    const ObjectHandle plain =
        HangBox(fixture, boxes[0], at[0], [](PhysicsConstraintComponent& value) noexcept {
            const ConstraintBreakSettings& breaking = value.BreakSettings();
            CHECK(!breaking.linearBreakable && !breaking.angularBreakable);
            CHECK(breaking.linearThreshold == DefaultConstraintLinearBreakThreshold &&
                  breaking.angularThreshold == DefaultConstraintAngularBreakThreshold);
        });
    // 묶기 전에 둔 문턱은 생성 때 넘어간다.
    const ObjectHandle weak =
        HangBox(fixture, boxes[1], at[1], [&](PhysicsConstraintComponent& value) noexcept {
            CHECK(value.SetLinearBreakable(true, weight * WeakBreakFactor));
        });
    const ObjectHandle strong =
        HangBox(fixture, boxes[2], at[2], [&](PhysicsConstraintComponent& value) noexcept {
            CHECK(value.SetLinearBreakable(true, weight * StrongBreakFactor));
        });
    REQUIRE(HasConstraint(world, plain) && HasConstraint(world, weak) &&
            HasConstraint(world, strong));
    int breaks[3] = {0, 0, 0};
    const ObjectHandle constraints[3] = {plain, weak, strong};
    for (uint32 index = 0; index < 3; ++index) {
        REQUIRE(CountBreaks(world, constraints[index], &breaks[index]));
    }

    fixture.Step(HoldSteps);
    CHECK(breaks[0] == 0 && breaks[1] == 1 && breaks[2] == 0);
    CHECK(!IsBroken(world, plain) && IsBroken(world, weak) && !IsBroken(world, strong));
    CHECK((LocationOf(fixture, boxes[0]) - at[0]).Length() < HoldTolerance);
    CHECK(LocationOf(fixture, boxes[1]).z < HangHeight - FreeFallMin);
    CHECK((LocationOf(fixture, boxes[2]) - at[2]).Length() < HoldTolerance);
    CHECK(WithConstraint(world, plain, [&](PhysicsConstraintComponent& value) noexcept {
        Vec3d linear;
        Vec3d angular;
        value.GetConstraintForce(linear, angular);
        CHECK(Near(linear.z, weight, weight * ForceRelativeTolerance));
        CHECK(Vec3d(linear.x, linear.y, 0.0).Length() < weight * ForceRelativeTolerance);
        CHECK(angular.Length() < TorqueTolerance);
    }));
    // 끊긴 constraint handle은 남고 힘은 끊긴 스텝 값이다.
    CHECK(WithConstraint(world, weak, [&](PhysicsConstraintComponent& value) noexcept {
        CHECK(!value.ConstraintHandle().IsNull());
        Vec3d linear;
        Vec3d angular;
        value.GetConstraintForce(linear, angular);
        CHECK(linear.Length() > weight * WeakBreakFactor);
    }));

    // 묶은 뒤 문턱을 낮추면(다음 스텝부터, body는 깨우지 않는다) 끊긴다.
    CHECK(WithConstraint(world, strong, [&](PhysicsConstraintComponent& value) noexcept {
        CHECK(value.SetLinearBreakable(true, weight * WeakBreakFactor));
    }));
    CHECK(WakeBox(world, boxes[2]));
    fixture.Step(HoldSteps);
    CHECK(breaks[2] == 1 && IsBroken(world, strong));
    CHECK(LocationOf(fixture, boxes[2]).z < HangHeight - FreeFallMin);

    // BreakConstraint는 이벤트를 내지 않고, constraint가 없으면 힘은 0이다.
    CHECK(WithConstraint(world, plain, [&](PhysicsConstraintComponent& value) noexcept {
        value.BreakConstraint();
        CHECK(value.IsBroken());
        Vec3d linear(1.0, 1.0, 1.0);
        Vec3d angular(1.0, 1.0, 1.0);
        value.GetConstraintForce(linear, angular);
        CHECK(linear.Length() == 0.0 && angular.Length() == 0.0);
    }));
    fixture.Step(1);
    CHECK(breaks[0] == 0 && breaks[1] == 1 && breaks[2] == 1);
}

// 36.7절·36.8절 17항(CM14b3): 물리가 끊은 뒤 setter는 값만 저장하고 성공한다. 대상 body가 다시
// 만들어져도 다시 묶지 않고, InitComponentConstraint면 끊김을 지우고 다시 묶는다(문턱이 그대로라
// 다시 끊긴다). 문턱 검사.
TEST(PhysicsConstraint_BrokenSettersAndRebind) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    REQUIRE(!box.IsNull());
    const double weight = WeightOf(world, box);
    const ObjectHandle constraint =
        HangBox(fixture, box, at, [&](PhysicsConstraintComponent& value) noexcept {
            CHECK(value.SetLinearBreakable(true, weight * WeakBreakFactor));
        });
    REQUIRE(HasConstraint(world, constraint));
    int breaks = 0;
    REQUIRE(CountBreaks(world, constraint, &breaks));
    fixture.Step(1);
    REQUIRE(breaks == 1);
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        CHECK(value.SetLinearZLimit(ConstraintMotion::Limited, LinearLimit));
        CHECK(value.Limits().linearZ == ConstraintMotion::Limited);
        CHECK(value.SetLinearDriveParams(10.0, 2.0, 0.0));
        CHECK(value.Drives().linearX.stiffness == 10.0);
        CHECK(value.SetAngularBreakable(true, 1.0));
        CHECK(value.BreakSettings().angularBreakable);
        value.SetDisableCollision(true);
        CHECK(value.IsCollisionDisabled());
        CHECK(value.SetConstraintReferencePosition(ConstraintFrame::Child, Vec3d()));
        // 문턱 검사: 음수·비유한은 거부하고 값은 그대로다.
        const double infinity = platform::PlatformMath::Infinity<double>();
        const float nan = platform::PlatformMath::QuietNaN<float>();
        CHECK(!value.SetLinearBreakable(true, -1.0));
        CHECK(!value.SetAngularBreakable(true, infinity));
        CHECK(!value.SetLinearBreakable(false, nan));
        CHECK(value.BreakSettings().linearThreshold == weight * WeakBreakFactor);
        CHECK(value.BreakSettings().angularThreshold == 1.0);
        // 원래 문턱으로 돌린다(각은 끔).
        CHECK(value.SetAngularBreakable(false, 1.0));
        CHECK(value.SetLinearZLimit(ConstraintMotion::Locked, LinearLimit));
    }));

    CHECK(world.With<PrimitiveComponent>(box, [](PrimitiveComponent& value) noexcept {
        return value.RecreateSystemStateNow(SystemStateKind::Physics);
    }));
    CHECK(!HasConstraint(world, constraint) && IsBroken(world, constraint));
    fixture.Step(1);
    CHECK(breaks == 1);

    CHECK(WithConstraint(world, constraint, [](PhysicsConstraintComponent& value) noexcept {
        value.InitComponentConstraint();
        CHECK(!value.IsBroken());
        CHECK(!value.ConstraintHandle().IsNull());
    }));
    fixture.Step(1);
    CHECK(breaks == 2 && IsBroken(world, constraint));

    // Term 뒤에도 물리 끊김은 남는다(36.8절 17항). 끊긴 동안 높인 문턱은 다시 묶을 때 쓰인다 —
    // SetConstrainedComponents도 끊김을 지운다.
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        value.TermComponentConstraint();
        CHECK(value.IsBroken() && value.ConstraintHandle().IsNull());
        CHECK(value.SetLinearBreakable(true, weight * StrongBreakFactor));
        value.SetConstrainedComponents(box, Name(), ObjectHandle{}, Name());
        CHECK(!value.IsBroken() && !value.ConstraintHandle().IsNull());
    }));
    CHECK(WakeBox(world, box));
    fixture.Step(HoldSteps);
    CHECK(breaks == 2 && !IsBroken(world, constraint));
}

// 36.7절(CM14b3): constraintBroken을 받는 쪽이 constraint Actor를 지워도 된다.
TEST(PhysicsConstraint_DestroyInBreakEvent) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d at(0.0, 0.0, HangHeight);
    const ObjectHandle box = SpawnBox(fixture, at);
    REQUIRE(!box.IsNull());
    const double weight = WeightOf(world, box);
    const ObjectHandle constraint =
        HangBox(fixture, box, at, [&](PhysicsConstraintComponent& value) noexcept {
            CHECK(value.SetLinearBreakable(true, weight * WeakBreakFactor));
        });
    REQUIRE(HasConstraint(world, constraint));
    const ObjectHandle owner = OwnerOf(world, constraint);
    World* target = &world;
    int destroyed = 0;
    CHECK(WithConstraint(world, constraint, [&](PhysicsConstraintComponent& value) noexcept {
        CHECK(value.constraintBroken
                  .TryAddLambda([target, owner,
                                 &destroyed](WeakObjectRef<PhysicsConstraintComponent>) noexcept {
                      if (target->DestroyActor(owner)) {
                          ++destroyed;
                      }
                  })
                  .IsOk());
    }));
    fixture.Step(HoldSteps);
    CHECK(destroyed == 1);
    CHECK(!WithConstraint(world, constraint, [](PhysicsConstraintComponent&) noexcept {}));
    CHECK(LocationOf(fixture, box).z < HangHeight - FreeFallMin);
}

// 36.7절(CM14b3): 같은 스텝에 끊긴 두 constraint — 먼저 통지받은 처리기가 아직 통지 전인 다른
// 컴포넌트의 setter를 불러도 장면 상태로 끊김을 보고 값만 저장해 성공한다.
TEST(PhysicsConstraint_SetterBeforeBreakNotice) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle constraints[2];
    for (uint32 index = 0; index < 2; ++index) {
        const Vec3d at(static_cast<double>(index) * SideOffset, 0.0, HangHeight);
        const ObjectHandle box = SpawnBox(fixture, at);
        REQUIRE(!box.IsNull());
        const double weight = WeightOf(world, box);
        constraints[index] =
            HangBox(fixture, box, at, [&](PhysicsConstraintComponent& value) noexcept {
                CHECK(value.SetLinearBreakable(true, weight * WeakBreakFactor));
            });
        REQUIRE(HasConstraint(world, constraints[index]));
    }

    World* target = &world;
    int notices = 0;
    int stored = 0;
    for (uint32 index = 0; index < 2; ++index) {
        const ObjectHandle other = constraints[1 - index];
        CHECK(WithConstraint(
            world, constraints[index], [&](PhysicsConstraintComponent& value) noexcept {
                CHECK(value.constraintBroken
                          .TryAddLambda([target, other, &notices, &stored](
                                            WeakObjectRef<PhysicsConstraintComponent>) noexcept {
                              ++notices;
                              (void)WithConstraint(
                                  *target, other, [&](PhysicsConstraintComponent& peer) noexcept {
                                      CHECK(peer.IsBroken());
                                      if (peer.SetLinearDriveParams(10.0, 2.0, 0.0) &&
                                          peer.Drives().linearX.stiffness == 10.0) {
                                          ++stored;
                                      }
                                  });
                          })
                          .IsOk());
            }));
    }

    fixture.Step(1);
    CHECK(notices == 2 && stored == 2);
}

// 36.7절(CM14b3): 각 문턱 — 팔 끝에 매단 상자(각 Locked)의 각 구속 토크는 m·g·팔이고, 그보다 낮은
// 각 문턱이면 끊긴다.
TEST(PhysicsConstraint_AngularBreak) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d pivot(0.0, 0.0, HangHeight);
    ObjectHandle boxes[2];
    ObjectHandle constraints[2];
    for (uint32 index = 0; index < 2; ++index) {
        const Vec3d at = pivot + Vec3d(0.0, static_cast<double>(index) * SideOffset, 0.0);
        boxes[index] = SpawnBox(fixture, at + Vec3d(ArmLength, 0.0, 0.0));
        REQUIRE(!boxes[index].IsNull());
        const double torque = WeightOf(world, boxes[index]) * ArmLength;
        constraints[index] =
            HangBox(fixture, boxes[index], at, [&](PhysicsConstraintComponent& value) noexcept {
                ConstraintLimits limits = value.Limits();
                limits.swing1 = ConstraintMotion::Locked;
                limits.swing2 = ConstraintMotion::Locked;
                limits.twist = ConstraintMotion::Locked;
                CHECK(value.SetConstraintLimits(limits));
                if (index == 1) {
                    CHECK(value.SetAngularBreakable(true, torque * WeakBreakFactor));
                }
            });
        REQUIRE(HasConstraint(world, constraints[index]));
    }

    int breaks[2] = {0, 0};
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(CountBreaks(world, constraints[index], &breaks[index]));
    }

    fixture.Step(HoldSteps);
    CHECK(breaks[0] == 0 && breaks[1] == 1);
    CHECK(WithConstraint(world, constraints[0], [&](PhysicsConstraintComponent& value) noexcept {
        Vec3d linear;
        Vec3d angular;
        value.GetConstraintForce(linear, angular);
        const double torque = WeightOf(world, boxes[0]) * ArmLength;
        CHECK(Near(angular.Length(), torque, torque * ForceRelativeTolerance));
    }));
    CHECK(LocationOf(fixture, boxes[1]).z < HangHeight - SwingDropMin);
}

} // namespace physics_constraint_component_tests_file
