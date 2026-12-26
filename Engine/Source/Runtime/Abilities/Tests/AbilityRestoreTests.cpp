#include "../Private/ActiveEffectList.h"
#include "AbilitySaveTestSupport.h"

#include <Abilities/AbilityCueNotice.h>
#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/AbilityTrigger.h>
#include <Abilities/AbilityTriggerKind.h>
#include <Abilities/EffectAbilityGrant.generated.h>
#include <Abilities/EffectAbilityGrant.h>
#include <Abilities/EffectGrantAbilities.generated.h>
#include <Abilities/EffectGrantAbilities.h>
#include <Abilities/EffectRuleContext.h>
#include <Abilities/IAbilityCueSink.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <AbilitiesTestFixtures/TestEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestEffectRule.h>
#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Gameplay/GameplayTypes.h>

// 저장한 상태를 되돌리는 차례, 거절, 그 사이에 도는 게임 코드, 할당 실패다(Docs/Design/Abilities
// 10.3절).
namespace rocks::test {

namespace ability_restore_tests_file {

namespace {

using abilities_fixture::TestEffectRule;
using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::AddAbilities;
using ability_test::EffectEvents;
using ability_test::Same;
using ability_test::SaveScene;
using ability_test::SetSpec;
using ability_test::StartingSpec;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestRuleCall;
using ability_test::TestVitalsSet;
using Kind = AbilityEffectEventKind;

constexpr StringView Rooted = SaveScene::Rooted;
constexpr StringView Team = SaveScene::Team;

struct RestoreScene : SaveScene {
    // component의 효과 알림에 function을 건다.
    template <class Function>
    AbilityWatchHandle WatchEffects(ObjectHandle component, Function function) noexcept {
        auto made = AbilitySystemComponent::EffectWatcher::TryCreate(world.system, Move(function));
        auto watch = made ? world.Abilities(component).WatchEffects(Move(made.Value()))
                          : Result<AbilityWatchHandle>::Failure(made.Error());
        if (!watch) {
            platform::Fatal("Test watcher could not be added");
        }

        return Move(watch.Value());
    }

    // 능력을 바꾸는 함수를 건다.
    template <class Function>
    void OnCall(Function function) noexcept {
        auto made = decltype(probe.hook)::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test function could not be made");
        }

        probe.hook = Move(made.Value());
    }

    template <class Function>
    void OnRule(Function function) noexcept {
        auto made = decltype(rules.hook)::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test function could not be made");
        }

        rules.hook = Move(made.Value());
    }

    // effect가 붙어 있는 동안 definition을 준다.
    void Gives(ObjectHandle effect, ObjectHandle definition) noexcept {
        EffectGrantAbilities& rule = assets.AddRule<EffectGrantAbilities>(effect);
        const ObjectHandle grant = assets.Sub<EffectAbilityGrant>(rule.Handle());
        assets.Link<EffectAbilityGrant>(grant, assets.Get<EffectAbilityGrant>(grant).ability,
                                        definition);
        assets.Append<EffectGrantAbilities>(rule.Handle(), rule.grants, grant);
    }

    void AddTrigger(ObjectHandle definition, AbilityTriggerKind kind, StringView tag) noexcept {
        AbilityTrigger trigger;
        trigger.kind = kind;
        trigger.tag = assets.Tag(tag);
        if (!assets.EditDefinition(definition).triggers.TryPushBack(trigger)) {
            platform::Fatal("Test trigger could not be added");
        }
    }

    // component를 World에서 바로 뺀다. 뒤에는 쓰지 못한다.
    void Leave(ObjectHandle component) noexcept {
        if (!world.world->DestroyComponent(component) || !world.world->Settle()) {
            platform::Fatal("Test component did not leave the World");
        }
    }
};

// 받은 신호의 종류를 적는다.
class CueKinds final : public IAbilityCueSink {
public:
    static constexpr usize Capacity = 16;

    void HandleCue(World&, const AbilityCueNotice& notice) noexcept override {
        if (count < Capacity) {
            seen[count] = notice.event;
            magnitudes[count] = notice.parameters.rawMagnitude;
        }

        ++count;
    }

    void PreloadCues(const tags::TagIdSet&) noexcept override {
    }

    // 지난 확인 뒤 받은 것이 정확히 events인지다. 본 것은 비운다.
    bool Took(std::initializer_list<AbilityCueEvent> events) noexcept {
        bool matched = count == events.size();
        usize index = 0;
        for (const AbilityCueEvent event : events) {
            matched = matched && seen[index] == event;
            ++index;
        }

        count = 0;
        return matched;
    }

