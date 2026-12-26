#include "CuePlayerTestSupport.h"

#include <AbilityCues/CameraShakeCueElement.generated.h>
#include <AbilityCues/CameraShakeCueElement.h>
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>

// 연출의 카메라 흔들림 항목 시험이다(Docs/Design/Abilities 8.4절).
namespace rocks::test {

namespace camera_shake_cue_element_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::CameraCueScene;
using ability_test::CuePlayer;
using ability_test::CuePlayScene;
using List = AbilityCueList;

constexpr StringView Heavy = "Ability.Attack.Heavy";
constexpr StringView Light = "Ability.Attack.Light";
// 시험이 끝나기 전에 끝나지 않는 길이(초)다.
constexpr double LongShake = 100.0;
constexpr double ScaleTolerance = 1e-6;

// tag를 맡고, duration초 동안 흔드는 패턴 하나를 가진 항목이 있는 연출을 만든다. duration이 0이면
// 끝나지 않는다.
CameraShakeCueElement& MakeCue(CuePlayScene& scene, List list, double duration = LongShake,
                               StringView tag = Heavy) noexcept {
    CameraShakeCueElement& element =
        scene.assets.AddElementOf<CameraShakeCueElement>(scene.Cue(tag), list);
    CameraShakePatternSettings pattern;
    pattern.duration = duration;
    if (!element.shake.patterns.TryPushBack(pattern)) {
        platform::Fatal("Test shake could not have a pattern");
    }

    return element;
}

// player의 흔들림이 배율 scale인 것 하나뿐인지다.
bool ShakesOnce(const CuePlayer& player, double scale) noexcept {
    const CameraShakeModifier& shakes = player.Shakes();
    return shakes.ActiveCount() == 1 &&
           platform::PlatformMath::Abs(shakes.ActiveShakeAt(0).Scale() - scale) < ScaleTolerance;
}

bool IsStill(const CuePlayer& player) noexcept {
    return player.Shakes().ActiveCount() == 0;
}

} // namespace

// 대상을 조종하는 플레이어만 흔든다. 멀리 있어도 줄지 않는다.
TEST(CameraShakeCue_ShakesTheTargetsPlayer) {
    CameraCueScene scene;
    CameraShakeCueElement& element = MakeCue(scene, List::Executed);
    element.strength.minimum = 0.0f;
    element.strength.maximum = 2.0f;
    element.playSpace = CameraShakePlaySpace::World;
    element.innerRadius = 1.0;
    scene.Open();
    const CuePlayer target(scene, {});
    const CuePlayer other(scene, {});
    const ObjectHandle nobody = scene.world.Give(scene.SpawnAt({}));

    AbilityLogs logs;
    AbilityCueParameters parameters;
    parameters.location = Vec3d(5000.0, 0.0, 0.0);
    parameters.normalizedMagnitude = 0.25f;
    scene.Execute(nobody, Heavy, parameters);
    REQUIRE(scene.world.Frame());
    CHECK(IsStill(target) && IsStill(other));
    scene.Execute(target.component, Heavy, parameters);
    REQUIRE(scene.world.Frame());
    CHECK(ShakesOnce(target, 0.5) && IsStill(other));
    CHECK(target.Shakes().ActiveShakeAt(0).PlaySpace() == CameraShakePlaySpace::World);

    // 세기가 0이면 시작하지 않고, 다른 컴퓨터의 플레이어도 흔들지 않는다.
    parameters.normalizedMagnitude = 0.0f;
    scene.Execute(target.component, Heavy, parameters);
    other.MakeRemote();
    parameters.normalizedMagnitude = 1.0f;
    scene.Execute(other.component, Heavy, parameters);
    REQUIRE(scene.world.Frame());
    CHECK(target.Shakes().ActiveCount() == 1 && IsStill(other) && logs.Took(0));
}

