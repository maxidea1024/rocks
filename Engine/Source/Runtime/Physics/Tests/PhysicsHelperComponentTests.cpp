// 물리 보조 컴포넌트 시험이다(Docs/Design/EngineRuntime 36장, CM14a): PhysicsThrusterComponent의 −X
// 추력·회전·꺼짐·Primitive가 아닌 부모, PhysicsSpringComponent의 바닥 반발·압축·끝점·자식 이동·
// ignoreSelf·setter, RadialForceComponent의 기본값·FireImpulse Linear 감쇠·반경·대상 채널·
// ignoreOwningActor·지속 힘·setter. World·컴포넌트 공개 API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <World/Physics/PhysicsSpringComponent.generated.h>
#include <World/Physics/PhysicsSpringComponent.h>
#include <World/Physics/PhysicsThrusterComponent.generated.h>
#include <World/Physics/PhysicsThrusterComponent.h>
#include <World/Physics/RadialForceComponent.generated.h>
#include <World/Physics/RadialForceComponent.h>

using namespace rocks;
namespace physics_helper_component_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 20.0;            // cm
constexpr double FloatHeight = 500.0;       // cm(바닥에서 먼 높이)
constexpr double ThrustStrength = 2.0e4;    // kg·cm/s²
constexpr double SpringStartHeight = 100.0; // cm(스프링 시작 = 상자 중심)
constexpr double ImpulseSpeed = 300.0;      // cm/s(속도 변화 충격량)
constexpr double RadialDistance = 100.0;    // cm(방사 중심 ↔ 상자 중심)
constexpr double RadialRadius = 200.0;      // cm
constexpr double OutsideDistance = 400.0;   // cm
constexpr double RelativeTolerance = 1.0e-3;
// shape cast가 멈춘 구 중심 높이의 허용 오차(cm — Jolt 형상 판정 여유)다.
constexpr double SweepTolerance = 0.1;
// 지속 힘 시험의 힘 크기(kg·cm/s²)다.
constexpr float SteadyForce = 1.0e4f;
constexpr double QuarterTurn = 90.0; // 도
// 스프링이 바닥에 닿은 첫 프레임의 압축 범위(cm — 구 반지름 10만큼 덜 내려간다, 한 스텝 낙하 여유).
constexpr double FirstCompressionMin = 9.0;
constexpr double FirstCompressionMax = 12.0;
constexpr int SpringFrames = 4;
// 스프링이 낙하 속도를 줄인 정도의 하한(cm/s)이다.
constexpr double SpringSlowdown = 10.0;

bool StartWorld(BodyWorldFixture& fixture) noexcept {
    return fixture.registered && fixture.world && fixture.world->Initialize() &&
           fixture.world->BeginPlay();
}

