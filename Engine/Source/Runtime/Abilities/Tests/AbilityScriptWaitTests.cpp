#include "AbilityScriptWaitTestSupport.h"

#include <Abilities/AbilityTargetData.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/Script/AbilityWait.generated.h>
#include <Abilities/Script/AbilityWait.h>
#include <Base/InitializerList.h>

// 능력 스크립트가 때, 이벤트, 태그, 수치, 효과, 능력, 입력을 기다리는
// 시험이다(Docs/Design/Abilities 9.5절).
namespace rocks::test {

namespace ability_script_wait_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::ScriptWaitScene;
using ability_test::TestAbility;
using ability_test::TestVitalsSet;

constexpr StringView TeamTag = "Team";
constexpr StringView RootedTag = "State.Rooted";
constexpr StringView LongTag = "State.Stunned.Long";
constexpr StringView HitTag = "Event.Hit";
constexpr StringView CriticalTag = "Event.Hit.Critical";
constexpr StringView DashTag = "Ability.Dash";
constexpr StringView HeavyTag = "Ability.Attack.Heavy";
constexpr StringView InputTag = "Input.Dash";

struct LastingScene : ScriptWaitScene {
    // 끝없이 붙는 효과다.
    ObjectHandle Lasting() noexcept {
        const ObjectHandle effect = assets.Effect();
        assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        return effect;
    }

    // 끝내 줄 때까지 도는, tag를 가진 C++ 능력이다.
    AbilityHandle GiveTagged(StringView tag) noexcept {
        const ObjectHandle definition = Definition();
        assets.AddTag(Edit(definition).abilityTags, tag);
        return Give(definition);
    }

    // Listener를 만들어 능력의 필드 Other에 적는다.
    ObjectHandle Share() noexcept {
        const ObjectHandle object = Prepare("Shares");
        const ObjectHandle listener = SpawnScript("Listener");
        SetObject(object, "Shares.Other", listener);
        Frame();
        return listener;
    }

    // 듣는 Actor가 들은 수다.
    bool Listened(ObjectHandle listener, int64 nexts, int64 ends) noexcept {
        const bool sameNexts = IntIs(listener, "Listener.Nexts", nexts);
        return IntIs(listener, "Listener.Ends", ends) && sameNexts;
    }
};

} // namespace

// --- 때 ---

TEST(AbilityScriptWait_HearsTime) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.Begin("Times");
    // 0번과 음수 시간은 바로 취소로 끝난다.
    CHECK(scene.Has(0, 22000) && logs.Took(0, 2, "Ability.WaitDelay"));
    scene.Frame();
    CHECK(scene.Has(100, 22000));
    scene.Frame();
    CHECK(scene.Has(110, 22010));
    scene.Frame(0.55);
    scene.Frame();
    CHECK(scene.Has(311, 22111));
    scene.Frame(1.0);
    scene.Frame();
    CHECK(scene.Has(311, 22111) && logs.Took(0));
}

TEST(AbilityScriptWait_KeepsEveryStep) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.Begin("Bursts");
    scene.Frame();
    scene.Frame(0.55);
    CHECK(scene.Checked(1));
    scene.Frame();
    CHECK(scene.Checked(6) && logs.Took(0));
}

// 멈춘 동안에 이루어진 것은 다시 돌 때 듣는다.
TEST(AbilityScriptWait_WaitsWhileTheWorldIsPaused) {
    LastingScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle listener = scene.Share();
    scene.Begin();
    scene.Frame();
    CHECK(scene.Listened(listener, 0, 0));
    scene.AddOwned(TeamTag);
    scene.world.world->SetPaused(true);
    scene.Frame();
    scene.Frame();
    CHECK(scene.Listened(listener, 0, 0));
    scene.world.world->SetPaused(false);
    scene.Frame();
    CHECK(scene.Listened(listener, 1, 0));
}

// --- 이벤트 ---

