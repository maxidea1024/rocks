#include "AbilityTaskTestSupport.h"

#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/AbilityTrigger.h>
#include <Abilities/AttributeChange.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Abilities/Tasks/RepeatTask.h>
#include <Abilities/Tasks/WaitAttributeChangeTask.h>
#include <Abilities/Tasks/WaitAttributeRatioTask.h>
#include <Abilities/Tasks/WaitAttributeTask.h>
#include <Abilities/Tasks/WaitEffectRemovedTask.h>
#include <Abilities/Tasks/WaitEffectStacksTask.h>
#include <Abilities/Tasks/WaitEffectTask.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Tags/TagRequirements.h>

// 수치와 효과를 기다리는 능력 task다(Docs/Design/Abilities 7.2절).
namespace rocks::test {

namespace ability_wait_effect_task_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityTaskScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using When = WaitEffectTask::When;

constexpr StringView RootedTag = "State.Rooted";
constexpr StringView TeamTag = "Team";

// 능력을 가진 컴포넌트는 체력 100, 최대 체력 100, 마나 50이다.
struct EffectWaitScene : AbilityTaskScene {
    void Set(const AttributeKey& attribute, float value) noexcept {
        if (!Abilities().SetAttributeBase(attribute, value)) {
            platform::Fatal("Test attribute could not be set");
        }
    }

    void SetMana(float value) noexcept {
        Set(keys.mana, value);
    }

    // 끝없이 붙는 효과다.
    ObjectHandle Lasting() noexcept {
        const ObjectHandle effect = assets.Effect();
        assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        return effect;
    }

    // 붙으면서 바로, 그 뒤로 1초마다 실행하는 효과다.
    ObjectHandle Periodic() noexcept {
        const ObjectHandle effect = Lasting();
        (void)assets.Modifier(effect, "mana", AttributeOp::Add, assets.Leveled(effect, -1.0f));
        assets.Edit(effect).period.value = 1.0f;
        return effect;
    }

    // 능력을 가진 컴포넌트가 원본인 효과를 system에 적용한다.
    AbilityEffectApplied ApplyTo(ObjectHandle system, ObjectHandle effect) noexcept {
        const auto spec =
            Abilities().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
        if (!spec) {
            platform::Fatal("Test effect spec could not be made");
        }

        const auto applied = Abilities().ApplyEffectTo(system, spec.Value());
        if (!applied) {
            platform::Fatal("Test effect could not be applied");
        }

        return applied.Value();
    }

    AbilityEffectApplied Apply(ObjectHandle effect) noexcept {
        return ApplyTo(component, effect);
    }

    // word를 적는, 효과의 알림을 받는 함수다.
    auto Hearing(StringView word) noexcept {
        return [this, word](const AbilityEffectEvent&) noexcept { Note(word); };
    }

    // 에셋 태그에 tag가 있는 효과를 고르는 질의다.
    AbilityEffectQuery Tagged(StringView tag) noexcept {
        auto query = Abilities().MakeEffectQuery();
        tags::TagRequirements requirements(world.system);
        assets.AddTag(requirements.required, tag);
        if (!query || !query.Value().assetTags.Read(requirements)) {
            platform::Fatal("Test query could not be made");
        }

        return Move(query.Value());
    }

    ability_test::VitalKeys keys;
};

} // namespace

// --- 수치 ---

TEST(WaitAttributeChangeTask_HearsChanges) {
    EffectWaitScene scene;
    float old = 0.0f;
    float now = 0.0f;
    auto once = WaitAttributeChangeTask::Start(scene.Running(), {.attribute = scene.keys.mana},
                                               [&](const AttributeChange& change) noexcept {
                                                   old = change.old;
                                                   now = change.now;
                                                   scene.Note("once");
                                               });
    auto always = WaitAttributeChangeTask::Start(
        scene.Running(), {.attribute = scene.keys.mana, .once = false},
        [&](const AttributeChange&) noexcept { scene.Note("always"); });
    REQUIRE(once && always);
    CHECK(scene.Noted(""));
    scene.SetMana(50.0f);
    scene.Set(scene.keys.health, 40.0f);
    CHECK(scene.Noted(""));
    scene.SetMana(20.0f);
    CHECK(scene.Noted("once always") && old == 50.0f && now == 20.0f);
    CHECK(once.Value()->IsFinished() && always.Value()->IsActive());
    scene.SetMana(30.0f);
    CHECK(scene.Noted("always"));
    REQUIRE(scene.Running().End());
    scene.SetMana(40.0f);
    CHECK(scene.Noted(""));
}