// 모든 플레이어를 흔들 때는 Pawn까지의 거리로 줄인다.
TEST(CameraShakeCue_FadesWithTheDistance) {
    struct Case {
        double inner;
        double outer;
        double falloff;
        // 50, 200, 400 cm 떨어진 Pawn의 배율이다. 0이면 흔들지 않는다.
        double expected[3];
    };

    const Case cases[] = {{100.0, 300.0, 1.0, {2.0, 1.0, 0.0}},
                          {100.0, 300.0, 2.0, {2.0, 0.5, 0.0}},
                          {0.0, 400.0, 1.0, {1.75, 1.0, 0.0}},
                          // 바깥이 더 작으면 안쪽 반경에서 끊긴다.
                          {300.0, 100.0, 1.0, {2.0, 2.0, 0.0}},
                          {0.0, 0.0, 1.0, {2.0, 2.0, 2.0}}};
    for (const Case& each : cases) {
        CameraCueScene scene;
        CameraShakeCueElement& element = MakeCue(scene, List::Executed);
        element.strength.minimum = 2.0f;
        element.strength.maximum = 2.0f;
        element.everyPlayer = true;
        element.innerRadius = each.inner;
        element.outerRadius = each.outer;
        element.falloff = each.falloff;
        scene.Open();
        const CuePlayer players[] = {{scene, Vec3d(1050.0, 0.0, 0.0)},
                                     {scene, Vec3d(1000.0, 200.0, 0.0)},
                                     {scene, Vec3d(1000.0, 0.0, 400.0)}};
        const CuePlayer remote(scene, Vec3d(1000.0, 0.0, 0.0));
        remote.MakeRemote();
        // Pawn이 없는 플레이어는 흔들지 않는다.
        const CuePlayer watching(scene, Vec3d(1000.0, 0.0, 0.0));
        watching.Player().UnPossess();

        // 대상은 아무도 조종하지 않는다.
        AbilityLogs logs;
        AbilityCueParameters parameters;
        parameters.location = Vec3d(1000.0, 0.0, 0.0);
        scene.Execute(scene.world.Give(scene.SpawnAt({})), Heavy, parameters);
        REQUIRE(scene.world.Frame());
        for (usize index = 0; index < 3; ++index) {
            const double expected = each.expected[index];
            CHECK(expected > 0.0 ? ShakesOnce(players[index], expected) : IsStill(players[index]));
        }

        CHECK(IsStill(remote) && IsStill(watching) && logs.Took(0));
    }
}

// 끝나지 않는 흔들림은 신호가 떨어지면 blendOutTime에 걸쳐 끝난다. 켠 플레이어 모두의 것이 끝난다.
TEST(CameraShakeCue_EndsWithTheCue) {
    constexpr double Step = 0.1;
    constexpr double BlendOut = 0.5;
    constexpr uint32 BlendFrames = 8;
    CameraCueScene scene;
    CameraShakeCueElement& element = MakeCue(scene, List::Loop, 0.0);
    element.shake.patterns[0].blendOutTime = BlendOut;
    element.everyPlayer = true;
    scene.Open();
    const CuePlayer first(scene, {});
    const CuePlayer second(scene, {});
    const AbilityCueHandle cue = scene.Start(first.component, Heavy);
    for (uint32 frame = 0; frame < 2 * BlendFrames; ++frame) {
        REQUIRE(scene.world.Frame(Step));
    }

    CHECK(ShakesOnce(first, 1.0) && ShakesOnce(second, 1.0));
    scene.Remove(first.component, cue);
    REQUIRE(scene.world.Frame(Step));
    CHECK(ShakesOnce(first, 1.0) && ShakesOnce(second, 1.0));
    for (uint32 frame = 0; frame < BlendFrames; ++frame) {
        REQUIRE(scene.world.Frame(Step));
    }

    CHECK(IsStill(first) && IsStill(second));
}