TEST(AbilityScriptWait_HearsEvents) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.SetObject(scene.Prepare("Hears"), "Hears.Victim", scene.other);
    scene.Begin();
    CHECK(scene.Has(0, 2000) && logs.Took(0, 1, "Ability.WaitEvent"));

    AbilityEventData critical;
    critical.tag = scene.world.Tag(CriticalTag);
    critical.magnitude = 4.5f;
    critical.instigator = scene.other;
    AbilityTargetData targets(*scene.world.world);
    REQUIRE(targets.AddActors(Span<const ObjectHandle>(&scene.other, 1)));
    critical.targetData.Emplace(Move(targets));
    scene.Send(scene.component, critical);
    CHECK(scene.Has(0, 2000));
    scene.Frame();
    CHECK(scene.Has(1, 2001));

    // 한 프레임에 온 둘을 한 번에 듣는다.
    scene.Send(scene.component, HitTag, 1.0f);
    scene.Send(scene.component, HitTag, 2.0f);
    scene.Send(scene.otherSystem, CriticalTag);
    scene.Frame();
    CHECK(scene.Has(121, 2001));
    scene.Frame();
    scene.Frame();
    CHECK(scene.Checked(7) && logs.Took(0));

    // 능력이 끝나면 듣던 함수도 끝난다.
    REQUIRE(scene.Abilities().CancelAbility(scene.ability));
    scene.Send(scene.component, HitTag);
    scene.Frame();
    CHECK(scene.Has(121, 2001) && logs.Took(0));
}

TEST(AbilityScriptWait_KeepsTheLastResults) {
    constexpr uint32 Sent = 300;
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.Begin("Hoards");
    for (uint32 index = 0; index < Sent; ++index) {
        scene.AddOwned(TeamTag);
    }

    // 알리는 것은 한 번이다.
    CHECK(logs.Took(0, 1, "Ability.WaitTagCount"));
    scene.Frame();
    CHECK(scene.Checked(2) && logs.Took(0));
}

// --- 태그 ---

TEST(AbilityScriptWait_HearsTags) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    scene.AddOwned(RootedTag);
    AbilityLogs logs;
    scene.Begin("Tagged");
    // 이미 이루어진 것은 바로 끝난다. 빈 질의와 빈 태그는 잘못이다.
    CHECK(scene.Has(110000, 22110000) && logs.Took(0, 2, "Ability.WaitTagAdded"));
    scene.Frame();
    CHECK(scene.Has(110100, 22110000));
    scene.AddOwned(TeamTag);
    scene.Frame();
    CHECK(scene.Has(110111, 22110001));
    scene.RemoveOwned(RootedTag);
    scene.AddOwned(LongTag);
    scene.AddOwned(LongTag);
    scene.Frame();
    CHECK(scene.Has(111111, 22111001) && scene.Checked(2));
    scene.RemoveOwned(TeamTag);
    scene.AddOwned(TeamTag);
    scene.RemoveOwned(TeamTag);
    scene.Frame();
    CHECK(scene.Has(111321, 22111001) && logs.Took(0));
}

// --- 수치 ---

TEST(AbilityScriptWait_HearsAttributes) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle object = scene.Prepare("Numbers");
    scene.SetClass(object, "Numbers.Vitals", TypeIdOf<TestVitalsSet>());
    scene.SetObject(object, "Numbers.Bare", scene.world.Spawn());
    AbilityLogs logs;
    scene.Begin();
    CHECK(scene.Has(0, 220000) && logs.Took(0, 2, "Ability.WaitAttribute"));
    scene.Set(scene.keys.mana, 40.0f);
    scene.Frame();
    CHECK(scene.Has(101, 220000) && scene.Checked(3));
    scene.Set(scene.keys.mana, 10.0f);
    scene.Set(scene.keys.mana, 60.0f);
    scene.Frame();
    CHECK(scene.Has(213, 220010));
    // 비는 두 수치가 함께 바뀌었을 수 있어 다음 프레임에 본다.
    scene.Set(scene.keys.health, 50.0f);
    scene.Frame();
    scene.Frame();
    CHECK(scene.Has(1213, 221010) && logs.Took(0));
}