// 중력·감쇠 없는 시뮬레이션 상자 설정이다(gravity면 중력은 켠다).
void ConfigureBox(BoxComponent& box, const Vec3d& at, bool gravity = false) noexcept {
    (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
    (void)box.SetRelativeLocation(at);
    box.SetSimulatePhysics(true);
    box.SetEnableGravity(gravity);
    box.SetLinearDamping(0.0f);
    box.SetAngularDamping(0.0f);
}

// 상자 root, 그 자식 Middle, 손자 Leaf를 가진 Actor를 만든다. configure는 등록 전에 부른다.
template <class Middle, class Leaf, class ConfigureBoxFn, class ConfigureMiddle,
          class ConfigureLeaf>
bool SpawnChain(BodyWorldFixture& fixture, ObjectHandle& boxOut, ObjectHandle& middleOut,
                ObjectHandle& leafOut, ConfigureBoxFn&& configureBox,
                ConfigureMiddle&& configureMiddle, ConfigureLeaf&& configureLeaf) noexcept {
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
    if (!actor) {
        return false;
    }

    auto box = world.AddComponent<BoxComponent>(actor.Value());
    auto middle = world.AddComponent<Middle>(actor.Value());
    auto leaf = world.AddComponent<Leaf>(actor.Value());
    if (!box || !middle || !leaf) {
        return false;
    }

    const bool configured =
        world.With<BoxComponent>(box.Value(),
                                 [&](BoxComponent& value) noexcept { configureBox(value); }) &&
        world
            .With<Middle>(middle.Value(),
                          [&](Middle& value) noexcept {
                              configureMiddle(value);
                              return value.AttachTo(box.Value());
                          })
            .IsOk() &&
        world
            .With<Leaf>(leaf.Value(),
                        [&](Leaf& value) noexcept {
                            configureLeaf(value);
                            return value.AttachTo(middle.Value());
                        })
            .IsOk();
    if (!configured || !world.FinishSpawning(actor.Value())) {
        return false;
    }

    boxOut = box.Value();
    middleOut = middle.Value();
    leafOut = leaf.Value();
    return true;
}

float MassOf(World& world, ObjectHandle primitive) noexcept {
    float mass = 0.0f;
    (void)world.With<PrimitiveComponent>(
        primitive, [&](PrimitiveComponent& value) noexcept { mass = value.GetMass(); });
    return mass;
}

Vec3d VelocityOf(BodyWorldFixture& fixture, ObjectHandle primitive) noexcept {
    return fixture.Kinematics(primitive).linearVelocity;
}

bool NearRelative(double value, double expected) noexcept {
    return Near(value, expected, math::Abs(expected) * RelativeTolerance);
}

// 방사 컴포넌트 하나를 at에 둔 Actor다(꺼 둔 채 — 지속 힘 없이 FireImpulse만 본다).
ObjectHandle SpawnRadial(BodyWorldFixture& fixture, const Vec3d& at,
                         bool enabled = false) noexcept {
    return fixture.SpawnShape<RadialForceComponent>([&](RadialForceComponent& radial) noexcept {
        (void)radial.SetRelativeLocation(at);
        (void)radial.SetRadius(static_cast<float>(RadialRadius));
        radial.SetFalloff(RadialFalloff::Linear);
        (void)radial.SetImpulseStrength(static_cast<float>(ImpulseSpeed));
        radial.SetImpulseVelocityChange(true);
        (void)radial.SetEnabled(enabled);
    });
}

ObjectHandle SpawnTarget(BodyWorldFixture& fixture, const Vec3d& at,
                         CollisionChannel objectType = CollisionChannel::PhysicsBody) noexcept {
    return fixture.SpawnShape<BoxComponent>([&](BoxComponent& box) noexcept {
        ConfigureBox(box, at);
        (void)box.SetCollisionObjectType(objectType);
    });
}

void Fire(World& world, ObjectHandle radial) noexcept {
    CHECK(Apply<RadialForceComponent>(
        world, radial, [](RadialForceComponent& value) noexcept { value.FireImpulse(); }));
}

} // namespace

// 36.2절: 상자에 붙인 thruster는 자기 −X로 thrust / 질량 × dt 속도를 낸다. yaw 90° thruster는 −Y,
// 꺼지면 힘이 없다. 비유한 추력은 거부한다.
TEST(PhysicsHelper_ThrusterPushesParentAlongMinusX) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle straight[2];
    ObjectHandle turned[2];
    ObjectHandle disabled[2];
    const auto configureThruster = [](double yaw, bool enabled) noexcept {
        return [yaw, enabled](PhysicsThrusterComponent& thruster) noexcept {
            CHECK(thruster.SetThrustStrength(static_cast<float>(ThrustStrength)));
            (void)thruster.SetRelativeRotation(Rotator<double>(0.0, yaw, 0.0).ToQuaternion());
            (void)thruster.SetEnabled(enabled);
        };
    };
    REQUIRE((fixture.SpawnAttached<BoxComponent, PhysicsThrusterComponent>(
        straight[0], straight[1],
        [](BoxComponent& box) noexcept { ConfigureBox(box, Vec3d(0.0, 0.0, FloatHeight)); },
        configureThruster(0.0, true))));
    REQUIRE((fixture.SpawnAttached<BoxComponent, PhysicsThrusterComponent>(
        turned[0], turned[1],
        [](BoxComponent& box) noexcept { ConfigureBox(box, Vec3d(SideOffset, 0.0, FloatHeight)); },
        configureThruster(QuarterTurn, true))));
    REQUIRE((fixture.SpawnAttached<BoxComponent, PhysicsThrusterComponent>(
        disabled[0], disabled[1],
        [](BoxComponent& box) noexcept {
            ConfigureBox(box, Vec3d(2.0 * SideOffset, 0.0, FloatHeight));
        },
        configureThruster(0.0, false))));
    fixture.Step(1);
    const double speed =
        ThrustStrength / static_cast<double>(MassOf(world, straight[0])) * StepSeconds;
    const Vec3d forward = VelocityOf(fixture, straight[0]);
    CHECK(NearRelative(forward.x, -speed));
    CHECK(Near(forward.y, 0.0, VelocityTolerance) && Near(forward.z, 0.0, VelocityTolerance));
    const Vec3d sideways = VelocityOf(fixture, turned[0]);
    CHECK(NearRelative(sideways.y, -speed));
    CHECK(Near(sideways.x, 0.0, VelocityTolerance));
    CHECK(Near(VelocityOf(fixture, disabled[0]).Length(), 0.0, VelocityTolerance));
    CHECK(Apply<PhysicsThrusterComponent>(
        world, straight[1], [](PhysicsThrusterComponent& thruster) noexcept {
            CHECK(!thruster.SetThrustStrength(platform::PlatformMath::Infinity<float>()));
            CHECK(thruster.ThrustStrength() == static_cast<float>(ThrustStrength));
        }));
}