TEST(WaitAttributeTasks_WatchOthers) {
    EffectWaitScene scene;
    const auto nothing = scene.Noting("bad");
    const auto errors = [&](ObjectHandle target, const AttributeKey& mana) noexcept {
        const ErrorCode change =
            WaitAttributeChangeTask::Start(scene.Running(), {.attribute = mana, .target = target},
                                           [](const AttributeChange&) noexcept {})
                .Error();
        const ErrorCode value = WaitAttributeTask::Start(
                                    scene.Running(), {.attribute = mana, .target = target}, nothing)
                                    .Error();
        const ErrorCode ratio =
            WaitAttributeRatioTask::Start(
                scene.Running(),
                {.numerator = scene.keys.health, .denominator = mana, .target = target}, nothing)
                .Error();
        CHECK(change == value && value == ratio);
        return value;
    };
    // 능력 체계가 없는 Actor, 그 묶음이 없는 컴포넌트, 없는 수치다.
    CHECK(errors(scene.world.Spawn(), scene.keys.mana) == ErrorCode::NotFound);
    CHECK(errors(scene.Other(), scene.keys.mana) == ErrorCode::NotFound);
    CHECK(errors({}, AttributeKey{}) == ErrorCode::NotFound);

    const ObjectHandle actor = scene.world.Spawn();
    const ability_test::SetSpec vitals{TypeIdOf<ability_test::TestVitalsSet>(), {}};
    const ObjectHandle system =
        scene.world.Give(actor, Span<const ability_test::SetSpec>(&vitals, 1));
    REQUIRE(WaitAttributeTask::Start(
        scene.Running(), {.attribute = scene.keys.mana, .value = 10.0f, .target = actor},
        scene.Noting("other")));
    scene.SetMana(1.0f);
    CHECK(scene.Noted(""));
    REQUIRE(scene.world.Abilities(system).SetAttributeBase(scene.keys.mana, 1.0f));
    CHECK(scene.Noted("other"));
    // 대상이 떠나면 더 올 것이 없다.
    auto left = WaitAttributeRatioTask::Start(scene.Running(),
                                              {.numerator = scene.keys.health,
                                               .denominator = scene.keys.maxHealth,
                                               .ratio = 0.5f,
                                               .target = actor},
                                              scene.Noting("bad"));
    REQUIRE(left);
    REQUIRE(scene.world.Abilities(system).SetAttributeBase(scene.keys.health, 1.0f));
    REQUIRE(scene.world.world->DestroyActor(actor) && scene.world.world->Settle());
    scene.Frame();
    CHECK(scene.Noted("") && left.Value()->IsActive());
}

TEST(AttributeComparison_ComparesTheValueWithTheLimit) {
    using enum AttributeComparison;

    struct Case {
        AttributeComparison comparison = Less;
        bool below = false;
        bool same = false;
        bool above = false;
    };

    const Case cases[] = {
        {Less, true, false, false},    {LessOrEqual, true, true, false},
        {Greater, false, false, true}, {GreaterOrEqual, false, true, true},
        {Equal, false, true, false},   {NotEqual, true, false, true},
    };
    for (const Case& item : cases) {
        CHECK(Compares(1.0f, item.comparison, 2.0f) == item.below);
        CHECK(Compares(2.0f, item.comparison, 2.0f) == item.same);
        CHECK(Compares(3.0f, item.comparison, 2.0f) == item.above);
    }
}

TEST(WaitAttributeTask_WaitsForTheValue) {
    EffectWaitScene scene;
    // 이미 그러면 바로 부른다.
    auto ready = WaitAttributeTask::Start(scene.Running(),
                                          {.attribute = scene.keys.mana,
                                           .until = AttributeComparison::GreaterOrEqual,
                                           .value = 50.0f},
                                          scene.Noting("ready"));
    CHECK(ready && ready.Value()->IsFinished() && scene.Noted("ready"));
    REQUIRE(WaitAttributeTask::Start(scene.Running(),
                                     {.attribute = scene.keys.mana, .value = 20.0f, .once = false},
                                     scene.Noting("low")));
    scene.SetMana(20.0f);
    CHECK(scene.Noted(""));
    scene.SetMana(19.0f);
    scene.SetMana(5.0f);
    CHECK(scene.Noted("low"));
    scene.SetMana(30.0f);
    CHECK(scene.Noted(""));
    scene.SetMana(1.0f);
    CHECK(scene.Noted("low"));
    CHECK(WaitAttributeTask::Start(
              scene.Running(),
              {.attribute = scene.keys.mana, .value = platform::PlatformMath::QuietNaN<float>()},
              scene.Noting("bad"))
              .Error() == ErrorCode::InvalidArgument);
}