    AbilityCueEvent seen[Capacity]{};
    float magnitudes[Capacity]{};
    usize count = 0;
};

} // namespace

// --- 알림 ---

TEST(AbilityRestore_TellsWhatChanged) {
    RestoreScene scene;
    AbilityLogs logs;
    const ObjectHandle wings = scene.Buff("maxHealth", 50.0f);
    scene.Grants(wings, Team);
    scene.Gives(wings, scene.assets.Definition());
    const ObjectHandle attack = scene.assets.Definition();
    scene.Start();
    (void)scene.Grant(scene.owner, attack);
    (void)scene.Attach(scene.owner, wings);
    REQUIRE(scene.world.Abilities(scene.owner).TryActivate(scene.Given(scene.owner)[0]));
    const AbilitySaveState saved = scene.Save(scene.owner);
    // 도는 능력은 받은 것만 남는다.
    REQUIRE(saved.abilities.Size() == 1 && saved.effects.Size() == 1);

    EffectEvents events;
    const AbilityWatchHandle effects = scene.WatchEffects(
        scene.owner, [&events](const AbilityEffectEvent& event) noexcept { events.Add(event); });
    uint32 tagChanges = 0;
    auto tagWatcher = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&tagChanges](const TagCountChange&) noexcept { ++tagChanges; });
    REQUIRE(tagWatcher);
    AbilitySystemComponent& abilities = scene.world.Abilities(scene.owner);
    const auto tagWatch =
        abilities.WatchTag(scene.world.Tag(Team), TagWatchKind::Count, Move(tagWatcher.Value()));
    REQUIRE(tagWatch);
    scene.journal.Clear();
    scene.Record(scene.owner);
    CHECK(scene.Restore(scene.owner, saved).IsClean());
    // 효과가 주는 능력이 먼저다. 도는 것은 취소되고 다시 시작하지 않는다.
    CHECK(scene.journal.Took("end1! Ended1! removed1 Removed1 removed2 Removed2 "
                             "granted3 Granted3 granted4 Granted4"));
    CHECK(events.Took({Kind::Removed, Kind::Restored}));
    CHECK(events.seen[0].removal == AbilityEffectRemoval::Restored);
    CHECK(events.seen[1].stacks == 1 && !events.seen[1].inhibited);
    const Array<AbilityEffectHandle> attached = scene.Effects(scene.owner);
    REQUIRE(attached.Size() == 1);
    CHECK(events.seen[1].effect == attached[0]);
    // 처음과 끝이 같은 태그는 알리지 않는다.
    CHECK(tagChanges == 0 && abilities.TagCount(scene.world.Tag(Team)) == 1);
    const Array<AbilityHandle> given = scene.Given(scene.owner);
    REQUIRE(given.Size() == 2);
    CHECK(abilities.AbilityGrantingEffect(given[0]) == attached[0]);
    CHECK(abilities.AbilityGrantingEffect(given[1]).IsNull());
    CHECK(!abilities.IsAbilityActive(given[0]) && !abilities.IsAbilityActive(given[1]));
    CHECK(logs.Took(0));
}

TEST(AbilityRestore_CuesComeBackWithoutTheStart) {
    RestoreScene scene;
    CueKinds cues;
    const ObjectHandle burn = scene.Buff("maxHealth", 50.0f);
    const ObjectHandle cue = scene.assets.Sub<EffectCue>(burn);
    scene.assets.AddTag(scene.assets.Get<EffectCue>(cue).tags, Rooted);
    scene.assets.Get<EffectCue>(cue).magnitude = scene.assets.Vital("maxHealth");
    scene.assets.Append<AbilityEffect>(burn, scene.assets.Edit(burn).cues, cue);
    scene.Start();
    REQUIRE(scene.Subsystem().SetCueSink(cues));
    (void)scene.Attach(scene.owner, burn);
    CHECK(cues.Took({AbilityCueEvent::Started, AbilityCueEvent::Active}));
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean());
    CHECK(cues.Took({AbilityCueEvent::Active}) && cues.magnitudes[0] == 50.0f);
    CHECK(scene.world.Abilities(second).TagCount(scene.world.Tag(Rooted)) == 1);
    CHECK(scene.Restore(scene.owner, saved).IsClean());
    CHECK(cues.Took({AbilityCueEvent::Removed, AbilityCueEvent::Active}));
    // 돌아온 신호도 효과가 떨어지면 끝난다.
    REQUIRE(scene.world.Abilities(second).RemoveEffect(scene.Effects(second)[0]));
    CHECK(cues.Took({AbilityCueEvent::Removed}));
    scene.Subsystem().ClearCueSink(cues);
}