// 36.2절: 부착 부모가 Primitive가 아니면(상자 → SceneComponent → thruster) 아무것도 하지 않는다.
TEST(PhysicsHelper_ThrusterNeedsPrimitiveParent) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    ObjectHandle box;
    ObjectHandle middle;
    ObjectHandle thruster;
    REQUIRE((SpawnChain<SceneComponent, PhysicsThrusterComponent>(
        fixture, box, middle, thruster,
        [](BoxComponent& value) noexcept { ConfigureBox(value, Vec3d(0.0, 0.0, FloatHeight)); },
        [](SceneComponent&) noexcept {},
        [](PhysicsThrusterComponent& value) noexcept {
            CHECK(value.SetThrustStrength(static_cast<float>(ThrustStrength)));
        })));
    fixture.Step(1);
    CHECK(Near(VelocityOf(fixture, box).Length(), 0.0, VelocityTolerance));
}

// 36.3절: 아래로 둔 스프링은 바닥에 닿아 압축되고 위로 밀어 낙하를 늦춘다. 압축은 구 반지름만큼 덜
// 내려간 거리, 정규화 값은 압축 / 쉬는 길이, 자식은 끝점으로 옮겨진다.
TEST(PhysicsHelper_SpringPushesOffFloor) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    REQUIRE(!fixture.SpawnFloor().IsNull());
    const ObjectHandle plain = fixture.SpawnShape<BoxComponent>([](BoxComponent& box) noexcept {
        ConfigureBox(box, Vec3d(SideOffset, 0.0, SpringStartHeight), true);
    });
    ObjectHandle box;
    ObjectHandle spring;
    ObjectHandle marker;
    REQUIRE((SpawnChain<PhysicsSpringComponent, SceneComponent>(
        fixture, box, spring, marker,
        [](BoxComponent& value) noexcept {
            ConfigureBox(value, Vec3d(0.0, 0.0, SpringStartHeight), true);
        },
        [](PhysicsSpringComponent& value) noexcept {
            // +X를 −Z로 돌린다(pitch −90°).
            (void)value.SetRelativeRotation(Rotator<double>(-QuarterTurn, 0.0, 0.0).ToQuaternion());
        },
        [](SceneComponent&) noexcept {})));
    REQUIRE(!plain.IsNull());
    fixture.Step(1);
    double compression = 0.0;
    Vec3d endPoint;
    CHECK(Apply<PhysicsSpringComponent>(world, spring, [&](PhysicsSpringComponent& value) noexcept {
        compression = static_cast<double>(value.SpringCompression());
        endPoint = value.GetSpringCurrentEndPoint();
        CHECK(Near(static_cast<double>(value.GetNormalizedCompressionScalar()),
                   compression / PhysicsSpringComponent::DefaultSpringLengthAtRest, 1.0e-6));
        CHECK(Near(value.GetSpringDirection().z, -1.0, 1.0e-9));
    }));
    CHECK(compression > FirstCompressionMin && compression < FirstCompressionMax);
    CHECK(Near(endPoint.z, PhysicsSpringComponent::DefaultSpringRadius, SweepTolerance));
    auto markerAt = world.With<SceneComponent>(
        marker, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    REQUIRE(markerAt);
    CHECK(Near((markerAt.Value() - endPoint).Length(), 0.0, PositionTolerance));
    fixture.Step(SpringFrames);
    CHECK(VelocityOf(fixture, box).z > VelocityOf(fixture, plain).z + SpringSlowdown);
}