// 앞의 감시자가 도로 바꿔도 알린 변화는 듣는다.
TEST(WaitAttributeTask_HearsWhatWasUndone) {
    EffectWaitScene scene;
    auto undo = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&](const AttributeChange& change) noexcept {
            if (change.now == 0.0f) {
                scene.SetMana(50.0f);
            }
        });
    REQUIRE(undo);
    const auto watch = scene.Abilities().WatchAttribute(scene.keys.mana, Move(undo.Value()));
    REQUIRE(watch);
    REQUIRE(WaitAttributeTask::Start(
        scene.Running(),
        {.attribute = scene.keys.mana, .until = AttributeComparison::LessOrEqual, .value = 0.0f},
        scene.Noting("empty")));
    scene.SetMana(0.0f);
    CHECK(scene.Noted("empty"));
    CHECK(scene.world.Current(scene.component, scene.keys.mana) == 50.0f);
}

TEST(WaitAttributeRatioTask_LooksAfterBothChanged) {
    EffectWaitScene scene;
    const WaitAttributeRatioTask::Options options{.numerator = scene.keys.mana,
                                                  .denominator = scene.keys.maxHealth,
                                                  .ratio = 0.3f,
                                                  .once = false};
    REQUIRE(WaitAttributeRatioTask::Start(scene.Running(), options, scene.Noting("low")));
    CHECK(scene.Noted(""));
    // 사이의 비 0.2는 보지 않는다.
    scene.SetMana(20.0f);
    scene.Set(scene.keys.maxHealth, 50.0f);
    CHECK(scene.Noted(""));
    scene.Frame();
    CHECK(scene.Noted(""));
    scene.SetMana(10.0f);
    CHECK(scene.Noted(""));
    scene.Frame();
    CHECK(scene.Noted("low"));
    scene.Frame();
    CHECK(scene.Noted(""));
    // 이미 그러면 시작하면서 부른다.
    auto ready = WaitAttributeRatioTask::Start(
        scene.Running(),
        {.numerator = scene.keys.mana, .denominator = scene.keys.maxHealth, .ratio = 0.3f},
        scene.Noting("ready"));
    CHECK(ready && ready.Value()->IsFinished() && scene.Noted("ready"));
    CHECK(WaitAttributeRatioTask::Start(scene.Running(),
                                        {.numerator = scene.keys.mana,
                                         .denominator = scene.keys.maxHealth,
                                         .ratio = platform::PlatformMath::Infinity<float>()},
                                        scene.Noting("bad"))
              .Error() == ErrorCode::InvalidArgument);
}

// 한 프레임에 여러 번 바뀌어도 다음 프레임에 한 번 본다.
TEST(WaitAttributeRatioTask_LooksWhileItKeepsChanging) {
    EffectWaitScene scene;
    REQUIRE(WaitAttributeRatioTask::Start(
        scene.Running(),
        {.numerator = scene.keys.mana, .denominator = scene.keys.maxHealth, .ratio = 0.3f},
        scene.Noting("low")));
    REQUIRE(RepeatTask::Start(scene.Running(), {.interval = 0.005f, .count = 100},
                              [&](const RepeatStep& step) noexcept {
                                  scene.SetMana(20.0f - 0.1f * static_cast<float>(step.index));
                              }));
    scene.Frame(0.02);
    scene.Frame(0.02);
    CHECK(scene.Noted("low"));
}

