#include "CharacterMovementTestSupport.h"

#include <World/Movement/IRootMotionProvider.generated.h>
#include <WorldTestFixtures/RootMotionFixture.generated.h>
#include <WorldTestFixtures/RootMotionFixture.h>
#include <WorldTestFixtures/RootMotionModifierFixture.generated.h>
#include <WorldTestFixtures/RootMotionModifierFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#include <Base/InitializerList.h>

// 애니메이션 root motion으로 움직이는 캐릭터의 시험이다(Docs/Design/EngineRuntime 35.16절).
// 움직임은 애니메이션 대신 RootMotionFixture가 준다.
using namespace rocks;
namespace gameplay_character_movement_root_motion_tests_file {

using namespace character_movement_test_support;
using world_fixture::RootMotionFixture;
using world_fixture::RootMotionModifierFixture;

constexpr float Speed = 300.0f;
constexpr int Frames = 30;
constexpr double Seconds = Frames * FrameSeconds;
constexpr double Distance = static_cast<double>(Speed) * Seconds;
// float로 받은 움직임을 double 위치에 더한 오차(cm)다.
constexpr double MotionTolerance = 1.0e-2;
constexpr double HighAbove = 5000.0;

// 파괴될 때의 자리와 속도를 적는다.
class LastStateRecorder final : public Component {
    ROCKS_NATIVE_TYPE(LastStateRecorder, Component, 0x2ad7c5f1e0934b68ull, 0xb3168e4f97dc2a05ull)

public:
    explicit LastStateRecorder(Allocator& allocator) noexcept : Component(allocator) {
    }

    void OnDestroy(EndPlayReason) noexcept override {
        *location = LocationOf(GetWorld(), GetOwner());
        *velocity = VelocityOf(GetWorld(), movement);
    }

    Vec3d* location = nullptr;
    Vec3d* velocity = nullptr;
    ObjectHandle movement;
};

struct Rig {
    explicit Rig(bool withPhysics) noexcept : fixture(withPhysics) {
        fixture.config.registerModuleTypes = [](ModuleRegistration& modules) noexcept {
            return generated::WorldTestFixtures::RegisterModuleTypes(modules);
        };
        fixture.config.registerTypes = [](TypeRegistry& types) noexcept {
            auto registered = RegisterTestTypes(types);
            if (!registered) {
                return registered;
            }

            auto recorder = RegisterNativeClass<LastStateRecorder>(types);
            return recorder ? Result<void>::Success() : Result<void>::Failure(recorder.Error());
        };
    }

    // 캐릭터를 놓는다. 물리가 있으면 바닥에 세운다.
    bool Start(bool onFloor) noexcept {
        if (!fixture.Start() || (onFloor && fixture.Floor().IsNull()) ||
            !fixture.SpawnCharacter(Vec3d(0.0, 0.0, onFloor ? StandHeight : HighAbove), character,
                                    movement)) {
            return false;
        }

        if (onFloor) {
            fixture.Frames(2);
        }

        origin = Location();
        return !onFloor || Mode() == MovementMode::Walking;
    }

    World& Current() noexcept {
        return fixture.Current();
    }

    // capsule에 붙인 fixture다. yaw는 capsule에서 본 방향이다.
    ObjectHandle AddMotion(const Vec3& velocity, double yaw = 0.0, bool attach = true) noexcept {
        World& world = Current();
        auto added = world.AddComponent<RootMotionFixture>(character);
        if (!added) {
            return {};
        }

        auto root = world.With<Actor>(character,
                                      [](Actor& actor) noexcept { return actor.RootComponent(); });
        const bool placed =
            root && world
                        .With<RootMotionFixture>(
                            added.Value(),
                            [&](RootMotionFixture& motion) noexcept -> Result<void> {
                                motion.velocity = velocity;
                                if (attach) {
                                    if (auto attached = motion.AttachTo(root.Value()); !attached) {
                                        return attached;
                                    }
                                }

                                return motion.SetRelativeRotation(
                                    Rotator<double>(0.0, yaw, 0.0).ToQuaternion());
                            })
                        .IsOk();
        return placed ? added.Value() : ObjectHandle{};
    }

    template <class Call>
    bool Motion(ObjectHandle component, Call&& call) noexcept {
        return Current()
            .With<RootMotionFixture>(component,
                                     [&](RootMotionFixture& motion) noexcept { call(motion); })
            .IsOk();
    }

    ObjectHandle AddModifier(const Vec3& added = {}) noexcept {
        auto made = Current().AddComponent<RootMotionModifierFixture>(character);
        if (!made || !Modifier(made.Value(), [&](RootMotionModifierFixture& value) noexcept {
                value.added = added;
            })) {
            return {};
        }

        return made.Value();
    }