// 규칙이 억제를 바꾼 효과의 신호는 바뀐 뒤의 것만 간다. 처음 켜는 신호는 오지 않는다.
TEST(AbilityRestore_CuesFollowTheRules) {
    RestoreScene scene;
    CueKinds cues;
    const ObjectHandle burn = scene.Buff("maxHealth", 50.0f);
    (void)scene.assets.AddRule<TestEffectRule>(burn);
    const ObjectHandle cue = scene.assets.Sub<EffectCue>(burn);
    scene.assets.AddTag(scene.assets.Get<EffectCue>(cue).tags, Rooted);
    scene.assets.Append<AbilityEffect>(burn, scene.assets.Edit(burn).cues, cue);
    scene.Start();
    REQUIRE(scene.Subsystem().SetCueSink(cues));
    (void)scene.Attach(scene.owner, burn);
    const AbilitySaveState works = scene.Save(scene.owner);
    cues.count = 0;
    scene.rules.attaches = false;
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, works).IsClean() && cues.Took({}));
    const AbilitySaveState waits = scene.Save(second);
    REQUIRE(waits.effects.Size() == 1 && waits.effects[0].inhibitedByRule);
    scene.rules.attaches = true;
    const ObjectHandle third = scene.Fresh();
    CHECK(scene.Restore(third, waits).IsClean() && cues.Took({AbilityCueEvent::Active}));
    // 그 뒤에 떨어지면 보통 때와 같다.
    REQUIRE(scene.world.Abilities(third).RemoveEffect(scene.Effects(third)[0]));
    CHECK(cues.Took({AbilityCueEvent::Removed}));
    scene.Subsystem().ClearCueSink(cues);
}

// --- 다른 컴포넌트 ---

// 이 컴포넌트의 수치를 읽는 다른 컴포넌트의 감시자는 복구가 끝난 뒤에 듣는다. 가운데서 들으면 반만
// 돌아온 상태를 바꿀 수 있다.
TEST(AbilityRestore_OthersHearAfterwards) {
    RestoreScene scene;
    AbilityLogs logs;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    const ObjectHandle follow = scene.assets.Effect();
    (void)scene.assets.Modifier(
        follow, "mana", AttributeOp::Add,
        scene.assets.FromAttribute(follow, "maxHealth", AttributeCaptureSide::Source));
    scene.assets.Edit(follow).durationPolicy = EffectDurationPolicy::Infinite;
    scene.Start();
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    const ObjectHandle other = scene.Fresh();
    (void)scene.Attach(other, scene.SpecFrom(second, follow));
    CHECK(scene.Mana(other) == 150.0f);

    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    uint32 told = 0;
    auto made = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&](const AttributeChange& change) noexcept {
            ++told;
            if (told == 1) {
                CHECK(change.now == 200.0f);
                // 능력은 아직 돌아오지 않아 저장할 수 없다.
                CHECK(abilities.SaveState().Error() == ErrorCode::Busy);
                CHECK(abilities.RemoveEffect(scene.Effects(second)[0]));
            }
        });
    REQUIRE(made);
    const auto watch =
        scene.world.Abilities(other).WatchAttribute(scene.keys.mana, Move(made.Value()));
    REQUIRE(watch);
    CHECK(scene.Restore(second, saved).IsClean());
    CHECK(told == 2 && scene.Effects(second).IsEmpty());
    CHECK(scene.MaxHealth(second) == 100.0f && scene.Mana(other) == 150.0f && logs.Took(0));
}

// --- 게임 규칙 ---

// 주기 효과는 읽는 수치를 듣지 않는다. 그래도 돌아왔다고 알릴 때는 돌아온 수치로 셈한 크기다.
TEST(AbilityRestore_PeriodicMagnitudesReadRestoredValues) {
    RestoreScene scene;
    const ObjectHandle drain = scene.assets.Effect();
    (void)scene.assets.Modifier(
        drain, "mana", AttributeOp::Add,
        scene.assets.FromAttribute(drain, "maxHealth", AttributeCaptureSide::Target));
    scene.assets.SetDuration(drain, 10.0f);
    scene.assets.Edit(drain).period.value = 2.0f;
    scene.assets.Edit(drain).executeOnApply = false;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    scene.Start();
    (void)scene.Attach(scene.owner, drain);
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    float magnitude = 0.0f;
    const AbilityWatchHandle watch =
        scene.WatchEffects(second, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Restored && magnitude == 0.0f) {
                (void)scene.world.State(second).Effects().ForEach(
                    [&](const detail::ActiveEffect& effect) noexcept {
                        if (effect.HasPeriod()) {
                            magnitude = effect.Spec().Modifiers()[0].stacked;
                        }

                        return Result<void>::Success();
                    });
            }
        });
    CHECK(scene.Restore(second, saved).IsClean() && magnitude == 150.0f);
}