// 스스로 끝난 흔들림이나 사라진 플레이어를 꺼도 아무 일이 없다.
TEST(CameraShakeCue_AllowsAnEarlyEnd) {
    constexpr double ShortShake = 0.05;
    constexpr double Step = 0.1;
    CameraCueScene scene;
    (void)MakeCue(scene, List::Loop, ShortShake);
    (void)MakeCue(scene, List::Loop, 0.0, Light);
    scene.Open();
    const CuePlayer brief(scene, {});
    const CuePlayer leaving(scene, {});
    const AbilityCueHandle ended = scene.Start(brief.component, Heavy);
    const AbilityCueHandle orphan = scene.Start(leaving.component, Light);
    REQUIRE(scene.world.Frame(Step) && scene.world.Frame(Step));
    CHECK(IsStill(brief) && ShakesOnce(leaving, 1.0));
    AbilityLogs logs;
    // 떠나는 플레이어는 몸을 데려간다. 몸은 남겨 둔다.
    leaving.Player().UnPossess();
    REQUIRE(scene.world.world->DestroyActor(leaving.controller));
    REQUIRE(scene.world.Frame());
    scene.Remove(brief.component, ended);
    scene.Remove(leaving.component, orphan);
    REQUIRE(scene.world.Frame());
    CHECK(logs.Took(0));
}

// 대상이 Pawn이 아니어도 그것을 조종하는 플레이어를 찾는다. 자리가 없는 대상도 된다.
TEST(CameraShakeCue_FindsThePlayerBehindTheTarget) {
    enum class Body : uint8 {
        Controller,
        PlayerState,
        Projectile
    };

    for (const Body body : {Body::Controller, Body::PlayerState, Body::Projectile}) {
        CameraCueScene scene;
        (void)MakeCue(scene, List::Executed);
        // 거리로 줄이는 것은 자리가 있어야 낸다.
        MakeCue(scene, List::Executed, LongShake, Light).everyPlayer = true;
        scene.Open();
        const CuePlayer other(scene, {});
        const CuePlayer player(scene, {});
        ObjectHandle target =
            body == Body::Controller ? player.controller : player.Player().PlayerStateHandle();
        if (body == Body::Projectile) {
            target = scene.SpawnAt({});
            REQUIRE(scene.world.Get<Actor>(target).SetInstigator(player.pawn));
        }

        AbilityLogs logs;
        const ObjectHandle component = scene.world.Give(target);
        scene.Execute(component, Heavy);
        REQUIRE(scene.world.Frame());
        CHECK(ShakesOnce(player, 1.0) && IsStill(other));
        scene.Execute(component, Light);
        REQUIRE(scene.world.Frame());
        CHECK(IsStill(other) == (body != Body::Projectile) && logs.Took(0));
    }
}

// singleInstance인 흔들림은 한 플레이어에게 하나다. 한쪽을 끄면 함께 끝난다.
TEST(CameraShakeCue_SharesASingleInstance) {
    constexpr double Step = 0.1;
    CameraCueScene scene;
    CameraShakeCueElement& element = MakeCue(scene, List::Loop, 0.0);
    element.shake.singleInstance = true;
    element.shake.patterns[0].blendOutTime = 0.0;
    scene.Open();
    const CuePlayer player(scene, {});
    const ObjectHandle arrow = scene.SpawnAt({});
    REQUIRE(scene.world.Get<Actor>(arrow).SetInstigator(player.pawn));
    const ObjectHandle component = scene.world.Give(arrow);
    const AbilityCueHandle first = scene.Start(player.component, Heavy);
    (void)scene.Start(component, Heavy);
    REQUIRE(scene.world.Frame(Step) && scene.world.Frame(Step));
    CHECK(ShakesOnce(player, 1.0));
    scene.Remove(player.component, first);
    REQUIRE(scene.world.Frame(Step) && scene.world.Frame(Step));
    CHECK(IsStill(player));
    // 켜 둔 채 World가 끝나도 된다.
    scene.world.End();
}

} // namespace camera_shake_cue_element_tests_file

} // namespace rocks::test