// --- 효과 ---

TEST(AbilityScriptWait_HearsEffects) {
    LastingScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle plain = scene.Lasting();
    const ObjectHandle fire = scene.Lasting();
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(fire).tags, TeamTag);
    const ObjectHandle immunity = scene.Lasting();
    scene.assets.AddTag(
        scene.assets.AddQuery(scene.assets.AddRule<EffectImmunity>(immunity).queries)
            .assetTags.required,
        TeamTag);
    scene.SetObject(scene.Prepare("Affected"), "Affected.Other", scene.other);
    AbilityLogs logs;
    scene.Begin();
    CHECK(scene.Has(0, 20000) && logs.Took(0, 1, "Ability.WaitEffectReceived"));
    const auto apply = [&](ObjectHandle system, ObjectHandle effect) noexcept {
        return scene.ApplyTo(system, effect).outcome;
    };
    CHECK(apply(scene.component, plain) == AbilityEffectOutcome::Attached);
    scene.Frame();
    CHECK(scene.Has(11, 20000) && scene.Checked(3));
    CHECK(apply(scene.otherSystem, plain) == AbilityEffectOutcome::Attached);
    CHECK(apply(scene.component, immunity) == AbilityEffectOutcome::Attached);
    CHECK(apply(scene.component, fire) == AbilityEffectOutcome::Refused);
    scene.Frame();
    CHECK(scene.Has(1132, 20100) && logs.Took(0));
}

TEST(AbilityScriptWait_FollowsOneEffect) {
    LastingScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle burn = scene.assets.Effect();
    scene.assets.SetDuration(burn, 1.0f);
    const ObjectHandle mark = scene.Lasting();
    scene.assets.Edit(mark).stacking = EffectStacking::ByTarget;
    const ObjectHandle definition = scene.ScriptDefinition("Carries");
    scene.assets.AddEffect(definition, "Burn", burn);
    scene.assets.AddEffect(definition, "Mark", mark);
    AbilityLogs logs;
    (void)scene.Prepare("Carries", definition);
    scene.Begin();
    scene.Frame();
    CHECK(scene.Checked(5));
    scene.Frame(1.0);
    scene.Frame();
    CHECK(scene.Checked(7) && logs.Took(0));
}

// --- 능력 ---

TEST(AbilityScriptWait_HearsAbilities) {
    LastingScene scene;
    REQUIRE(scene.ready);
    const AbilityHandle dash = scene.GiveTagged(DashTag);
    const AbilityHandle heavy = scene.GiveTagged(HeavyTag);
    AbilityLogs logs;
    scene.Begin("Uses");
    REQUIRE(scene.Started(dash) && scene.Object(dash).Commit());
    scene.Frame();
    CHECK(scene.Has(11, 0));
    REQUIRE(scene.Object(dash).Cancel() && scene.Started(heavy) && scene.Object(heavy).End());
    scene.Frame();
    CHECK(scene.Has(1111, 1000) && scene.Checked(2) && logs.Took(0));
}

// --- 입력과 상태 ---

TEST(AbilityScriptWait_HearsInput) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    AbilitySystemComponent& abilities = scene.Abilities();
    const tags::TagId input = scene.world.Tag(InputTag);
    (void)scene.Prepare("Buttons");
    REQUIRE(abilities.SetAbilityInputTag(scene.ability, input));
    AbilityLogs logs;
    scene.Begin();
    // 누르고 있지 않다.
    CHECK(scene.Has(100, 100));
    REQUIRE(abilities.PressInput(input));
    scene.Frame();
    CHECK(scene.Has(111, 111));
    scene.Frame(0.5);
    REQUIRE(abilities.ReleaseInput(input));
    scene.Frame();
    const auto confirmed = abilities.Confirm();
    CHECK(confirmed && confirmed.Value() == 2);
    scene.Frame();
    CHECK(scene.Has(1111, 1111));
    const auto cancelled = abilities.CancelTargeting();
    CHECK(cancelled && cancelled.Value() == 1);
    scene.Frame();
    CHECK(scene.Has(11111, 11111) && scene.Checked(4) && logs.Took(0));
}