    template <class Call>
    bool Modifier(ObjectHandle component, Call&& call) noexcept {
        return Current()
            .With<RootMotionModifierFixture>(
                component, [&](RootMotionModifierFixture& modifier) noexcept { call(modifier); })
            .IsOk();
    }

    template <class Call>
    bool Settings(Call&& call) noexcept {
        bool set = false;
        return WithMovement(Current(), movement,
                            [&](CharacterMovementComponent& value) noexcept {
                                CharacterMovementSettings settings = value.Settings();
                                call(settings);
                                set = value.SetSettings(settings).IsOk();
                            }) &&
               set;
    }

    void SetMode(MovementMode mode) noexcept {
        CHECK(WithMovement(Current(), movement, [&](CharacterMovementComponent& value) noexcept {
            value.SetMovementMode(mode);
        }));
    }

    bool SetVelocity(const Vec3d& velocity) noexcept {
        bool set = false;
        return WithMovement(Current(), movement,
                            [&](CharacterMovementComponent& value) noexcept {
                                set = value.SetVelocity(velocity).IsOk();
                            }) &&
               set;
    }

    void RunWithInput(int count, const Vec3d& input) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            Push(Current(), character, input);
            fixture.Frames(1);
        }
    }

    MovementMode Mode() noexcept {
        return ModeOf(Current(), movement);
    }

    Vec3d Location() noexcept {
        return LocationOf(Current(), character);
    }

    Vec3d Moved() noexcept {
        return Location() - origin;
    }

    Vec3d Velocity() noexcept {
        return VelocityOf(Current(), movement);
    }

    Fixture fixture;
    ObjectHandle character;
    ObjectHandle movement;
    Vec3d origin;
};

// 걷는 동안 메시 방향의 속도로 움직이고 입력은 쓰지 않는다. 시간은 프레임마다 한 번만 흐른다.
TEST(CharacterMovementRootMotion_Walks) {
    Rig rig(true);
    REQUIRE(rig.Start(true));
    // 메시가 capsule에서 90도 돌아가 있어 component +X는 World +Y다.
    const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f), 90.0);
    REQUIRE(!motion.IsNull());
    rig.RunWithInput(Frames, Vec3d(1.0, 0.0, 0.0));
    CHECK(rig.Mode() == MovementMode::Walking);
    CHECK(NearVector(rig.Moved(), Vec3d(0.0, Distance, 0.0), MotionTolerance));
    CHECK(NearVector(rig.Velocity(), Vec3d(0.0, Speed, 0.0), MotionTolerance));
    CHECK(rig.Motion(motion, [](RootMotionFixture& value) noexcept {
        CHECK(value.advances == static_cast<uint32>(Frames) &&
              Near(value.advancedSeconds, Seconds, Tolerance));
        CHECK(value.ticks >= static_cast<uint32>(Frames) - 1 &&
              value.advancesAtTick == value.advances);
    }));
    // 이동하는 동안에만 참이다.
    CHECK(WithMovement(rig.Current(), rig.movement, [](CharacterMovementComponent& value) noexcept {
        CHECK(!value.HasRootMotion());
    }));

    // 재생이 끝나면 다시 입력으로 움직인다.
    REQUIRE(rig.Motion(motion, [](RootMotionFixture& value) noexcept { value.isPlaying = false; }));
    rig.origin = rig.Location();
    rig.RunWithInput(Frames, Vec3d(1.0, 0.0, 0.0));
    CHECK(rig.Moved().x > 50.0);
    CHECK(rig.Motion(motion, [](RootMotionFixture& value) noexcept {
        CHECK(value.advances == static_cast<uint32>(Frames));
    }));
}

// 재생 중이어도 움직임이 없는 프레임에는 입력으로 움직인다.
TEST(CharacterMovementRootMotion_WithoutMotionUsesInput) {
    Rig rig(true);
    REQUIRE(rig.Start(true));
    const ObjectHandle motion = rig.AddMotion(Vec3(0.0f, Speed, 0.0f));
    REQUIRE(!motion.IsNull() &&
            rig.Motion(motion, [](RootMotionFixture& value) noexcept { value.moves = false; }));
    rig.RunWithInput(Frames, Vec3d(1.0, 0.0, 0.0));
    CHECK(rig.Moved().x > 50.0 && Near(rig.Moved().y, 0.0, MotionTolerance));
    CHECK(rig.Motion(motion, [](RootMotionFixture& value) noexcept {
        CHECK(value.advances == static_cast<uint32>(Frames));
    }));
}