// 효과가 준 태그로 시작한 능력은 그 효과가 바꾼 수치를 이미 안다.
TEST(WaitAttributeChangeTask_DoesNotHearWhatStartedIt) {
    EffectWaitScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityTrigger trigger;
    trigger.kind = AbilityTriggerKind::TagAdded;
    trigger.tag = scene.assets.Tag(RootedTag);
    REQUIRE(scene.Edit(definition).triggers.TryPushBack(trigger));
    const AbilityHandle rooted = scene.Give(definition);
    float old = 0.0f;
    float now = 0.0f;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Activate && ability.GrantHandle() == rooted) {
            scene.Note("start");
            CHECK(WaitAttributeChangeTask::Start(ability, {.attribute = scene.keys.mana},
                                                 [&](const AttributeChange& change) noexcept {
                                                     old = change.old;
                                                     now = change.now;
                                                     scene.Note("changed");
                                                 }));
        }
    });
    const ObjectHandle effect = scene.Lasting();
    (void)scene.assets.Modifier(effect, "mana", AttributeOp::Add,
                                scene.assets.Leveled(effect, -10.0f));
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(effect).tags, RootedTag);
    (void)scene.Apply(effect);
    CHECK(scene.world.Current(scene.component, scene.keys.mana) == 40.0f);
    CHECK(scene.Noted("start"));
    scene.SetMana(30.0f);
    CHECK(scene.Noted("changed") && old == 40.0f && now == 20.0f);
    scene.probe.hook.Reset();
}

// 앞의 알림에서 시작했으면 아직 알리지 않은 변화도 이미 안다. 그 뒤에 또 바뀌면 시작할 때의 값과
// 견준다.
TEST(WaitAttributeChangeTask_CountsFromItsStart) {
    EffectWaitScene scene;
    const auto on = [&](const AttributeKey& attribute, auto function) noexcept {
        auto made =
            AbilitySystemComponent::AttributeWatcher::TryCreate(scene.world.system, Move(function));
        if (!made) {
            platform::Fatal("Test watcher could not be made");
        }

        auto watch = scene.Abilities().WatchAttribute(attribute, Move(made.Value()));
        if (!watch) {
            platform::Fatal("Test watcher could not be added");
        }

        return Move(watch.Value());
    };
    float old = 0.0f;
    bool changesAgain = false;
    const AbilityWatchHandle watch = on(scene.keys.health, [&](const AttributeChange&) noexcept {
        CHECK(WaitAttributeChangeTask::Start(scene.Running(), {.attribute = scene.keys.mana},
                                             [&](const AttributeChange& change) noexcept {
                                                 old = change.old;
                                                 scene.Note("mana");
                                             }));
        if (changesAgain) {
            scene.SetMana(5.0f);
        }
    });
    // 체력과 마나를 함께 바꾸는 효과다. 체력을 먼저 알린다.
    const ObjectHandle effect = scene.assets.Effect();
    (void)scene.assets.Modifier(effect, "health", AttributeOp::Add,
                                scene.assets.Leveled(effect, -10.0f));
    (void)scene.assets.Modifier(effect, "mana", AttributeOp::Add,
                                scene.assets.Leveled(effect, -10.0f));
    (void)scene.Apply(effect);
    CHECK(scene.Noted(""));
    scene.SetMana(30.0f);
    CHECK(scene.Noted("mana") && old == 40.0f);
    changesAgain = true;
    (void)scene.Apply(effect);
    CHECK(scene.Noted("mana") && old == 20.0f);
}

// 묶음이 떨어져 있는 동안은 맞지 않은 것이다. 다시 붙은 묶음이 맞으면 또 부른다.
TEST(WaitAttributeTasks_NoticeAReplacedSet) {
    EffectWaitScene scene;
    REQUIRE(WaitAttributeTask::Start(scene.Running(),
                                     {.attribute = scene.keys.mana, .value = 20.0f, .once = false},
                                     scene.Noting("value")));
    REQUIRE(WaitAttributeRatioTask::Start(scene.Running(),
                                          {.numerator = scene.keys.mana,
                                           .denominator = scene.keys.maxHealth,
                                           .ratio = 0.3f,
                                           .once = false},
                                          scene.Noting("ratio")));
    float old = 0.0f;
    REQUIRE(WaitAttributeChangeTask::Start(
        scene.Running(), {.attribute = scene.keys.mana, .once = false},
        [&](const AttributeChange& change) noexcept { old = change.old; }));
    scene.SetMana(10.0f);
    scene.Frame();
    CHECK(scene.Noted("value ratio") && old == 50.0f);
    AbilitySystemComponent& abilities = scene.Abilities();
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<ability_test::TestVitalsSet>()));
    REQUIRE(abilities.AddAttributeSet<ability_test::TestVitalsSet>());
    scene.Frame();
    CHECK(scene.Noted(""));
    const float fresh = scene.world.Current(scene.component, scene.keys.mana);
    REQUIRE(fresh > 20.0f);
    scene.SetMana(10.0f);
    scene.Frame();
    CHECK(scene.Noted("value ratio") && old == fresh);
}