// 36.3절: 닿는 것이 없으면 압축 0·끝점은 쉬는 점이다. ignoreSelf를 끄면 자기 상자 안에서 시작하는
// 쓸기가 time 0으로 닿아 압축이 쉬는 길이 전부다.
TEST(PhysicsHelper_SpringRestAndIgnoreSelf) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle springs[2];
    for (const bool ignoreSelf : {true, false}) {
        ObjectHandle box;
        ObjectHandle& spring = springs[ignoreSelf ? 0 : 1];
        const double x = ignoreSelf ? 0.0 : SideOffset;
        REQUIRE((fixture.SpawnAttached<BoxComponent, PhysicsSpringComponent>(
            box, spring,
            [x](BoxComponent& value) noexcept { ConfigureBox(value, Vec3d(x, 0.0, FloatHeight)); },
            [ignoreSelf](PhysicsSpringComponent& value) noexcept {
                value.SetIgnoreSelf(ignoreSelf);
            })));
    }

    fixture.Step(1);
    CHECK(Apply<PhysicsSpringComponent>(
        world, springs[0], [](PhysicsSpringComponent& value) noexcept {
            CHECK(value.SpringCompression() == 0.0f);
            CHECK(value.GetNormalizedCompressionScalar() == 0.0f);
            CHECK(Near((value.GetSpringCurrentEndPoint() - value.GetSpringRestingPoint()).Length(),
                       0.0, 1.0e-9));
        }));
    CHECK(Apply<PhysicsSpringComponent>(
        world, springs[1], [](PhysicsSpringComponent& value) noexcept {
            CHECK(Near(static_cast<double>(value.SpringCompression()),
                       PhysicsSpringComponent::DefaultSpringLengthAtRest, PositionTolerance));
            CHECK(value.GetNormalizedCompressionScalar() == 1.0f);
        }));
}

// 36.3절: setter는 비유한과 하한 미만을 거부하고 값을 그대로 둔다.
TEST(PhysicsHelper_SpringSetters) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    const ObjectHandle spring =
        fixture.SpawnShape<PhysicsSpringComponent>([](PhysicsSpringComponent&) noexcept {});
    REQUIRE(!spring.IsNull());
    CHECK(Apply<PhysicsSpringComponent>(
        *fixture.world, spring, [](PhysicsSpringComponent& value) noexcept {
            CHECK(value.SpringStiffness() == PhysicsSpringComponent::DefaultSpringStiffness);
            CHECK(value.SpringDamping() == PhysicsSpringComponent::DefaultSpringDamping);
            CHECK(value.SpringChannel() == CollisionChannel::WorldDynamic);
            CHECK(value.IgnoresSelf());
            CHECK(!value.SetSpringLengthAtRest(0.005f));
            CHECK(!value.SetSpringRadius(0.0f));
            CHECK(!value.SetSpringRadius(platform::PlatformMath::QuietNaN<float>()));
            CHECK(!value.SetSpringStiffness(platform::PlatformMath::Infinity<float>()));
            CHECK(!value.SetSpringDamping(platform::PlatformMath::QuietNaN<float>()));
            CHECK(value.SpringLengthAtRest() == PhysicsSpringComponent::DefaultSpringLengthAtRest);
            CHECK(value.SpringRadius() == PhysicsSpringComponent::DefaultSpringRadius);
            CHECK(value.SetSpringLengthAtRest(PhysicsSpringComponent::MinSpringLength));
            CHECK(value.SetSpringRadius(PhysicsSpringComponent::MinSpringLength));
        }));
}