// 배율은 이동에만 곱한다. 진행하는 동안 바꾼 배율은 다음 이동부터 쓴다.
TEST(CharacterMovementRootMotion_TranslationScale) {
    Rig rig(true);
    REQUIRE(rig.Start(true));
    const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
    REQUIRE(!motion.IsNull());
    Character* target = nullptr;
    REQUIRE(rig.Current().With<Character>(rig.character, [&](Character& value) noexcept {
        target = &value;
        CHECK(value.RootMotionTranslationScale() == 1.0 && value.IsPlayingRootMotion() &&
              value.ConsumesRootMotion());
        CHECK(value.SetRootMotionTranslationScale(2.0));
        CHECK(!value.SetRootMotionTranslationScale(platform::PlatformMath::Infinity<double>()));
        CHECK(value.RootMotionTranslationScale() == 2.0);
    }));
    rig.fixture.Frames(Frames);
    CHECK(NearVector(rig.Moved(), Vec3d(2.0 * Distance, 0.0, 0.0), 2.0 * MotionTolerance));

    REQUIRE(rig.Motion(motion, [&](RootMotionFixture& value) noexcept {
        value.hookUser = target;
        value.hook = [](void* user) noexcept {
            CHECK(static_cast<Character*>(user)->SetRootMotionTranslationScale(1.0));
        };
    }));
    rig.origin = rig.Location();
    rig.fixture.Frames(1);
    CHECK(Near(rig.Moved().x, 2.0 * static_cast<double>(Speed) * FrameSeconds, MotionTolerance));
    rig.origin = rig.Location();
    rig.fixture.Frames(1);
    CHECK(Near(rig.Moved().x, static_cast<double>(Speed) * FrameSeconds, MotionTolerance));
}

// 떨어지는 중에는 수평만 root motion이고 중력은 그대로다. 공중 조작은 없다.
TEST(CharacterMovementRootMotion_FallingKeepsGravity) {
    Rig rig(false);
    REQUIRE(rig.Start(false));
    REQUIRE(rig.Mode() == MovementMode::Falling);
    REQUIRE(!rig.AddMotion(Vec3(Speed, 0.0f, 900.0f)).IsNull());
    rig.RunWithInput(Frames, Vec3d(0.0, 1.0, 0.0));
    CHECK(rig.Mode() == MovementMode::Falling);
    CHECK(NearVector(rig.Velocity(), Vec3d(Speed, 0.0, GravityZ * Seconds), MotionTolerance));
    CHECK(NearVector(rig.Moved(), Vec3d(Distance, 0.0, 0.5 * GravityZ * Seconds * Seconds),
                     MotionTolerance));
}

// 날 때는 위로도 움직이고 마찰로 느려지지 않는다.
TEST(CharacterMovementRootMotion_Flies) {
    Rig rig(false);
    REQUIRE(rig.Start(false));
    rig.SetMode(MovementMode::Flying);
    REQUIRE(!rig.AddMotion(Vec3(Speed, 0.0f, Speed)).IsNull());
    rig.fixture.Frames(Frames);
    CHECK(NearVector(rig.Moved(), Vec3d(Distance, 0.0, Distance), MotionTolerance));
    CHECK(NearVector(rig.Velocity(), Vec3d(Speed, 0.0, Speed), MotionTolerance));
}

// 헤엄칠 때는 부력과 물의 마찰이 속도를 바꾸지 않는다.
TEST(CharacterMovementRootMotion_Swims) {
    Rig rig(true);
    REQUIRE(rig.Start(false));
    VolumeDesc pool;
    pool.center = Vec3d(0.0, 0.0, HighAbove);
    pool.halfExtent = Vec3d(1000.0, 1000.0, 1000.0);
    pool.water = true;
    REQUIRE(!SpawnVolume(rig.Current(), pool).IsNull());
    rig.fixture.Frames(2);
    REQUIRE(rig.Mode() == MovementMode::Swimming);
    // 위 속도는 물 밖으로 튀지 않게 줄이는 한계(maxSwimSpeed의 1/3)보다 크다.
    REQUIRE(!rig.AddMotion(Vec3(0.0f, Speed, Speed)).IsNull());
    rig.origin = rig.Location();
    rig.fixture.Frames(Frames);
    CHECK(rig.Mode() == MovementMode::Swimming);
    CHECK(NearVector(rig.Moved(), Vec3d(0.0, Distance, Distance), MotionTolerance));
    CHECK(NearVector(rig.Velocity(), Vec3d(0.0, Speed, Speed), MotionTolerance));
}