// 어느 할당이 실패해도 기다리던 것이 남지 않는다.
TEST(WaitTasks_StartWholeOrNotAtAll) {
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        EffectWaitScene scene;
        const ObjectHandle lasting = scene.Lasting();
        const AbilityEffectHandle attached = scene.Apply(lasting).effect;
        const AbilityEffectQuery query = scene.Tagged(TeamTag);
        const ObjectHandle team = scene.Lasting();
        scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(team).tags, TeamTag);
        const detail::AbilitySystemState& state = scene.world.State(scene.component);
        const usize slots = state.WorldState()->schedule.SlotCount();
        scene.world.memory.FailOnAttempt(attempt);
        auto change = WaitAttributeChangeTask::Start(
            scene.Running(), {.attribute = scene.keys.mana},
            [&](const AttributeChange&) noexcept { scene.Note("change"); });
        auto ratio = WaitAttributeRatioTask::Start(
            scene.Running(),
            {.numerator = scene.keys.mana, .denominator = scene.keys.maxHealth, .ratio = 0.3f},
            scene.Noting("ratio"));
        auto effect =
            WaitEffectTask::Start(scene.Running(), {.query = &query}, scene.Hearing("effect"));
        auto removed = WaitEffectRemovedTask::Start(
            scene.Running(), attached,
            [&](AbilityEffectRemoval) noexcept { scene.Note("removed"); });
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        for (const ErrorCode error :
             {change.Error(), ratio.Error(), effect.Error(), removed.Error()}) {
            CHECK(error == ErrorCode::None || error == ErrorCode::OutOfMemory);
            failures += error == ErrorCode::None ? 0u : 1u;
        }

        CHECK(state.WorldState()->schedule.SlotCount() == slots + (ratio ? 1u : 0u));
        scene.SetMana(10.0f);
        CHECK(scene.Noted(change ? "change" : ""));
        scene.Frame();
        CHECK(scene.Noted(ratio ? "ratio" : ""));
        (void)scene.Apply(team);
        CHECK(scene.Noted(effect ? "effect" : ""));
        REQUIRE(scene.Abilities().RemoveEffect(attached));
        CHECK(scene.Noted(removed ? "removed" : "") && scene.Running().IsActive());
    }

    CHECK(failures > 0);
}

// 수치의 함수가 컴포넌트를 World에서 빼도 된다.
TEST(WaitAttributeTasks_FunctionMayRemoveTheComponent) {
    EffectWaitScene scene;
    REQUIRE(WaitAttributeTask::Start(
        scene.Running(), {.attribute = scene.keys.mana, .value = 20.0f}, [&]() noexcept {
            scene.Note("left");
            scene.LeaveNow();
        }));
    REQUIRE(WaitAttributeChangeTask::Start(
        scene.Running(), {.attribute = scene.keys.mana},
        [&](const AttributeChange&) noexcept { scene.Note("bad"); }));
    scene.SetMana(1.0f);
    CHECK(scene.Noted("left"));
}

// 나눌 수 없는 동안은 앞의 답을 둔다.
TEST(WaitAttributeRatioTask_KeepsTheAnswerOverZero) {
    EffectWaitScene scene;
    scene.Set(scene.keys.maxHealth, 0.0f);
    scene.SetMana(10.0f);
    REQUIRE(WaitAttributeRatioTask::Start(scene.Running(),
                                          {.numerator = scene.keys.mana,
                                           .denominator = scene.keys.maxHealth,
                                           .ratio = 0.3f,
                                           .once = false},
                                          scene.Noting("low")));
    const auto after = [&](float mana, float maximum) noexcept {
        scene.SetMana(mana);
        scene.Set(scene.keys.maxHealth, maximum);
        scene.Frame();
    };
    after(11.0f, 0.0f);
    CHECK(scene.Noted(""));
    after(10.0f, 100.0f);
    CHECK(scene.Noted("low"));
    after(90.0f, 0.0f);
    after(10.0f, 100.0f);
    CHECK(scene.Noted(""));
    after(90.0f, 100.0f);
    after(10.0f, 100.0f);
    CHECK(scene.Noted("low"));
}