// 규칙이 돌아온 수치를 복구하기 전의 값으로 되돌려도 묶음은 그 변화를 듣는다. 화면이 아는 값은
// 그대로다.
TEST(AbilityRestore_SetsHearWhatRulesChange) {
    RestoreScene scene;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    (void)scene.assets.AddRule<TestEffectRule>(buff);
    scene.Start();
    (void)scene.Attach(scene.owner, buff);
    REQUIRE(scene.world.Abilities(scene.owner).SetAttributeBase(scene.keys.mana, 80.0f));
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    uint32 told = 0;
    auto made = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&told](const AttributeChange&) noexcept { ++told; });
    REQUIRE(made);
    const auto watch = abilities.WatchAttribute(scene.keys.mana, Move(made.Value()));
    REQUIRE(watch);
    TestVitalsSet& vitals = scene.world.Attached<TestVitalsSet>(second);
    const uint32 changes = vitals.currentChanges;
    vitals.currentHook = [](TestVitalsSet&, const AttributeKey&, float old, float now) {
        CHECK(old == 80.0f && now == 50.0f);
    };
    scene.OnRule([&](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Attached && context.IsRestored()) {
            CHECK(abilities.SetAttributeBase(scene.keys.mana, 50.0f));
        }
    });
    CHECK(scene.Restore(second, saved).IsClean());
    scene.rules.hook.Reset();
    vitals.currentHook = nullptr;
    CHECK(vitals.currentChanges == changes + 1 && told == 0 && scene.Mana(second) == 50.0f);
}

TEST(AbilityRestore_RulesAttachAfterTheValues) {
    RestoreScene scene;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    (void)scene.assets.AddRule<TestEffectRule>(buff);
    scene.Start();
    (void)scene.Attach(scene.owner, buff);
    scene.AddLoose(scene.owner, Team);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    uint32 attached = 0;
    scene.OnRule([&](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Attached) {
            ++attached;
            CHECK(context.IsRestored() && scene.MaxHealth(second) == 150.0f);
            CHECK(scene.world.Abilities(second).TagCount(scene.world.Tag(Team)) == 1);
        }
    });
    scene.rules.count = 0;
    CHECK(scene.Restore(second, saved).IsClean());
    // 이미 일어난 일이라 조건을 묻지도, 적용을 알리지도 않는다.
    CHECK(attached == 1 && scene.rules.count == 3);
    CHECK(scene.rules.seen[0].call == TestRuleCall::CreateState);
    CHECK(scene.rules.seen[1].call == TestRuleCall::Attached);
    CHECK(scene.rules.seen[2].call == TestRuleCall::InhibitionChanged);
    CHECK(!scene.rules.seen[2].inhibited);
    scene.rules.hook.Reset();

    // 새로 붙는 효과는 돌아온 것이 아니다.
    scene.OnRule([&](TestRuleCall call, EffectRuleContext& context) noexcept {
        CHECK(call != TestRuleCall::Attached || !context.IsRestored());
    });
    (void)scene.Attach(second, buff);
    scene.rules.hook.Reset();
}

// 규칙이 억제하는지는 저장한 것이 아니라 지금의 답이다.
TEST(AbilityRestore_RulesDecideAgain) {
    RestoreScene scene;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    (void)scene.assets.AddRule<TestEffectRule>(buff);
    scene.Start();
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState works = scene.Save(scene.owner);
    scene.rules.attaches = false;
    CHECK(scene.Restore(scene.owner, works).IsClean() && scene.MaxHealth(scene.owner) == 100.0f);
    const AbilitySaveState waits = scene.Save(scene.owner);
    REQUIRE(waits.effects.Size() == 1);
    CHECK(waits.effects[0].inhibitedByRule && !works.effects[0].inhibitedByRule);
    scene.rules.attaches = true;
    CHECK(scene.Restore(scene.owner, waits).IsClean() && scene.MaxHealth(scene.owner) == 150.0f);
    CHECK(Same(works, scene.Save(scene.owner)));
}