// 36.4절: UE 기본값, 채널 추가(중복 없음)·제거, setter 거부.
TEST(PhysicsHelper_RadialDefaultsAndChannels) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    const ObjectHandle radial =
        fixture.SpawnShape<RadialForceComponent>([](RadialForceComponent&) noexcept {});
    REQUIRE(!radial.IsNull());
    CHECK(Apply<RadialForceComponent>(
        *fixture.world, radial, [](RadialForceComponent& value) noexcept {
            CHECK(value.Radius() == RadialForceComponent::DefaultRadius);
            CHECK(value.Falloff() == RadialFalloff::Constant);
            CHECK(value.ImpulseStrength() == RadialForceComponent::DefaultImpulseStrength);
            CHECK(value.ForceStrength() == RadialForceComponent::DefaultForceStrength);
            CHECK(!value.IsImpulseVelocityChange() && !value.IgnoresOwningActor());
            const Span<const CollisionChannel> types = value.ObjectTypesToAffect();
            REQUIRE(types.Size() == 4);
            CHECK(types[0] == CollisionChannel::Pawn && types[1] == CollisionChannel::PhysicsBody &&
                  types[2] == CollisionChannel::Vehicle &&
                  types[3] == CollisionChannel::Destructible);
            CHECK(value.AddCollisionChannelToAffect(CollisionChannel::Pawn));
            CHECK(value.ObjectTypesToAffect().Size() == 4);
            CHECK(value.AddCollisionChannelToAffect(CollisionChannel::WorldDynamic));
            CHECK(value.ObjectTypesToAffect().Size() == 5);
            value.RemoveCollisionChannelToAffect(CollisionChannel::Vehicle);
            value.RemoveCollisionChannelToAffect(CollisionChannel::Vehicle);
            CHECK(value.ObjectTypesToAffect().Size() == 4);
            CHECK(!value.SetRadius(-1.0f));
            CHECK(!value.SetRadius(platform::PlatformMath::QuietNaN<float>()));
            CHECK(!value.SetImpulseStrength(platform::PlatformMath::Infinity<float>()));
            CHECK(!value.SetForceStrength(platform::PlatformMath::QuietNaN<float>()));
            CHECK(value.Radius() == RadialForceComponent::DefaultRadius);
        }));
}

// 36.4절: FireImpulse는 반경 안 대상 채널 상자에 Linear 감쇠 속도 변화(300 × (1 − 100/200))를 주고,
// 반경 밖·대상이 아닌 채널은 그대로 둔다. 채널을 빼면 대상이 아니다.
TEST(PhysicsHelper_RadialFireImpulse) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const Vec3d origin(0.0, 0.0, FloatHeight);
    const ObjectHandle radial = SpawnRadial(fixture, origin);
    const ObjectHandle inside = SpawnTarget(fixture, origin + Vec3d(RadialDistance, 0.0, 0.0));
    const ObjectHandle outside = SpawnTarget(fixture, origin + Vec3d(OutsideDistance, 0.0, 0.0));
    const ObjectHandle other = SpawnTarget(fixture, origin + Vec3d(0.0, RadialDistance, 0.0),
                                           CollisionChannel::WorldDynamic);
    // velocityChange 거짓인 두 번째 방사 컴포넌트와 그 대상이다(감쇠 크기 / 질량).
    const Vec3d massOrigin(0.0, 4.0 * SideOffset, FloatHeight);
    const ObjectHandle byMass = SpawnRadial(fixture, massOrigin);
    const ObjectHandle massTarget =
        SpawnTarget(fixture, massOrigin + Vec3d(RadialDistance, 0.0, 0.0));
    REQUIRE(!radial.IsNull() && !inside.IsNull() && !outside.IsNull() && !other.IsNull());
    REQUIRE(!byMass.IsNull() && !massTarget.IsNull());
    CHECK(Apply<RadialForceComponent>(world, byMass, [](RadialForceComponent& value) noexcept {
        value.SetImpulseVelocityChange(false);
    }));
    Fire(world, radial);
    Fire(world, byMass);
    fixture.Step(1);
    CHECK(NearRelative(VelocityOf(fixture, massTarget).x,
                       ImpulseSpeed * (1.0 - RadialDistance / RadialRadius) /
                           static_cast<double>(MassOf(world, massTarget))));
    const Vec3d pushed = VelocityOf(fixture, inside);
    CHECK(NearRelative(pushed.x, ImpulseSpeed * (1.0 - RadialDistance / RadialRadius)));
    CHECK(Near(pushed.y, 0.0, VelocityTolerance) && Near(pushed.z, 0.0, VelocityTolerance));
    CHECK(Near(VelocityOf(fixture, outside).Length(), 0.0, VelocityTolerance));
    CHECK(Near(VelocityOf(fixture, other).Length(), 0.0, VelocityTolerance));
    // 꺼 둔 컴포넌트는 Tick 힘을 주지 않는다(속도가 그대로다).
    fixture.Step(1);
    CHECK(NearRelative(VelocityOf(fixture, inside).x, pushed.x));
    CHECK(Apply<RadialForceComponent>(world, radial, [](RadialForceComponent& value) noexcept {
        value.RemoveCollisionChannelToAffect(CollisionChannel::PhysicsBody);
        value.FireImpulse();
    }));
    fixture.Step(1);
    CHECK(NearRelative(VelocityOf(fixture, inside).x, pushed.x));
}