// 벽에 막히면 벽을 따라서만 움직이고 속도는 root motion의 속도 그대로다.
TEST(CharacterMovementRootMotion_BlockedByWall) {
    constexpr double WallFace = 60.0;
    constexpr double ContactSlack = 1.0;
    Rig rig(true);
    REQUIRE(rig.Start(true));
    REQUIRE(!rig.fixture.Block(Vec3d(WallFace + 50.0, 0.0, 500.0), Vec3d(50.0, 2000.0, 500.0))
                 .IsNull());
    REQUIRE(!rig.AddMotion(Vec3(Speed, Speed, 0.0f)).IsNull());
    rig.fixture.Frames(Frames);
    CHECK(Near(rig.Location().x, WallFace - static_cast<double>(Character::DefaultCapsuleRadius),
               ContactSlack));
    CHECK(rig.Moved().y > Distance * 0.9);
    CHECK(NearVector(rig.Velocity(), Vec3d(Speed, Speed, 0.0), MotionTolerance));
}

// 떨어지다 벽에 부딪혀도 수평 속도는 root motion의 것이다. 벽을 따라 계속 간다.
TEST(CharacterMovementRootMotion_FallingAlongWall) {
    constexpr double WallFace = 60.0;
    constexpr double ContactSlack = 1.0;
    Rig rig(true);
    REQUIRE(rig.Start(false));
    REQUIRE(rig.Mode() == MovementMode::Falling);
    REQUIRE(!rig.fixture.Block(Vec3d(WallFace + 50.0, 0.0, HighAbove), Vec3d(50.0, 2000.0, 1000.0))
                 .IsNull());
    REQUIRE(!rig.AddMotion(Vec3(Speed, Speed, 0.0f)).IsNull());
    rig.fixture.Frames(Frames);
    CHECK(rig.Mode() == MovementMode::Falling);
    CHECK(Near(rig.Location().x, WallFace - static_cast<double>(Character::DefaultCapsuleRadius),
               ContactSlack));
    CHECK(rig.Moved().y > Distance * 0.9);
    CHECK(Near(rig.Velocity().x, Speed, MotionTolerance) &&
          Near(rig.Velocity().y, Speed, MotionTolerance) && rig.Velocity().z < 0.0);
}

// 뛰어올라 착지하는 프레임에도 수평으로 간 거리는 그대로다.
TEST(CharacterMovementRootMotion_Lands) {
    constexpr double JumpSpeed = 200.0;
    constexpr double LandingSlack = 1.0;
    Rig rig(true);
    REQUIRE(rig.Start(true));
    rig.SetMode(MovementMode::Falling);
    REQUIRE(rig.SetVelocity(Vec3d(0.0, 0.0, JumpSpeed)));
    REQUIRE(!rig.AddMotion(Vec3(Speed, 0.0f, 0.0f)).IsNull());
    rig.fixture.Frames(1);
    REQUIRE(rig.Mode() == MovementMode::Falling);
    rig.fixture.Frames(Frames - 1);
    CHECK(rig.Mode() == MovementMode::Walking);
    CHECK(NearVector(rig.Moved(), Vec3d(Distance, 0.0, 0.0), LandingSlack));
    CHECK(NearVector(rig.Velocity(), Vec3d(Speed, 0.0, 0.0), MotionTolerance));
}

// component의 scale은 움직인 거리에 곱해진다.
TEST(CharacterMovementRootMotion_ComponentScale) {
    constexpr double Scale = 2.0;
    Rig rig(true);
    REQUIRE(rig.Start(true));
    const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
    REQUIRE(!motion.IsNull() && rig.Motion(motion, [&](RootMotionFixture& value) noexcept {
        CHECK(value.SetRelativeScale(Vec3d(Scale, Scale, Scale)).IsOk());
    }));
    rig.fixture.Frames(Frames);
    CHECK(NearVector(rig.Moved(), Vec3d(Scale * Distance, 0.0, 0.0), Scale * MotionTolerance));
}

// 이동을 여러 단계로 나눠도 애니메이션은 한 번 진행하고 거리가 같다.
TEST(CharacterMovementRootMotion_Substeps) {
    // 가장 작은 단계 설정이다. 한 프레임(1/60초)이 두 단계가 된다.
    constexpr double SmallestStep = 0.0166;
    Rig rig(true);
    REQUIRE(rig.Start(true));
    REQUIRE(rig.Settings([](CharacterMovementSettings& settings) noexcept {
        settings.maxSimulationTimeStep = SmallestStep;
    }));
    const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
    REQUIRE(!motion.IsNull());
    rig.fixture.Frames(Frames);
    CHECK(NearVector(rig.Moved(), Vec3d(Distance, 0.0, 0.0), MotionTolerance));
    CHECK(rig.Motion(motion, [](RootMotionFixture& value) noexcept {
        CHECK(value.advances == static_cast<uint32>(Frames));
    }));
}