// 함께 떨어지기로 한 효과는 돌아온 뒤에도 함께 떨어진다.
TEST(AbilityRestore_LinkedEffectsEndTogether) {
    RestoreScene scene;
    const ObjectHandle slow = scene.Buff("mana", -10.0f);
    const ObjectHandle curse = scene.Buff("maxHealth", 50.0f);
    scene.assets.AddLink(scene.assets.AddRule<EffectAdditional>(curse), slow).endWithOwner = true;
    scene.Start();
    const AbilityEffectHandle original = scene.Attach(scene.owner, curse);
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 2);
    const AssetId curseId = scene.assets.Edit(curse).Id();
    const usize owner = saved.effects[0].effect.asset == curseId ? 0 : 1;
    REQUIRE(saved.effects[owner].linked.Size() == 1);
    CHECK(saved.effects[owner].linked[0].effect == 1 - owner);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.Mana(second) == 40.0f);
    CHECK(Same(saved, scene.Save(second)));
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    for (const AbilityEffectHandle& effect : scene.Effects(second)) {
        if (abilities.EffectData(effect)->asset == curseId) {
            CHECK(abilities.RemoveEffect(effect));
            break;
        }
    }

    CHECK(scene.Effects(second).IsEmpty() && scene.Mana(second) == 50.0f);
    CHECK(scene.world.Abilities(scene.owner).HasEffect(original));

    // 엉뚱한 번호는 버린다.
    AbilitySaveState broken = scene.Save(scene.owner);
    broken.effects[owner].linked[0].effect = 7;
    REQUIRE(broken.effects[1 - owner].linked.TryPushBack(
        AbilitySavedLink{.effect = static_cast<uint32>(1 - owner)}));
    CHECK(scene.Restore(second, broken).IsClean());
    const AbilitySaveState again = scene.Save(second);
    REQUIRE(again.effects.Size() == 2);
    CHECK(again.effects[0].linked.IsEmpty() && again.effects[1].linked.IsEmpty());
}

// --- 능력 ---

TEST(AbilityRestore_AbilitiesStartAsIfTheTagsWereThere) {
    RestoreScene scene;
    const ObjectHandle passive = scene.assets.Definition();
    scene.assets.EditDefinition(passive).passive = true;
    const ObjectHandle present = scene.assets.Definition();
    scene.AddTrigger(present, AbilityTriggerKind::TagPresent, Team);
    const ObjectHandle added = scene.assets.Definition();
    scene.AddTrigger(added, AbilityTriggerKind::TagAdded, Team);
    const ObjectHandle buff = scene.Buff("mana", 1.0f);
    scene.Grants(buff, Team);
    scene.Start();
    (void)scene.Grant(scene.owner, passive);
    (void)scene.Grant(scene.owner, present);
    (void)scene.Grant(scene.owner, added);
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.abilities.Size() == 3);

    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean());
    AbilitySystemComponent& restored = scene.world.Abilities(second);
    const Array<AbilityHandle> given = scene.Given(second);
    REQUIRE(given.Size() == 3);
    CHECK(restored.IsAbilityActive(given[0]) && restored.IsAbilityActive(given[1]));
    CHECK(!restored.IsAbilityActive(given[2]));
    // 그 뒤에 태그를 잃고 얻으면 보통 때와 같다.
    REQUIRE(restored.RemoveEffect(scene.Effects(second)[0]));
    CHECK(!restored.IsAbilityActive(given[1]));
    scene.AddLoose(second, Team);
    CHECK(restored.IsAbilityActive(given[1]) && restored.IsAbilityActive(given[2]));
}

// 시작하기 전에 복구한 컴포넌트는 처음 효과와 처음 능력을 걸지 않는다.
TEST(AbilityRestore_ReplacesTheStart) {
    RestoreScene scene;
    AbilityLogs logs;
    const ObjectHandle first = scene.Buff("maxHealth", 50.0f);
    const ObjectHandle later = scene.Buff("mana", 5.0f);
    const ObjectHandle ability = scene.assets.Definition();
    scene.Start();
    (void)scene.Attach(scene.owner, later);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
    const StartingSpec effects[] = {{scene.assets.Edit(first).Id()}};
    const StartingSpec abilities[] = {{scene.assets.EditDefinition(ability).Id()}};
    const ObjectHandle second = AddAbilities(
        *scene.world.world, scene.world.Spawn(), Span<const SetSpec>(&vitals, 1),
        Span<const StartingSpec>(effects, 1), {}, Span<const StartingSpec>(abilities, 1));
    CHECK(scene.world.Abilities(second).SaveState().Error() == ErrorCode::NotReady);
    CHECK(scene.Restore(second, saved).IsClean());
    scene.Advance(AbilityScene::FrameSeconds);
    CHECK(scene.Effects(second).Size() == 1 && scene.Given(second).IsEmpty());
    CHECK(scene.MaxHealth(second) == 100.0f && scene.Mana(second) == 55.0f);
    CHECK(scene.Save(second).effects.Size() == 1 && logs.Took(0));
}