// 36.4절: ignoreOwningActor면 같은 Actor의 상자를 밀지 않는다.
TEST(PhysicsHelper_RadialIgnoreOwningActor) {
    for (const bool ignore : {false, true}) {
        BodyWorldFixture fixture;
        REQUIRE(StartWorld(fixture));
        ObjectHandle box;
        ObjectHandle radial;
        REQUIRE((fixture.SpawnAttached<BoxComponent, RadialForceComponent>(
            box, radial,
            [](BoxComponent& value) noexcept {
                ConfigureBox(value, Vec3d(0.0, 0.0, FloatHeight));
                (void)value.SetCollisionObjectType(CollisionChannel::PhysicsBody);
            },
            [ignore](RadialForceComponent& value) noexcept {
                (void)value.SetRelativeLocation(Vec3d(-RadialDistance, 0.0, 0.0));
                (void)value.SetRadius(static_cast<float>(RadialRadius));
                (void)value.SetImpulseStrength(static_cast<float>(ImpulseSpeed));
                value.SetImpulseVelocityChange(true);
                value.SetIgnoreOwningActor(ignore);
                (void)value.SetEnabled(false);
            })));
        Fire(*fixture.world, radial);
        fixture.Step(1);
        CHECK(Near(VelocityOf(fixture, box).x, ignore ? 0.0 : ImpulseSpeed, VelocityTolerance));
    }
}

// 36.4절: 켜진 컴포넌트는 Tick마다 지속 힘을 주고 꺼지면 주지 않는다.
TEST(PhysicsHelper_RadialForceWhileEnabled) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    const Vec3d origin(0.0, 0.0, FloatHeight);
    const Vec3d far(0.0, 4.0 * SideOffset, FloatHeight);
    const ObjectHandle enabled = SpawnRadial(fixture, origin, true);
    const ObjectHandle disabled = SpawnRadial(fixture, far, false);
    for (const ObjectHandle radial : {enabled, disabled}) {
        CHECK(Apply<RadialForceComponent>(*fixture.world, radial,
                                          [](RadialForceComponent& value) noexcept {
                                              CHECK(value.SetForceStrength(SteadyForce));
                                          }));
    }

    const ObjectHandle pushed = SpawnTarget(fixture, origin + Vec3d(RadialDistance, 0.0, 0.0));
    const ObjectHandle still = SpawnTarget(fixture, far + Vec3d(RadialDistance, 0.0, 0.0));
    REQUIRE(!enabled.IsNull() && !disabled.IsNull() && !pushed.IsNull() && !still.IsNull());
    fixture.Step(1);
    // Linear 감쇠 힘 × (1 − 100/200)을 질량으로 나눈 가속의 한 스텝이다.
    const double expected = static_cast<double>(SteadyForce) *
                            (1.0 - RadialDistance / RadialRadius) /
                            static_cast<double>(MassOf(*fixture.world, pushed)) * StepSeconds;
    CHECK(NearRelative(VelocityOf(fixture, pushed).x, expected));
    CHECK(Near(VelocityOf(fixture, still).Length(), 0.0, VelocityTolerance));
}

} // namespace physics_helper_component_tests_file