// 회전은 이동 뒤에 capsule에 더한다. 이동 방향으로 도는 설정은 켜야 함께 돈다.
TEST(CharacterMovementRootMotion_Rotation) {
    constexpr double DegreesPerFrame = 1.0;
    constexpr double AngleTolerance = 1.0e-2;
    for (const bool allowsPhysicsRotation : {false, true}) {
        Rig rig(true);
        REQUIRE(rig.Start(true));
        REQUIRE(rig.Settings([&](CharacterMovementSettings& settings) noexcept {
            settings.orientRotationToMovement = true;
            settings.allowPhysicsRotationDuringRootMotion = allowsPhysicsRotation;
        }));
        REQUIRE(rig.Current().With<Pawn>(rig.character, [](Pawn& value) noexcept {
            value.SetUseControllerRotation(false, false, false);
        }));
        const ObjectHandle motion = rig.AddMotion(Vec3());
        REQUIRE(!motion.IsNull() && rig.Motion(motion, [](RootMotionFixture& value) noexcept {
            value.turn = Quat::FromUnitAxisAngle(
                Vec3(0.0f, 0.0f, 1.0f),
                static_cast<float>(math::DegreesToRadians(DegreesPerFrame)));
        }));
        // 입력은 −Y(yaw −90)다.
        rig.RunWithInput(Frames, Vec3d(0.0, -1.0, 0.0));
        const double yaw = YawOf(rig.Current(), rig.character);
        if (allowsPhysicsRotation) {
            // −90도까지 돈 뒤에도 매 프레임 애니메이션의 회전을 더한다.
            CHECK(Near(yaw, DegreesPerFrame - 90.0, AngleTolerance));
        } else {
            CHECK(Near(yaw, Frames * DegreesPerFrame, AngleTolerance));
        }

        CHECK(NearVector(rig.Moved(), Vec3d(), MotionTolerance));
    }
}

// Controller가 없어도 재생하는 동안은 이동을 실행한다.
TEST(CharacterMovementRootMotion_WithoutController) {
    Rig rig(true);
    REQUIRE(rig.Start(true));
    REQUIRE(rig.Current().With<Controller>(rig.fixture.controller,
                                           [](Controller& value) noexcept { value.UnPossess(); }));
    rig.SetMode(MovementMode::Walking);
    rig.fixture.Frames(1);
    const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
    REQUIRE(!motion.IsNull());
    rig.origin = rig.Location();
    rig.fixture.Frames(Frames);
    CHECK(NearVector(rig.Moved(), Vec3d(Distance, 0.0, 0.0), MotionTolerance));
    REQUIRE(rig.Motion(motion, [](RootMotionFixture& value) noexcept { value.isPlaying = false; }));
    rig.origin = rig.Location();
    rig.fixture.Frames(Frames);
    CHECK(NearVector(rig.Moved(), Vec3d(), MotionTolerance));
}

// 이동 모드가 None이거나 물리가 움직이면 시간만 진행하고 움직이지 않는다.
TEST(CharacterMovementRootMotion_DiscardsWhenImmobile) {
    Rig rig(true);
    REQUIRE(rig.Start(true));
    const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
    REQUIRE(!motion.IsNull());
    rig.SetMode(MovementMode::None);
    rig.fixture.Frames(Frames);
    CHECK(NearVector(rig.Moved(), Vec3d(), Tolerance));
    CHECK(rig.Motion(motion, [](RootMotionFixture& value) noexcept {
        CHECK(value.advances == static_cast<uint32>(Frames));
        value.advances = 0;
    }));

    rig.SetMode(MovementMode::Walking);
    auto root = rig.Current().With<Actor>(
        rig.character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root && rig.Current().With<PrimitiveComponent>(root.Value(),
                                                           [](PrimitiveComponent& value) noexcept {
                                                               value.SetSimulatePhysics(true);
                                                           }));
    rig.fixture.Frames(Frames);
    CHECK(Near(rig.Moved().x, 0.0, 1.0));
    CHECK(rig.Motion(motion, [](RootMotionFixture& value) noexcept {
        CHECK(value.advances == static_cast<uint32>(Frames));
    }));
}

// 진행하는 동안 이벤트 처리기가 Character를 파괴해도 이동은 거기서 멈춘다.
TEST(CharacterMovementRootMotion_DestroyedWhileAdvancing) {
    Rig rig(true);
    REQUIRE(rig.Start(true));
    const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
    REQUIRE(!motion.IsNull() && rig.Motion(motion, [&](RootMotionFixture& value) noexcept {
        value.hookUser = &rig;
        value.hook = [](void* user) noexcept {
            Rig& target = *static_cast<Rig*>(user);
            CHECK(target.Current().DestroyActor(target.character));
        };
    }));
    rig.fixture.Frames(3);
    CHECK(!rig.Current().With<Character>(rig.character, [](Character&) noexcept {}));
}