// --- 거절 ---

TEST(AbilityRestore_RefusesTheWrongLease) {
    RestoreScene scene;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    const ObjectHandle ability = scene.assets.Definition();
    scene.Start();
    AbilitySystemComponent& abilities = scene.world.Abilities(scene.owner);
    const AbilitySaveState empty = scene.Save(scene.owner);
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState withEffect = scene.Save(scene.owner);
    (void)scene.Grant(scene.owner, ability);
    AbilitySaveState withAbility = scene.Save(scene.owner);
    withAbility.effects.Clear();
    CHECK(scene.Restore(scene.owner, empty).IsClean());

    // 아직 읽고 있다.
    auto reading = abilities.PreloadState(withEffect);
    REQUIRE(reading);
    CHECK(!reading.Value().IsFinished());
    CHECK(abilities.RestoreState(withEffect, reading.Value()).Error() == ErrorCode::NotReady);
    scene.Settle();
    REQUIRE(reading.Value().IsFinished());

    // 다른 상태의 것이다.
    CHECK(abilities.RestoreState(withAbility, reading.Value()).Error() ==
          ErrorCode::InvalidArgument);
    const AbilityStateLease none(scene.world.system);
    CHECK(none.IsFinished());
    CHECK(abilities.RestoreState(withEffect, none).Error() == ErrorCode::InvalidArgument);
    CHECK(Same(empty, scene.Save(scene.owner)));
    CHECK(abilities.RestoreState(empty, none) &&
          abilities.RestoreState(withEffect, reading.Value()));
    CHECK(scene.MaxHealth(scene.owner) == 150.0f);
}

// 자기 컴포넌트의 코드 안에서는 복구하지 못한다.
TEST(AbilityRestore_BusyInsideTheComponent) {
    RestoreScene scene;
    AbilityLogs logs;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    const ObjectHandle ability = scene.assets.Definition();
    scene.Start();
    const AbilityHandle given = scene.Grant(scene.owner, ability);
    AbilitySystemComponent& abilities = scene.world.Abilities(scene.owner);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);

    uint32 asked = 0;
    const auto refused = [&]() noexcept {
        ++asked;
        CHECK(abilities.RestoreState(saved, lease).Error() == ErrorCode::Busy);
    };
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate) {
            refused();
        }
    });
    REQUIRE(abilities.TryActivate(given));
    CHECK(asked == 1 && abilities.IsAbilityActive(given));
    scene.probe.hook.Reset();
    {
        const AbilityWatchHandle watch =
            scene.WatchEffects(scene.owner, [&](const AbilityEffectEvent&) noexcept { refused(); });
        (void)scene.Attach(scene.owner, buff);
        CHECK(asked >= 2);
    }

    // 묶음의 hook 안에서는 저장도 하지 못한다.
    struct Asker {
        AbilitySystemComponent& abilities;
        const AbilitySaveState& saved;
        const AbilityStateLease& lease;
        uint32 asked;
    };
    Asker asker{abilities, saved, lease, 0};
    TestVitalsSet& vitals = scene.world.Attached<TestVitalsSet>(scene.owner);
    vitals.hookData = &asker;
    vitals.baseHook = [](TestVitalsSet& set, const AttributeKey&, float, float) {
        Asker& to = *static_cast<Asker*>(set.hookData);
        ++to.asked;
        CHECK(to.abilities.SaveState().Error() == ErrorCode::Busy);
        CHECK(to.abilities.RestoreState(to.saved, to.lease).Error() == ErrorCode::Busy);
    };
    REQUIRE(abilities.SetAttributeBase(scene.keys.mana, 20.0f));
    vitals.baseHook = nullptr;
    CHECK(asker.asked == 1 && logs.Took(0));
    CHECK(scene.Restore(scene.owner, saved).IsClean() && scene.Mana(scene.owner) == 50.0f);
}

// --- 그 사이에 도는 게임 코드 ---

