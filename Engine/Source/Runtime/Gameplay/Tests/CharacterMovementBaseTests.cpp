#include "CharacterMovementTestSupport.h"

// 캐릭터 base 따라가기의 base 무시 시험이다(Docs/Design/PhysicsModule 11.4.1절·11.4.4절,
// EngineRuntime 35.13절 5): 움직이는 바닥을 따라가는 sweep은 MoveOptions::ignoreBases라 캐릭터에
// 붙은 Actor에 막히지 않는다(UE MOVECOMP_IgnoreBases — 예전 흉내는 직접 base Actor만 무시했다).
// Pawn·Character IsBasedOnActor·MovementBaseComponent가 UE와 같다.
using namespace rocks;
namespace gameplay_character_movement_base_tests_file {

using namespace character_movement_test_support;

namespace {

constexpr double PlatformHalfXY = 400.0;
constexpr double PlatformHalfZ = 50.0;
constexpr double StartX = 100.0;
constexpr double StepX = 2.0;
constexpr int SlideFrames = 30;
// 캐릭터에 붙인 상자(반폭 10)와 capsule 사이 틈(cm)이다. 프레임마다 바닥 이동(StepX)보다 작아
// 무시하지 않으면 base 따라가기 sweep이 막힌다.
constexpr double CarriedHalf = 10.0;
constexpr double CarriedGap = 0.5;
constexpr double SlideTolerance = 0.01;

ObjectHandle ComponentOwner(World& world, ObjectHandle component) noexcept {
    auto owner = world.With<Component>(component,
                                       [](Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

ObjectHandle CharacterCapsule(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

ObjectHandle MovementBaseOf(World& world, ObjectHandle movement) noexcept {
    ObjectHandle base;
    (void)WithMovement(world, movement, [&](CharacterMovementComponent& value) noexcept {
        base = value.MovementBase();
    });
    return base;
}

bool BasedOn(World& world, ObjectHandle actor, ObjectHandle other) noexcept {
    auto based = world.With<Actor>(
        actor, [other](Actor& value) noexcept { return value.IsBasedOnActor(other); });
    return based && based.Value();
}

void PlaceBox(World& world, ObjectHandle box, const Vec3d& location) noexcept {
    CHECK(world.With<SceneComponent>(
        box, [&](SceneComponent& scene) noexcept { return scene.SetRelativeLocation(location); }));
}

} // namespace

// 11.4.4절: 캐릭터 capsule에 붙인 상자가 바닥 이동 방향으로 틈 0.5 cm 앞에 있어도 캐릭터는 바닥을
// 그대로 따라간다(붙은 Actor는 base 관계 — UE ShouldIgnoreHitResult). Pawn IsBasedOnActor는 이동
// base Actor면 참이고, 붙은 상자 Actor는 캐릭터를 base로 둔다. MovementBaseComponent는 이동 base다.
TEST(CharacterMovement_BaseFollowIgnoresAttachedActor) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    Vec3d platformAt(0.0, 0.0, -PlatformHalfZ);
    const ObjectHandle platform =
        fixture.Box<BlockActor>(platformAt, Vec3d(PlatformHalfXY, PlatformHalfXY, PlatformHalfZ),
                                ComponentMobility::Movable, false);
    REQUIRE(!platform.IsNull());
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(StartX, 0.0, StandHeight), character, movement));
    fixture.Frames(2);
    REQUIRE(MovementBaseOf(world, movement) == platform);

    const double carriedX = StartX + Character::DefaultCapsuleRadius + CarriedGap + CarriedHalf;
    const ObjectHandle carried = fixture.Box<BlockActor>(
        Vec3d(carriedX, 0.0, StandHeight), Vec3d(CarriedHalf, CarriedHalf, CarriedHalf),
        ComponentMobility::Movable, false);
    REQUIRE(!carried.IsNull());
    // Actor 부착 관계(IsAttachedTo)는 root 사슬을 보므로 상자를 그 Actor의 root로 둔다.
    REQUIRE(world.With<Actor>(ComponentOwner(world, carried), [carried](Actor& actor) noexcept {
        return actor.SetRootComponent(carried);
    }));
    const ObjectHandle capsule = CharacterCapsule(world, character);
    REQUIRE(world.With<SceneComponent>(carried, [capsule](SceneComponent& scene) noexcept {
        return scene.AttachTo(capsule, AttachmentRules::KeepWorldTransform());
    }));
    fixture.Frames(1);

    const ObjectHandle platformActor = ComponentOwner(world, platform);
    const ObjectHandle carriedActor = ComponentOwner(world, carried);
    CHECK(BasedOn(world, character, platformActor));
    CHECK(!BasedOn(world, character, carriedActor));
    CHECK(BasedOn(world, carriedActor, character));
    CHECK(!BasedOn(world, platformActor, character));
    auto baseComponent = world.With<Character>(
        character, [](Character& value) noexcept { return value.MovementBaseComponent(); });
    CHECK(baseComponent && baseComponent.Value() == platform);

    const Vec3d start = LocationOf(world, character);
    for (int frame = 0; frame < SlideFrames; ++frame) {
        platformAt.x += StepX;
        PlaceBox(world, platform, platformAt);
        fixture.Frames(1);
    }

    const Vec3d slid = LocationOf(world, character);
    CHECK(Near(slid.x, start.x + StepX * SlideFrames, SlideTolerance));
    CHECK(Near(slid.z, start.z, HeightTolerance));
    CHECK(MovementBaseOf(world, movement) == platform);
}

} // namespace gameplay_character_movement_base_tests_file