// 이동보다 먼저 Tick하던 컴포넌트도 움직임을 가져간 뒤로는 이동 뒤에 Tick한다. 바뀌면 새
// 컴포넌트에 걸고 앞의 것은 원래 순서로 돌아간다.
TEST(CharacterMovementRootMotion_TicksAfterMovement) {
    Rig rig(true);
    REQUIRE(rig.Start(true));
    const ObjectHandle first = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f), 0.0, false);
    const ObjectHandle second = rig.AddMotion(Vec3(0.0f, Speed, 0.0f), 0.0, false);
    REQUIRE(!first.IsNull() && !second.IsNull());
    constexpr int32 BeforeMovement = -1;
    REQUIRE(rig.Current().SetTickPriority(first, BeforeMovement) &&
            rig.Current().SetTickPriority(second, BeforeMovement));
    const auto runsAfterMovement = [&](ObjectHandle component) noexcept {
        bool isAfter = false;
        return rig.Motion(component, [&](RootMotionFixture& value) noexcept {
            isAfter = value.advances > 0 && value.advancesAtTick == value.advances;
        }) && isAfter;
    };
    rig.fixture.Frames(3);
    // 목록에서 앞의 것만 움직인다.
    CHECK(runsAfterMovement(first) && rig.Moved().x > 0.0 &&
          Near(rig.Moved().y, 0.0, MotionTolerance));
    CHECK(
        rig.Motion(second, [](RootMotionFixture& value) noexcept { CHECK(value.advances == 0); }));

    // 이동이 둘째를 진행할 때 첫째가 Tick한 횟수다.
    struct Order {
        const RootMotionFixture* first = nullptr;
        uint32 firstTicks = 0;
    } order;
    REQUIRE(rig.Motion(first, [&](RootMotionFixture& value) noexcept {
        value.isPlaying = false;
        order.first = &value;
    }));
    REQUIRE(rig.Motion(second, [&](RootMotionFixture& value) noexcept {
        value.hookUser = &order;
        value.hook = [](void* user) noexcept {
            Order& seen = *static_cast<Order*>(user);
            seen.firstTicks = seen.first->ticks;
        };
    }));
    rig.fixture.Frames(3);
    CHECK(runsAfterMovement(second) && rig.Moved().y > 0.0);
    CHECK(order.firstTicks > 0 && order.firstTicks == order.first->ticks);
}

// 수정자는 World 공간으로 바꾸기 전의 움직임과 이동의 사정을 받고, 고친 값이 캐릭터를 움직인다.
TEST(CharacterMovementRootMotion_Modifier) {
    struct Case {
        MovementMode mode;
        bool appliesHeight;
    };
    for (const Case& tested :
         {Case{MovementMode::Walking, false}, Case{MovementMode::Falling, false},
          Case{MovementMode::Flying, true}}) {
        const bool onFloor = tested.mode == MovementMode::Walking;
        Rig rig(onFloor);
        REQUIRE(rig.Start(onFloor));
        rig.SetMode(tested.mode);
        // 메시는 capsule에서 90도 돌아 있다. component의 +X는 World의 +Y, -Y는 +X다.
        const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f), 90.0);
        const float step = Speed * static_cast<float>(FrameSeconds);
        const ObjectHandle modifier = rig.AddModifier(Vec3(0.0f, -step, 0.0f));
        REQUIRE(!motion.IsNull() && !modifier.IsNull());
        REQUIRE(rig.Current().With<Character>(rig.character, [](Character& value) noexcept {
            CHECK(value.SetRootMotionTranslationScale(3.0));
        }));
        rig.origin = rig.Location();
        rig.fixture.Frames(Frames);
        // 배율은 수정자의 일이라 이동이 곱하지 않는다.
        CHECK(Near(rig.Moved().x, Distance, MotionTolerance) &&
              Near(rig.Moved().y, Distance, MotionTolerance));
        CHECK(rig.Modifier(modifier, [&](RootMotionModifierFixture& value) noexcept {
            const RootMotionModifierContext& seen = value.lastContext;
            CHECK(value.calls == static_cast<uint32>(Frames));
            CHECK(
                NearVector(Vec3d(value.lastMotion.translation), Vec3d(step, 0.0, 0.0), Tolerance));
            CHECK(seen.provider == motion && Near(seen.deltaSeconds, FrameSeconds, Tolerance) &&
                  seen.translationScale == 3.0);
            CHECK(NearVector(seen.up, Vec3d(0.0, 0.0, 1.0), Tolerance) &&
                  seen.appliesHeight == tested.appliesHeight);
        }));
    }
}