// 버릴 상태에 새로 거는 것은 막고, 바꾼 수치와 태그는 저장한 것이 덮는다.
TEST(AbilityRestore_GameCodeCannotAddWhileReplacing) {
    RestoreScene scene;
    AbilityLogs logs;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    const ObjectHandle ability = scene.assets.Definition();
    scene.Start();
    const AbilityHandle given = scene.Grant(scene.owner, ability);
    (void)scene.Attach(scene.owner, buff);
    AbilitySystemComponent& abilities = scene.world.Abilities(scene.owner);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);
    const AbilityEffectSpec spec = scene.SpecFrom(scene.owner, buff);
    // World의 알림 안에서는 에셋 Registry를 읽을 수 없다.
    const AssetId abilityAsset = scene.assets.EditDefinition(ability).Id();
    REQUIRE(abilities.TryActivate(given));

    uint32 ended = 0;
    uint32 removed = 0;
    const auto tryAll = [&]() noexcept {
        CHECK(abilities.ApplyEffect(spec).Error() == ErrorCode::Busy);
        CHECK(abilities.GiveAbility(scene.Ability(abilityAsset)).Error() == ErrorCode::Busy);
        CHECK(abilities.RestoreState(saved, lease).Error() == ErrorCode::Busy);
        CHECK(abilities.SaveState().Error() == ErrorCode::Busy);
        CHECK(abilities.AddLooseTag(scene.world.Tag(Rooted)));
        CHECK(abilities.SetAttributeBase(scene.keys.mana, 1.0f));
    };
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End) {
            ++ended;
            tryAll();
        }
    });
    const AbilityWatchHandle watch =
        scene.WatchEffects(scene.owner, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Removed) {
                ++removed;
                tryAll();
            }
        });
    const auto restored = abilities.RestoreState(saved, lease);
    REQUIRE(restored);
    CHECK(restored.Value().IsClean() && ended == 1 && removed == 1);
    CHECK(Same(saved, scene.Save(scene.owner)) && scene.MaxHealth(scene.owner) == 150.0f);
    CHECK(scene.Mana(scene.owner) == 50.0f && abilities.TagCount(scene.world.Tag(Rooted)) == 0);
    CHECK(logs.Took(0));
}

// 알림을 받은 코드가 컴포넌트를 World에서 뺀다. 어느 차례이든 안전하게 멈춘다.
TEST(AbilityRestore_ComponentMayLeave) {
    enum class Moment : uint8 {
        AbilityEnds,
        EffectRemoved,
        RuleAttached,
        EffectRestored,
        Granted
    };
    constexpr Moment Moments[] = {Moment::AbilityEnds, Moment::EffectRemoved, Moment::RuleAttached,
                                  Moment::EffectRestored, Moment::Granted};
    RestoreScene scene;
    AbilityLogs logs;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    (void)scene.assets.AddRule<TestEffectRule>(buff);
    const ObjectHandle ability = scene.assets.Definition();
    scene.Start();
    (void)scene.Grant(scene.owner, ability);
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);
    for (const Moment moment : Moments) {
        const ObjectHandle target = scene.Fresh();
        CHECK(scene.Restore(target, saved).IsClean());
        AbilitySystemComponent& abilities = scene.world.Abilities(target);
        REQUIRE(abilities.TryActivate(scene.Given(target)[0]));
        bool left = false;
        const auto leaveAt = [&](Moment at) noexcept {
            if (at == moment && !left) {
                left = true;
                scene.Leave(target);
            }
        };
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == TestAbilityCall::End) {
                leaveAt(Moment::AbilityEnds);
            } else if (call == TestAbilityCall::Granted) {
                leaveAt(Moment::Granted);
            }
        });
        scene.OnRule([&](TestRuleCall call, EffectRuleContext&) noexcept {
            if (call == TestRuleCall::Attached) {
                leaveAt(Moment::RuleAttached);
            }
        });
        const AbilityWatchHandle watch =
            scene.WatchEffects(target, [&](const AbilityEffectEvent& event) noexcept {
                if (event.kind == Kind::Removed) {
                    leaveAt(Moment::EffectRemoved);
                } else if (event.kind == Kind::Restored) {
                    leaveAt(Moment::EffectRestored);
                }
            });
        const auto restored = abilities.RestoreState(saved, lease);
        CHECK(left && restored.Error() == ErrorCode::NotReady);
        scene.probe.hook.Reset();
        scene.rules.hook.Reset();
        CHECK(logs.Took(0));
    }

    // 남은 컴포넌트는 그대로다. 그동안 흐른 시간만 다르다.
    AbilitySaveState now = scene.Save(scene.owner);
    REQUIRE(now.effects.Size() == 1 && now.effects[0].elapsed > saved.effects[0].elapsed);
    now.effects[0].elapsed = saved.effects[0].elapsed;
    CHECK(Same(saved, now));
}