// --- 효과 ---

TEST(WaitEffectTask_HearsBothSides) {
    EffectWaitScene scene;
    (void)scene.Other();
    const auto listen = [&](When when, StringView word) noexcept {
        return WaitEffectTask::Start(scene.Running(), {.when = when, .once = false},
                                     scene.Hearing(word))
            .IsOk();
    };
    REQUIRE(listen(When::Received, "got") && listen(When::Given, "gave") &&
            listen(When::Blocked, "blocked"));
    auto once = WaitEffectTask::Start(scene.Running(), {}, scene.Hearing("once"));
    REQUIRE(once);
    // 즉시 효과의 실행은 따로 오지 않는다.
    const ObjectHandle instant = scene.assets.Effect();
    (void)scene.assets.Modifier(instant, "mana", AttributeOp::Add);
    (void)scene.Apply(instant);
    CHECK(scene.Noted("got once gave") && once.Value()->IsFinished());
    (void)scene.ApplyTo(scene.otherSystem, scene.Lasting());
    CHECK(scene.Noted("gave"));
    // 주기마다의 실행은 고른 것만 듣는다.
    (void)scene.Apply(scene.Periodic());
    scene.Frame(1.5);
    CHECK(scene.Noted("got gave"));
    CHECK(WaitEffectTask::Start(scene.Running(), {.target = scene.world.Spawn()},
                                scene.Hearing("bad"))
              .Error() == ErrorCode::NotFound);
}

TEST(WaitEffectTask_MayHearPeriods) {
    EffectWaitScene scene;
    uint32 got = 0;
    uint32 gave = 0;
    REQUIRE(WaitEffectTask::Start(scene.Running(), {.periodic = true, .once = false},
                                  [&](const AbilityEffectEvent&) noexcept { ++got; }));
    REQUIRE(WaitEffectTask::Start(scene.Running(),
                                  {.when = When::Given, .periodic = true, .once = false},
                                  [&](const AbilityEffectEvent&) noexcept { ++gave; }));
    // 붙은 것과 바로 한 번 실행한 것이다.
    (void)scene.Apply(scene.Periodic());
    CHECK(got == 2 && gave == 2);
    scene.Frame(2.5);
    CHECK(got == 4 && gave == 4);
    const ObjectHandle instant = scene.assets.Effect();
    (void)scene.assets.Modifier(instant, "mana", AttributeOp::Add);
    (void)scene.Apply(instant);
    CHECK(got == 5 && gave == 5);
    CHECK(WaitEffectTask::Start(scene.Running(), {.when = When::Blocked, .periodic = true},
                                scene.Hearing("bad"))
              .Error() == ErrorCode::InvalidArgument);
}

TEST(WaitEffectTask_FollowsTheQuery) {
    EffectWaitScene scene;
    const ObjectHandle fire = scene.assets.Effect();
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(fire).tags, TeamTag);
    const ObjectHandle ice = scene.assets.Effect();
    {
        // 질의는 베낀다.
        AbilityEffectQuery query = scene.Tagged(TeamTag);
        REQUIRE(WaitEffectTask::Start(scene.Running(), {.query = &query, .once = false},
                                      scene.Hearing("fire")));
        query.all = true;
        query.assetTags = tags::ResolvedTagRequirements(scene.world.dictionary, scene.world.system);
    }

    (void)scene.Apply(ice);
    CHECK(scene.Noted(""));
    (void)scene.Apply(fire);
    CHECK(scene.Noted("fire"));

    const auto refuses = [&](const AbilityEffectQuery& query) noexcept {
        return WaitEffectTask::Start(scene.Running(), {.query = &query}, scene.Hearing("bad"))
                   .Error() == ErrorCode::InvalidArgument;
    };
    CHECK(refuses(AbilityEffectQuery(scene.world.dictionary, scene.world.system)));
    // 다른 사전으로 태그를 고르는 질의다. 태그를 묻지 않으면 사전은 상관없다.
    ability_test::EffectScene other;
    AbilityEffectQuery foreign = AbilityEffectQuery::All(other.dictionary, scene.world.system);
    CHECK(WaitEffectTask::Start(scene.Running(), {.query = &foreign}, scene.Hearing("any")));
    tags::TagRequirements requirements(scene.world.system);
    other.AddTag(requirements.required, TeamTag);
    REQUIRE(foreign.assetTags.Read(requirements));
    CHECK(refuses(foreign));
}