// 높이의 방향은 캐릭터의 중력 반대쪽이다.
TEST(CharacterMovementRootMotion_ModifierUp) {
    Rig rig(false);
    REQUIRE(rig.Start(false));
    rig.SetMode(MovementMode::Flying);
    REQUIRE(!rig.AddMotion(Vec3(Speed, 0.0f, 0.0f)).IsNull());
    const ObjectHandle modifier = rig.AddModifier();
    REQUIRE(!modifier.IsNull());
    REQUIRE(
        WithMovement(rig.Current(), rig.movement, [](CharacterMovementComponent& value) noexcept {
            CHECK(value.SetGravityDirection(Vec3d(0.0, 1.0, 0.0)));
        }));
    rig.fixture.Frames(1);
    CHECK(rig.Modifier(modifier, [](RootMotionModifierFixture& value) noexcept {
        CHECK(value.calls == 1 &&
              NearVector(value.lastContext.up, Vec3d(0.0, -1.0, 0.0), Tolerance));
    }));
}

// 움직임이 없거나 버리는 프레임에는 수정자를 부르지 않는다.
TEST(CharacterMovementRootMotion_ModifierNotCalled) {
    Rig rig(true);
    REQUIRE(rig.Start(true));
    const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
    const ObjectHandle modifier = rig.AddModifier(Vec3(1.0f, 0.0f, 0.0f));
    REQUIRE(!motion.IsNull() && !modifier.IsNull());
    const auto calls = [&] {
        uint32 count = 0;
        CHECK(rig.Modifier(
            modifier, [&](RootMotionModifierFixture& value) noexcept { count = value.calls; }));
        return count;
    };
    REQUIRE(rig.Motion(motion, [](RootMotionFixture& value) noexcept { value.moves = false; }));
    rig.fixture.Frames(2);
    CHECK(calls() == 0);
    REQUIRE(rig.Motion(motion, [](RootMotionFixture& value) noexcept {
        value.moves = true;
        value.isPlaying = false;
    }));
    rig.fixture.Frames(2);
    CHECK(calls() == 0);
    REQUIRE(rig.Motion(motion, [](RootMotionFixture& value) noexcept { value.isPlaying = true; }));
    rig.SetMode(MovementMode::None);
    rig.fixture.Frames(2);
    CHECK(calls() == 0 && NearVector(rig.Moved(), Vec3d(), Tolerance));
    rig.SetMode(MovementMode::Walking);
    rig.fixture.Frames(2);
    CHECK(calls() == 2);
    auto root = rig.Current().With<Actor>(
        rig.character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root && rig.Current().With<PrimitiveComponent>(root.Value(),
                                                           [](PrimitiveComponent& value) noexcept {
                                                               value.SetSimulatePhysics(true);
                                                           }));
    rig.fixture.Frames(2);
    CHECK(calls() == 2);
}

// 헤엄칠 때와 게임이 정한 모드에서는 높이도 쓰고, 내비 위를 걸을 때는 쓰지 않는다.
TEST(CharacterMovementRootMotion_ModifierOtherModes) {
    struct Case {
        MovementMode mode;
        bool appliesHeight;
    };
    for (const Case& tested :
         {Case{MovementMode::NavWalking, false}, Case{MovementMode::Swimming, true},
          Case{MovementMode::Custom, true}}) {
        const bool onFloor = tested.mode == MovementMode::NavWalking;
        Rig rig(true);
        REQUIRE(rig.Start(onFloor));
        REQUIRE(!rig.AddMotion(Vec3(Speed, 0.0f, 0.0f)).IsNull());
        const ObjectHandle modifier = rig.AddModifier();
        REQUIRE(!modifier.IsNull());
        if (tested.mode == MovementMode::Swimming) {
            VolumeDesc pool;
            pool.center = Vec3d(0.0, 0.0, HighAbove);
            pool.halfExtent = Vec3d(1000.0, 1000.0, 1000.0);
            pool.water = true;
            REQUIRE(!SpawnVolume(rig.Current(), pool).IsNull());
            rig.fixture.Frames(2);
            REQUIRE(rig.Mode() == MovementMode::Swimming);
        } else {
            rig.SetMode(tested.mode);
        }

        rig.fixture.Frames(1);
        CHECK(rig.Modifier(modifier, [&](RootMotionModifierFixture& value) noexcept {
            CHECK(value.calls > 0 && value.lastContext.appliesHeight == tested.appliesHeight);
        }));
    }
}

