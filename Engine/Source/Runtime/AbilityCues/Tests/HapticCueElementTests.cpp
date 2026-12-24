#include "CuePlayerTestSupport.h"

#include <AbilityCues/HapticCueElement.generated.h>
#include <AbilityCues/HapticCueElement.h>
#include <Base/InitializerList.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/Haptics/HapticUpdateContext.h>

// 연출의 진동 항목 시험이다(Docs/Design/Abilities 8.4절).
namespace rocks::test {

namespace haptic_cue_element_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::CuePlayer;
using ability_test::CuePlayScene;
using List = AbilityCueList;

constexpr StringView Heavy = "Ability.Attack.Heavy";
constexpr StringView Light = "Ability.Attack.Light";
// 진동 한 번의 길이(초)다.
constexpr float EffectSeconds = 0.5f;

// 진동 에셋 하나와 그것을 내는 연출들이 있는 장면이다.
struct HapticCueScene {
    HapticCueScene() noexcept {
        const ObjectHandle made = scene.assets.Representative(TypeIdOf<input::HapticEffectAsset>());
        input::HapticEffectAsset& asset = scene.assets.Get<input::HapticEffectAsset>(made);
        input::HapticChannel channel(scene.system);
        if (!channel.curve.TryAddKey(0.0f, 1.0f) || !channel.curve.TryAddKey(EffectSeconds, 1.0f) ||
            !asset.effect.channels.TryPushBack(Move(channel))) {
            platform::Fatal("Test haptic effect could not be made");
        }

        effect = asset.Id();
        members[0] = scene.LastPackage();
    }

    // tag를 맡고 진동을 내는 연출을 더한다. inBundle이 거짓이면 연출의 bundle에 진동이 없다.
    HapticCueElement& MakeCue(StringView tag, List list, bool inBundle = true) noexcept {
        const ObjectHandle cue =
            scene.Cue(tag, inBundle ? Span<const uint64>(members) : Span<const uint64>());
        HapticCueElement& element = scene.assets.AddElementOf<HapticCueElement>(cue, list);
        if (!element.effect.TryAssign(effect, StringView())) {
            platform::Fatal("Test cue could not refer to its haptic effect");
        }

        return element;
    }

    // 신호를 낼 만큼 흘린다. 처음 쓰는 에셋은 다음 프레임에 난다.
    bool Frame() noexcept {
        if (!scene.world.Frame()) {
            return false;
        }

        scene.Settle();
        return scene.world.Frame();
    }

    CuePlayScene scene;
    AssetId effect{};
    uint64 members[1] = {};
};

usize EffectsOf(const CuePlayer& player) noexcept {
    return player.Player().Haptics().ActiveEffectCount();
}

// player의 진동을 seconds만큼 흘린다. 시험의 플레이어에는 패드가 없어 엔진이 흘리지 않는다.
input::MotorValues Advance(const CuePlayer& player, float seconds) noexcept {
    input::HapticUpdateContext context;
    context.deltaSeconds = seconds;
    context.unscaledDeltaSeconds = seconds;
    return player.Player().Haptics().Update(context);
}

} // namespace

TEST(HapticCue_VibratesForTheTargetsPlayer) {
    HapticCueScene test;
    (void)test.MakeCue(Heavy, List::Executed);
    test.scene.Open();
    const CuePlayer target(test.scene, {});
    const CuePlayer other(test.scene, {});
    const ObjectHandle nobody = test.scene.world.Give(test.scene.SpawnAt({}));
    AbilityLogs logs;
    test.scene.Execute(nobody, Heavy);
    REQUIRE(test.Frame());
    CHECK(EffectsOf(target) == 0 && EffectsOf(other) == 0);
    test.scene.Execute(target.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(EffectsOf(target) == 1 && EffectsOf(other) == 0);
    CHECK(Advance(target, 0.1f).leftLarge == 1.0f);
    // 한 번만 낸다.
    (void)Advance(target, 2.0f * EffectSeconds);
    CHECK(EffectsOf(target) == 0);

    other.MakeRemote();
    test.scene.Execute(other.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(EffectsOf(other) == 0 && logs.Took(0));
}

// 이름을 적은 진동은 바꿔 치고, 비운 것은 겹친다.
TEST(HapticCue_ReplacesTheSameName) {
    for (const bool named : {false, true}) {
        HapticCueScene test;
        for (const StringView tag : {Heavy, Light}) {
            HapticCueElement& element = test.MakeCue(tag, List::Executed);
            REQUIRE(!named || element.playbackTag.TryAssign("Hit"));
        }

        test.scene.Open();
        const CuePlayer player(test.scene, {});
        test.scene.Execute(player.component, Heavy);
        test.scene.Execute(player.component, Light);
        REQUIRE(test.Frame());
        CHECK(EffectsOf(player) == (named ? 1u : 2u));
    }
}

// 되풀이하는 진동은 신호가 떨어지면 그것만 멈춘다.
TEST(HapticCue_StopsWithTheCue) {
    for (const bool named : {false, true}) {
        HapticCueScene test;
        HapticCueElement& element = test.MakeCue(Heavy, List::Loop);
        element.looping = true;
        REQUIRE(!named || element.playbackTag.TryAssign("Burn"));
        test.scene.Open();
        const CuePlayer player(test.scene, {});
        const AbilityCueHandle cue = test.scene.Start(player.component, Heavy);
        REQUIRE(test.Frame());
        CHECK(Advance(player, 3.5f * EffectSeconds).leftLarge == 1.0f && EffectsOf(player) == 1);

        // 게임이 따로 낸 진동이다.
        input::HapticEffect own(test.scene.system);
        own.id = Guid{1, 2};
        REQUIRE(player.Player().Haptics().PlayHapticEffect(own, {}));
        CHECK(EffectsOf(player) == 2);
        test.scene.Remove(player.component, cue);
        REQUIRE(test.scene.world.Frame());
        CHECK(EffectsOf(player) == 1);
        // 남은 것은 길이가 없어 바로 끝난다.
        CHECK(Advance(player, 0.1f) == input::MotorValues{} && EffectsOf(player) == 0);
    }
}

// 자리가 없는 대상도 플레이어를 찾으면 낸다. 켜 둔 채 World가 끝나도 된다.
TEST(HapticCue_NeedsNoPlace) {
    HapticCueScene test;
    test.MakeCue(Heavy, List::Loop).looping = true;
    test.scene.Open();
    const CuePlayer player(test.scene, {});
    (void)test.scene.Start(test.scene.world.Give(player.controller), Heavy);
    REQUIRE(test.Frame());
    CHECK(EffectsOf(player) == 1);
    test.scene.world.End();
}

TEST(HapticCue_NeedsItsEffect) {
    HapticCueScene test;
    (void)test.MakeCue(Heavy, List::Executed, false);
    test.scene.Open();
    const CuePlayer player(test.scene, {});
    AbilityLogs logs;
    test.scene.Execute(player.component, Heavy);
    REQUIRE(test.Frame());
    CHECK(EffectsOf(player) == 0);
    CHECK(logs.Took(0, 1, "could not play executed 0: NotFound"));
}

} // namespace haptic_cue_element_tests_file

} // namespace rocks::test