// 원본과 대상이 그때 가졌던 태그를 본다.
TEST(WaitEffectTask_ShowsTheTags) {
    EffectWaitScene scene;
    (void)scene.Other();
    scene.AddOwned(RootedTag);
    const tags::TagId rooted = scene.world.Tag(RootedTag);
    REQUIRE(WaitEffectTask::Start(scene.Running(), {.when = When::Given, .once = false},
                                  [&](const AbilityEffectEvent& event) noexcept {
                                      CHECK(event.SourceTags().Has(rooted));
                                      scene.Note(event.TargetTags().Has(rooted) ? "rooted"
                                                                                : "free");
                                  }));
    const ObjectHandle effect = scene.assets.Effect();
    (void)scene.Apply(effect);
    (void)scene.ApplyTo(scene.otherSystem, effect);
    CHECK(scene.Noted("rooted free"));
}

TEST(WaitEffectTask_HearsWhatWasBlocked) {
    EffectWaitScene scene;
    const ObjectHandle fire = scene.Lasting();
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(fire).tags, TeamTag);
    const ObjectHandle immunity = scene.Lasting();
    scene.assets.AddTag(
        scene.assets.AddQuery(scene.assets.AddRule<EffectImmunity>(immunity).queries)
            .assetTags.required,
        TeamTag);
    const AbilityEffectHandle guard = scene.Apply(immunity).effect;
    const AbilityEffectQuery query = scene.Tagged(TeamTag);
    REQUIRE(WaitEffectTask::Start(scene.Running(), {.when = When::Blocked, .query = &query},
                                  [&](const AbilityEffectEvent& event) noexcept {
                                      CHECK(event.effect == guard);
                                      scene.Note("blocked");
                                  }));
    CHECK(scene.Apply(fire).refusal == AbilityEffectRefusal::Immune);
    CHECK(scene.Noted("blocked"));
    (void)scene.Apply(fire);
    CHECK(scene.Noted(""));
}

// 들은 함수가 같은 효과를 또 적용하면 한도에서 끊긴다.
TEST(WaitEffectTask_StopsWhenTooDeep) {
    EffectWaitScene scene;
    AbilityLogs logs;
    const ObjectHandle instant = scene.assets.Effect();
    (void)scene.assets.Modifier(instant, "mana", AttributeOp::Add);
    const auto spec = scene.Abilities().MakeEffectSpec(scene.assets.Built(instant),
                                                       AbilityTemplateSet::Root, 1.0f);
    REQUIRE(spec);
    uint32 calls = 0;
    AbilityEffectRefusal deepest = AbilityEffectRefusal::None;
    REQUIRE(WaitEffectTask::Start(
        scene.Running(), {.once = false}, [&](const AbilityEffectEvent&) noexcept {
            ++calls;
            const auto again = scene.Abilities().ApplyEffect(spec.Value());
            if (again && again.Value().refusal != AbilityEffectRefusal::None) {
                deepest = again.Value().refusal;
            }
        }));
    REQUIRE(scene.Abilities().ApplyEffect(spec.Value()));
    CHECK(calls == detail::AbilityWorldState::MaxDepth);
    CHECK(deepest == AbilityEffectRefusal::TooDeep && logs.Took(1));
}

// --- 효과 하나 ---