// 진행하거나 고치는 동안 처리기가 이동을 멈추거나 물리에 넘기면 움직임을 버린다. 그 뒤의
// 프레임에도 수정자를 부르지 않는다.
TEST(CharacterMovementRootMotion_ImmobileInHandler) {
    enum class Change : uint8 {
        ModeNone,
        Simulate
    };
    struct Target {
        Rig* rig;
        Change change;
    };
    const auto stop = [](void* user) noexcept {
        const Target& own = *static_cast<Target*>(user);
        World& world = own.rig->Current();
        if (own.change == Change::ModeNone) {
            own.rig->SetMode(MovementMode::None);
            return;
        }

        auto root = world.With<Actor>(own.rig->character,
                                      [](Actor& actor) noexcept { return actor.RootComponent(); });
        CHECK(root &&
              world.With<PrimitiveComponent>(root.Value(), [](PrimitiveComponent& value) noexcept {
                  value.SetSimulatePhysics(true);
              }));
    };
    for (const Change change : {Change::ModeNone, Change::Simulate}) {
        for (const bool whileAdvancing : {true, false}) {
            Rig rig(true);
            REQUIRE(rig.Start(true));
            const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
            const ObjectHandle modifier = rig.AddModifier();
            Target target{&rig, change};
            REQUIRE(!motion.IsNull() && !modifier.IsNull());
            REQUIRE(rig.Motion(motion, [&](RootMotionFixture& value) noexcept {
                value.turn = Quat::FromUnitAxisAngle(Vec3(0.0f, 0.0f, 1.0f), 0.5f);
                value.hookUser = &target;
                value.hook = whileAdvancing ? +stop : nullptr;
            }));
            REQUIRE(rig.Modifier(modifier, [&](RootMotionModifierFixture& value) noexcept {
                value.hookUser = &target;
                value.hook = whileAdvancing ? nullptr : +stop;
            }));
            rig.fixture.Frames(3);
            CHECK(Near(rig.Moved().x, 0.0, 1.0));
            CHECK(Near(YawOf(rig.Current(), rig.character), 0.0, 1.0));
            if (change == Change::ModeNone) {
                CHECK(NearVector(rig.Velocity(), Vec3d(), Tolerance));
            }

            CHECK(rig.Modifier(modifier, [&](RootMotionModifierFixture& value) noexcept {
                CHECK(value.calls == (whileAdvancing ? 0u : 1u));
            }));
        }
    }
}

// 고치는 동안 게임의 처리기가 Character를 파괴하면 이동은 거기서 멈춘다. 재생을 멈추면 이미 받은
// 움직임까지만 간다.
TEST(CharacterMovementRootMotion_ModifierHandler) {
    for (const bool destroys : {true, false}) {
        Rig rig(true);
        REQUIRE(rig.Start(true));
        const ObjectHandle motion = rig.AddMotion(Vec3(Speed, 0.0f, 0.0f));
        const ObjectHandle modifier = rig.AddModifier();
        struct Target {
            Rig* rig;
            ObjectHandle motion;
            bool destroys;
        } target{&rig, motion, destroys};
        REQUIRE(!motion.IsNull() &&
                rig.Modifier(modifier, [&](RootMotionModifierFixture& value) noexcept {
                    value.hookUser = &target;
                    value.hook = [](void* user) noexcept {
                        const Target& own = *static_cast<Target*>(user);
                        if (own.destroys) {
                            CHECK(own.rig->Current().DestroyActor(own.rig->character));
                            return;
                        }

                        CHECK(own.rig->Motion(own.motion, [](RootMotionFixture& value) noexcept {
                            value.isPlaying = false;
                        }));
                    };
                }));
        Vec3d lastLocation(-1.0, -1.0, -1.0);
        Vec3d lastVelocity(-1.0, -1.0, -1.0);
        World& world = rig.Current();
        auto recorder = world.AddComponent<LastStateRecorder>(rig.character);
        REQUIRE(recorder && world.With<LastStateRecorder>(recorder.Value(),
                                                          [&](LastStateRecorder& value) noexcept {
                                                              value.location = &lastLocation;
                                                              value.velocity = &lastVelocity;
                                                              value.movement = rig.movement;
                                                          }));
        // 멈춘 뒤에는 남은 속도로 미끄러지므로 한 프레임만 본다.
        rig.fixture.Frames(destroys ? 3 : 1);
        if (destroys) {
            CHECK(!world.With<Character>(rig.character, [](Character&) noexcept {}));
            CHECK(NearVector(lastLocation, rig.origin, Tolerance) &&
                  NearVector(lastVelocity, Vec3d(), Tolerance));
            continue;
        }

        CHECK(Near(rig.Moved().x, static_cast<double>(Speed) * FrameSeconds, MotionTolerance));
    }
}

} // namespace gameplay_character_movement_root_motion_tests_file
