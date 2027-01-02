#include "CuePlayerTestSupport.h"

#include <AbilityCues/HapticCueElement.generated.h>
#include <AbilityCues/HapticCueElement.h>
#include <Base/InitializerList.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <InputActions/Haptics/HapticAttenuation.generated.h>
#include <InputActions/Haptics/HapticAttenuation.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <Platform/PlatformMath.h>

// 연출의 자리에서 내는 진동의 시험이다(Docs/Design/InputActions 10.6절).
namespace rocks::test {

namespace world_haptic_cue_tests_file {

namespace {

using ability_test::CameraCueScene;
using ability_test::CuePlayer;
using List = AbilityCueList;

constexpr StringView Heavy = "Ability.Attack.Heavy";
constexpr float EffectSeconds = 0.5f;

// 진동과 감쇠(안쪽 반경 100, 바깥 1000인 구), 그것을 월드에서 내는 연출이 있는 장면이다.
struct WorldHapticCueScene {
    explicit WorldHapticCueScene(List list, CueAttach attach) noexcept {
        const ObjectHandle made = scene.assets.Representative(TypeIdOf<input::HapticEffectAsset>());
        input::HapticEffectAsset& effect = scene.assets.Get<input::HapticEffectAsset>(made);
        input::HapticChannel channel(scene.system);
        if (!channel.curve.TryAddKey(0.0f, 1.0f) || !channel.curve.TryAddKey(EffectSeconds, 1.0f) ||
            !effect.effect.channels.TryPushBack(Move(channel))) {
            platform::Fatal("Test haptic effect could not be made");
        }

        members[0] = scene.LastPackage();
        input::HapticAttenuation& attenuation = scene.assets.Get<input::HapticAttenuation>(
            scene.assets.Representative(TypeIdOf<input::HapticAttenuation>()));
        attenuation.attenuation.shapeExtents = Vec3(100.0f, 0.0f, 0.0f);
        attenuation.attenuation.falloffDistance = 1000.0f;
        members[1] = scene.LastPackage();

        const ObjectHandle cue = scene.Cue(Heavy, Span<const uint64>(members));
        scene.assets.EditCue(cue).placement.attach = attach;
        HapticCueElement& element = scene.assets.AddElementOf<HapticCueElement>(cue, list);
        element.playInWorld = true;
        element.worldIntensity = 0.5f;
        element.looping = list == List::Loop;
        if (!element.effect.TryAssign(effect.Id(), StringView()) ||
            !element.attenuation.TryAssign(attenuation.Id(), StringView())) {
            platform::Fatal("Test cue could not refer to its assets");
        }

        scene.Open();
        actor = scene.SpawnAt({});
        component = scene.world.Give(actor);
    }

    // 신호를 낼 만큼 흘린다. 처음 쓰는 에셋은 다음 프레임에 난다.
    bool Frame() noexcept {
        if (!scene.world.Frame()) {
            return false;
        }

        scene.Settle();
        return scene.world.Frame();
    }

    WorldHapticPlayer& Haptics() noexcept {
        return scene.world.world->GetSubsystem<GameplayWorldSubsystem>()->WorldHaptics();
    }

    bool IsFeltAt(double x, float expected) noexcept {
        const float felt = Haptics().Accumulate(*scene.world.world, Vec3d(x, 0.0, 0.0)).leftLarge;
        return platform::PlatformMath::Abs(felt - expected) < 1e-4f;
    }

    // actor에 붙은 진동이다. 없으면 null이다.
    ObjectHandle Attached() noexcept {
        World& world = *scene.world.world;
        const ObjectHandle found = world.FindComponent<HapticComponent>(actor);
        return world.IsPendingDestroy(found) ? ObjectHandle() : found;
    }

    CameraCueScene scene;
    uint64 members[2] = {};
    ObjectHandle actor;
    ObjectHandle component;
};

} // namespace

// 대상이 플레이어가 아니어도 그 자리에서 낸다. 거리에 따라 준다.
TEST(WorldHapticCue_IsFeltNearThePlace) {
    WorldHapticCueScene test(List::Executed, CueAttach::None);
    AbilityCueParameters parameters;
    parameters.location = Vec3d(1000.0, 0.0, 0.0);
    test.scene.Execute(test.component, Heavy, parameters);
    REQUIRE(test.Frame());
    CHECK(test.Haptics().Count() == 1 && test.Attached().IsNull());
    CHECK(test.IsFeltAt(1000.0, 0.5f) && test.IsFeltAt(1600.0, 0.25f));
    CHECK(test.IsFeltAt(0.0, 0.5f * 0.1f));
    REQUIRE((test.scene.world.Frame(EffectSeconds) && test.scene.world.Frame()));
    CHECK(test.Haptics().Count() == 0);
}

// 켜 둔 것은 끌 때 멈춘다. 붙인 것은 대상을 따라가고 컴포넌트도 사라진다.
TEST(WorldHapticCue_StopsWithTheCue) {
    for (const CueAttach attach : {CueAttach::None, CueAttach::Target}) {
        WorldHapticCueScene test(List::Loop, attach);
        const AbilityCueHandle cue = test.scene.Start(test.component, Heavy);
        REQUIRE(test.Frame());
        REQUIRE(test.scene.world.Frame(4.0 * EffectSeconds));
        REQUIRE(test.Haptics().Count() == 1);
        CHECK(test.Attached().IsNull() == (attach == CueAttach::None));
        test.scene.MoveTo(test.actor, Vec3d(5000.0, 0.0, 0.0));
        CHECK(test.IsFeltAt(attach == CueAttach::None ? 0.0 : 5000.0, 0.5f));

        test.scene.Remove(test.component, cue);
        REQUIRE(test.scene.world.Frame());
        CHECK(test.Haptics().Count() == 0);
        REQUIRE(test.scene.world.Frame());
        CHECK(test.Attached().IsNull());
    }
}

// 대상의 플레이어 패드에는 따로 내지 않는다. World의 진동으로만 느낀다.
TEST(WorldHapticCue_DoesNotUseTheTargetsPad) {
    WorldHapticCueScene test(List::Executed, CueAttach::Target);
    const CuePlayer player(test.scene, {});
    test.scene.Execute(player.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(player.Player().Haptics().ActiveEffectCount() == 0);
    CHECK(test.Haptics().Count() == 1);
}

} // namespace world_haptic_cue_tests_file

} // namespace rocks::test