// 효과를 지우는 가운데 그 효과를 가진 컴포넌트가 떠나도 한 번 듣는다.
TEST(WaitEffectRemovedTask_HearsWhenTheComponentLeavesMeanwhile) {
    EffectWaitScene scene;
    (void)scene.Other();
    const ObjectHandle effect = scene.Lasting();
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(effect).tags, RootedTag);
    const AbilityEffectHandle attached = scene.ApplyTo(scene.otherSystem, effect).effect;
    uint32 calls = 0;
    AbilityEffectRemoval told = AbilityEffectRemoval::None;
    REQUIRE(WaitEffectRemovedTask::Start(scene.Running(), attached,
                                         [&](AbilityEffectRemoval removal) noexcept {
                                             ++calls;
                                             told = removal;
                                         }));
    auto stacks = WaitEffectStacksTask::Start(scene.Running(), attached,
                                              [](const AbilityEffectEvent&) noexcept {});
    REQUIRE(stacks);
    auto leave = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept {
            CHECK(scene.world.world->DestroyComponent(scene.otherSystem));
            CHECK(scene.world.world->Settle());
        });
    REQUIRE(leave);
    const auto watch =
        scene.world.Abilities(scene.otherSystem)
            .WatchTag(scene.world.Tag(RootedTag), TagWatchKind::Presence, Move(leave.Value()));
    REQUIRE(watch);
    (void)scene.world.Abilities(scene.otherSystem).RemoveEffect(attached);
    CHECK(calls == 1 && told == AbilityEffectRemoval::Removed);
    CHECK(stacks.Value()->IsFinished() && scene.Running().IsActive());
}

TEST(WaitEffectRemovedTask_TellsWhy) {
    EffectWaitScene scene;
    AbilityEffectRemoval told = AbilityEffectRemoval::None;
    uint32 calls = 0;
    const auto wait = [&](const AbilityEffectHandle& effect) noexcept {
        told = AbilityEffectRemoval::None;
        return WaitEffectRemovedTask::Start(scene.Running(), effect,
                                            [&](AbilityEffectRemoval removal) noexcept {
                                                told = removal;
                                                ++calls;
                                            });
    };
    const AbilityEffectHandle lasting = scene.Apply(scene.Lasting()).effect;
    auto removed = wait(lasting);
    REQUIRE(removed);
    CHECK(calls == 0);
    REQUIRE(scene.Abilities().RemoveEffect(lasting));
    CHECK(calls == 1 && told == AbilityEffectRemoval::Removed && removed.Value()->IsFinished());
    // 이미 없으면 시작하면서 부른다.
    auto gone = wait(lasting);
    CHECK(gone && gone.Value()->IsFinished() && calls == 2 && told == AbilityEffectRemoval::None);

    const ObjectHandle timed = scene.assets.Effect();
    scene.assets.SetDuration(timed, 0.5f);
    REQUIRE(wait(scene.Apply(timed).effect));
    scene.Frame(1.0);
    CHECK(calls == 3 && told == AbilityEffectRemoval::Expired);

    // 효과를 가진 다른 컴포넌트가 떠난다.
    (void)scene.Other();
    REQUIRE(wait(scene.ApplyTo(scene.otherSystem, scene.Lasting()).effect));
    REQUIRE(scene.world.world->DestroyComponent(scene.otherSystem) && scene.world.world->Settle());
    CHECK(calls == 4 && told == AbilityEffectRemoval::ComponentLeft);
    // 즉시 효과는 붙지 않는다.
    CHECK(wait(scene.Apply(scene.assets.Effect()).effect).Error() == ErrorCode::InvalidArgument);
    CHECK(calls == 4);
}

TEST(WaitEffectStacksTask_CountsUntilItIsGone) {
    EffectWaitScene scene;
    const ObjectHandle mark = scene.Lasting();
    scene.assets.Edit(mark).stacking = EffectStacking::ByTarget;
    const AbilityEffectHandle attached = scene.Apply(mark).effect;
    uint32 old = 0;
    uint32 now = 0;
    uint32 calls = 0;
    const auto count = [&](const AbilityEffectEvent& event) noexcept {
        old = event.oldStacks;
        now = event.stacks;
        ++calls;
    };
    auto task = WaitEffectStacksTask::Start(scene.Running(), attached, count);
    REQUIRE(task);
    CHECK(calls == 0 && scene.Apply(mark).effect == attached);
    CHECK(calls == 1 && old == 1 && now == 2);
    (void)scene.Apply(mark);
    REQUIRE(scene.Abilities().RemoveEffect(attached, 1));
    CHECK(calls == 3 && old == 3 && now == 2 && task.Value()->IsActive());
    REQUIRE(scene.Abilities().RemoveEffect(attached));
    CHECK(calls == 3 && task.Value()->IsFinished());
    CHECK(WaitEffectStacksTask::Start(scene.Running(), attached, count).Error() ==
          ErrorCode::NotFound);
    CHECK(WaitEffectStacksTask::Start(scene.Running(), {}, count).Error() == ErrorCode::NotFound);
}

} // namespace ability_wait_effect_task_tests_file
} // namespace rocks::test