TEST(AbilityScriptWait_FollowsStates) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.Begin("States");
    scene.Frame();
    CHECK(scene.Checked(4) && logs.Took(0));
}

// --- 끝 ---

TEST(AbilityScriptWait_StopsWhenAsked) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.Begin("Stops");
    CHECK(scene.Checked(6) && logs.Took(0, 1, "Ability.WaitDelay"));
    scene.Frame();
    CHECK(logs.Took(0));
}

TEST(AbilityScriptWait_NeedsARunningAbility) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    (void)scene.Prepare("Early");
    CHECK(scene.Checked(1) && logs.Took(0, 1, "Ability.WaitDelay"));
}

// 능력이 먼저 끝난 기다리기는 취소이고, 함께 끝난 상태는 까닭이 있는 끝이다.
TEST(AbilityScriptWait_TellsOthersWhenTheAbilityEnds) {
    LastingScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle listener = scene.Share();
    AbilityLogs logs;
    scene.Begin();
    scene.AddOwned(TeamTag);
    scene.Frame();
    CHECK(scene.Listened(listener, 1, 0));
    REQUIRE(scene.Abilities().CancelAbility(scene.ability));
    scene.Frame();
    CHECK(scene.Listened(listener, 2, 1) && scene.IntIs(listener, "Listener.Cancels", 1));
    CHECK(scene.IntIs(listener, "Listener.StateEnds", 11));
    scene.AddOwned(TeamTag);
    scene.Frame();
    scene.Frame();
    CHECK(scene.Listened(listener, 2, 1) && logs.Took(0));

    // 도는 기다리기가 남은 채로 World가 끝나도 조용하다.
    scene.Begin();
    scene.recording.Reset();
    scene.world.End();
    CHECK(logs.Took(0));
}

// 메모리가 모자라면 객체가 없거나 취소로 끝난 것이고, 다음 것은 멀쩡하다.
TEST(AbilityScriptWait_SurvivesOutOfMemory) {
    ScriptWaitScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle definition = scene.ScriptDefinition("Keeps");
    const auto isWaiting = [&]() noexcept {
        FieldValue value(scene.allocator);
        const PathStep step{scene.program.IdOf("Keeps.Kept")};
        const auto read = PathRead(scene.world.world->Objects(), scene.world.world->Access(),
                                   scene.Abilities().AbilityObject(scene.ability),
                                   PropertyPath{Span<const PathStep>(&step, 1)}, value);
        bool waiting = false;
        (void)scene.world.world->With<AbilityWait>(
            value.reference, [&](AbilityWait& wait) noexcept { waiting = !wait.IsFinished(); });
        return read && waiting;
    };
    uint32 missing = 0;
    bool finished = false;
    for (uint32 attempt = 1; !finished; ++attempt) {
        // 오류를 낸 스크립트 객체는 다시 돌지 않으므로 능력을 새로 준다.
        (void)scene.Prepare("Keeps", definition);
        scene.world.memory.FailOnAttempt(attempt);
        const auto started = scene.Abilities().TryActivate(scene.ability);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        const bool whole = started.IsOk() && isWaiting();
        missing += whole ? 0u : 1u;
        CHECK(!finished || whole);
        REQUIRE(scene.Abilities().RemoveAbility(scene.ability));
        scene.Frame();
    }

    CHECK(missing > 0);
}

} // namespace ability_script_wait_tests_file

} // namespace rocks::test