// 규칙이 돌아오면서 건 효과는 남는다.
TEST(AbilityRestore_RulesMayApplyEffects) {
    RestoreScene scene;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    (void)scene.assets.AddRule<TestEffectRule>(buff);
    const ObjectHandle extra = scene.Buff("mana", 5.0f);
    scene.Gives(extra, scene.assets.Definition());
    scene.Start();
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    const AbilityEffectSpec spec = scene.SpecFrom(second, extra);
    scene.OnRule([&](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Attached && context.IsRestored()) {
            CHECK(scene.world.Abilities(second).ApplyEffect(spec));
        }
    });
    CHECK(scene.Restore(second, saved).IsClean());
    scene.rules.hook.Reset();
    CHECK(scene.Effects(second).Size() == 2 && scene.Mana(second) == 55.0f);
    CHECK(scene.Given(second).Size() == 1);
}

// --- 할당 실패 ---

namespace {

// 부분마다 할당이 있는 상태다.
struct FailScene : RestoreScene {
    FailScene() noexcept : buff(Buff("maxHealth", 50.0f)), poison(Poison()) {
        Grants(buff, Team);
        (void)assets.AddRule<TestEffectRule>(buff);
        Gives(poison, assets.Definition());
        dash = assets.Definition();
        Start();
        AddLoose(owner, Rooted, 2);
        AbilityEffectSpec spec = SpecFrom(owner, buff);
        CHECK(spec.SetCallerValue(assets.Text(AmountName), 7.0f));
        spec.Context().causer = world.Spawn();
        (void)Attach(owner, spec);
        (void)Attach(owner, poison);
        (void)Grant(owner, dash, 2.0f, {.inputTag = world.Tag("Input.Dash")});
    }

    ObjectHandle buff;
    ObjectHandle poison;
    ObjectHandle dash;
};

} // namespace

TEST(AbilityRestore_SaveAndLoadReportAllocationFailure) {
    FailScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.world.Abilities(scene.owner);
    const AbilitySaveState saved = scene.Save(scene.owner);
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto made = abilities.SaveState();
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        CHECK(made.IsOk() == finished && (finished || made.Error() == ErrorCode::OutOfMemory));
        CHECK(!finished || (Same(saved, made.Value()) && attempt > 1));
    }

    finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto lease = abilities.PreloadState(saved);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        CHECK(lease.IsOk() == finished && (finished || lease.Error() == ErrorCode::OutOfMemory));
    }

    scene.Settle();
    CHECK(logs.Took(0));
}

// 준비하다 실패하면 그대로이고, 그 뒤에 실패한 것은 빠진 만큼만 다르다. 어느 쪽이든 다시 복구할 수
// 있다.
TEST(AbilityRestore_SurvivesAllocationFailure) {
    FailScene scene;
    AbilityLogs logs;
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);
    const ObjectHandle second = scene.Fresh();
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    const AbilitySaveState fresh = scene.Save(second);
    uint32 refused = 0;
    uint32 partial = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        const AbilitySaveState before = scene.Save(second);
        scene.world.memory.FailOnAttempt(attempt);
        const auto restored = abilities.RestoreState(saved, lease);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (!restored) {
            CHECK(restored.Error() == ErrorCode::OutOfMemory && logs.Took(0));
            CHECK(Same(before, scene.Save(second)));
            ++refused;
        } else if (finished) {
            CHECK(restored.Value().IsClean() && logs.Took(0));
            CHECK(Same(saved, scene.Save(second)));
        } else {
            // 빠진 것이 있으면 말한다.
            CHECK(!restored.Value().IsClean() || Same(saved, scene.Save(second)));
            ++partial;
        }

        // 다시 복구하면 온전하고, 비우면 아무것도 남지 않는다.
        CHECK(abilities.RestoreState(saved, lease));
        CHECK(Same(saved, scene.Save(second)) && scene.MaxHealth(second) == 150.0f);
        CHECK(scene.Effects(second).Size() == 2 && scene.Given(second).Size() == 2);
        CHECK(abilities.RestoreState(fresh, lease));
        CHECK(Same(fresh, scene.Save(second)) && scene.MaxHealth(second) == 100.0f);
        CHECK(abilities.OwnedTags()->IsEmpty() && scene.Given(second).IsEmpty());
        (void)logs.Took(0);
        // 다음 차례는 있던 것을 바꾸는 복구다.
        if (attempt % 2 == 0) {
            CHECK(abilities.RestoreState(saved, lease));
        }
    }

    CHECK(refused > 10 && partial > 0);
}

} // namespace ability_restore_tests_file

} // namespace rocks::test
