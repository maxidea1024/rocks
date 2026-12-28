#include "../Private/AbilitySystemState.h"
#include "AbilityListTestSupport.h"
#include "AbilityPreloadTestSupport.h"

#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityEffectOutcome.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/EffectAbilityGrant.generated.h>
#include <Abilities/EffectAbilityGrant.h>
#include <Abilities/EffectBlockAbilities.generated.h>
#include <Abilities/EffectBlockAbilities.h>
#include <Abilities/EffectCancelAbilities.generated.h>
#include <Abilities/EffectCancelAbilities.h>
#include <Abilities/EffectGrantAbilities.generated.h>
#include <Abilities/EffectGrantAbilities.h>
#include <Abilities/EffectRuleContext.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <AbilitiesTestFixtures/TestEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestEffectRule.h>
#include <AbilitiesTestFixtures/TestRuleCall.h>
#include <AbilitiesTestFixtures/TestRuleProbe.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Function.h>
#include <Gameplay/GameplayTypes.h>
#include <Platform/PlatformMath.h>

// 효과가 능력을 주고 막고 취소하는 규칙의 시험이다(Docs/Design/Abilities 5.9절).
namespace rocks::test {

namespace effect_ability_rule_tests_file {

namespace {

using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::EffectScene;
using ability_test::PreloadScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestVitalsSet;

using abilities_fixture::TestEffectRule;
using abilities_fixture::TestRuleCall;
using abilities_fixture::TestRuleProbe;

using Kind = AbilityEffectIssue::Kind;

constexpr StringView StunnedTag = "State.Stunned";
constexpr StringView AttackTag = "Ability.Attack";
constexpr StringView HeavyTag = "Ability.Attack.Heavy";
constexpr StringView DashTag = "Ability.Dash";

Result<void> RegisterAbilityFixtures(ModuleRegistration& modules) noexcept {
    return generated::AbilitiesTestFixtures::RegisterModuleTypes(modules);
}

struct GrantScene : AbilityListScene {
    // 붙은 규칙의 상태가 rules를 쓴다.
    ~GrantScene() {
        probe.hook.Reset();
        rules.hook.Reset();
        world.End();
    }

    // 끝없이 붙는 빈 효과다.
    ObjectHandle Lasting() noexcept {
        const ObjectHandle effect = assets.Effect();
        assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        return effect;
    }

    // rule에 능력 ability를 주는 항목을 더한다.
    EffectAbilityGrant& AddGrant(EffectGrantAbilities& rule, ObjectHandle ability,
                                 EffectAbilityRemoval removal) noexcept {
        const ObjectHandle made = assets.Sub<EffectAbilityGrant>(rule.Handle());
        auto& grant = assets.Get<EffectAbilityGrant>(made);
        assets.Link<EffectAbilityGrant>(made, grant.ability, ability);
        grant.removal = removal;
        assets.Append<EffectGrantAbilities>(rule.Handle(), rule.grants, made);
        return grant;
    }

    // 끝없이 붙으면서 능력 ability 하나를 주는 효과다.
    ObjectHandle Granting(ObjectHandle ability,
                          EffectAbilityRemoval removal = EffectAbilityRemoval::Cancel) noexcept {
        const ObjectHandle effect = Lasting();
        (void)AddGrant(assets.AddRule<EffectGrantAbilities>(effect), ability, removal);
        return effect;
    }

    // 소유자가 기절한 동안 effect를 억제한다.
    void InhibitWhenStunned(ObjectHandle effect) noexcept {
        assets.AddTag(assets.AddRule<EffectTagConditions>(effect).ongoing.ignored, StunnedTag);
    }

    AbilityEffectSpec SpecOf(ObjectHandle effect, float level = 1.0f) noexcept {
        auto made =
            Abilities().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, level);
        if (!made) {
            platform::Fatal("Test effect spec could not be made");
        }

        return Move(made.Value());
    }

    // 자신에게 적용한다. 받지 않으면 Fatal이다.
    AbilityEffectHandle Apply(const AbilityEffectSpec& spec) noexcept {
        const auto applied = Abilities().ApplyEffect(spec);
        if (!applied || applied.Value().outcome == AbilityEffectOutcome::Refused) {
            platform::Fatal("Test effect could not be applied");
        }

        return applied.Value().effect;
    }

    AbilityEffectHandle Apply(ObjectHandle effect, float level = 1.0f) noexcept {
        return Apply(SpecOf(effect, level));
    }

    bool Remove(const AbilityEffectHandle& effect) noexcept {
        return Abilities().RemoveEffect(effect).IsOk();
    }

    void RemoveOwned(StringView name) noexcept {
        if (!Abilities().RemoveLooseTag(world.Tag(name))) {
            platform::Fatal("Test tag could not be removed");
        }
    }

    // 이름표가 tag인 능력의 정의다.
    ObjectHandle Tagged(StringView tag) noexcept {
        const ObjectHandle definition = Definition();
        assets.AddTag(Edit(definition).abilityTags, tag);
        return definition;
    }

    // 받은 능력의 수다.
    usize Count() noexcept {
        Array<AbilityHandle> found(world.system);
        if (!Abilities().GivenAbilities(found)) {
            platform::Fatal("Test abilities could not be listed");
        }

        return found.Size();
    }

    // serial번 능력의 handle이다.
    AbilityHandle Handle(uint64 serial) const noexcept {
        return AbilityHandle{component, serial};
    }

    TestRuleProbe rules;
};

// 효과 effect의 잘못이 정확히 kind 하나인지다.
bool HasOnly(EffectScene& assets, ObjectHandle effect, Kind kind) noexcept {
    const Array<AbilityEffectIssue> issues = assets.Issues(effect);
    return issues.Size() == 1 && issues[0].kind == kind;
}

} // namespace

// --- 사본 ---

TEST(EffectAbilities_CopiesFollowGrantedAbilities) {
    GrantScene scene;
    AbilityLogs logs;
    // 효과가 주는 능력이 다시 그 효과를 쓴다. 다른 효과도 같은 능력을 준다.
    const ObjectHandle ability = scene.Definition();
    const ObjectHandle effect = scene.Granting(ability, EffectAbilityRemoval::Keep);
    const ObjectHandle other = scene.Granting(ability);
    scene.assets.AddEffect(ability, "Again", effect);
    scene.assets.AddEffect(ability, "Other", other);
    scene.assets.AddTag(scene.assets.EditDefinition(ability).extraCues, "Team");
    const auto fromEffect = scene.assets.Built(effect);
    // 받은 능력의 코드가 보낼 신호도 미리 읽는다.
    CHECK(fromEffect->CueTags().Count() == 1 &&
          fromEffect->CueTags().HasExact(scene.assets.dictionary.Find("Team")));
    CHECK(fromEffect->Ability() == nullptr);
    REQUIRE(fromEffect->Abilities().Size() == 1 && fromEffect->Effects().Size() == 2);
    const AbilityEffectTemplate& root = fromEffect->Effect(AbilityTemplateSet::Root);
    REQUIRE(root.grantedAbilities.Size() == 1);
    CHECK(root.grantedAbilities[0].ability == 0 &&
          root.grantedAbilities[0].removal == EffectAbilityRemoval::Keep);
    CHECK(root.grantedAbilities[0].level.At(1.0f) == 1.0f);
    const AbilityDefinitionTemplate& given = fromEffect->Ability(0);
    REQUIRE(given.effects.Size() == 2);
    CHECK(given.effects[0].effect == AbilityTemplateSet::Root && given.effects[1].effect == 1);

    const auto fromAbility = scene.Built(ability);
    CHECK(fromAbility->Ability() == &fromAbility->Ability(AbilityTemplateSet::Root));
    CHECK(fromAbility->Abilities().Size() == 1 && fromAbility->Effects().Size() == 2);
    CHECK(logs.Took(0));

    // 주는 능력의 잘못도 사본을 만들지 못하게 한다. 효과 자신의 잘못은 아니다.
    scene.Edit(ability).ability = {};
    CHECK(scene.assets.Build(effect).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "Ability Definition") && scene.assets.Issues(effect).IsEmpty());
}

TEST(EffectAbilities_BadDataIsReported) {
    GrantScene scene;
    EffectScene& assets = scene.assets;
    const ObjectHandle ability = scene.Definition();
    CHECK(assets.Issues(scene.Granting(ability)).IsEmpty());

    const ObjectHandle empty = scene.Granting({});
    CHECK(HasOnly(assets, empty, Kind::Unreadable));

    const ObjectHandle twice = scene.Lasting();
    auto& repeated = assets.AddRule<EffectGrantAbilities>(twice);
    (void)scene.AddGrant(repeated, ability, EffectAbilityRemoval::Cancel);
    (void)scene.AddGrant(repeated, ability, EffectAbilityRemoval::Keep);
    CHECK(HasOnly(assets, twice, Kind::DuplicateAbility));

    const ObjectHandle endless = scene.Lasting();
    scene
        .AddGrant(assets.AddRule<EffectGrantAbilities>(endless), ability,
                  EffectAbilityRemoval::Cancel)
        .level.value = platform::PlatformMath::Infinity<float>();
    CHECK(HasOnly(assets, endless, Kind::NotFinite));

    // 붙지 않는 효과는 능력을 주거나 막지 못한다. 빈 규칙은 괜찮다.
    const ObjectHandle instant = assets.Effect();
    auto& grants = assets.AddRule<EffectGrantAbilities>(instant);
    auto& blocks = assets.AddRule<EffectBlockAbilities>(instant);
    CHECK(assets.Issues(instant).IsEmpty());
    (void)scene.AddGrant(grants, ability, EffectAbilityRemoval::Cancel);
    CHECK(HasOnly(assets, instant, Kind::InstantRule));
    const ObjectHandle blocking = assets.Effect();
    assets.AddTag(assets.AddRule<EffectBlockAbilities>(blocking).tags, AttackTag);
    CHECK(HasOnly(assets, blocking, Kind::InstantRule));
    assets.AddTag(blocks.tags, AttackTag);
    CHECK(assets.Issues(instant).Size() == 2);
}

TEST(EffectAbilities_CancelNeedsTagsAndATime) {
    GrantScene scene;
    EffectScene& assets = scene.assets;
    const ObjectHandle effect = assets.Effect();
    auto& rule = assets.AddRule<EffectCancelAbilities>(effect);
    CHECK(HasOnly(assets, effect, Kind::EmptyCancel));
    assets.AddTag(rule.without, DashTag);
    CHECK(assets.Issues(effect).IsEmpty());
    rule.when = EffectCancelWhen::Executed;
    CHECK(assets.Issues(effect).IsEmpty());

    // 붙기만 하는 효과는 실행하지 않는다. 주기가 있으면 실행한다.
    assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    CHECK(HasOnly(assets, effect, Kind::CancelNeverRuns));
    assets.Edit(effect).period.value = 1.0f;
    CHECK(assets.Issues(effect).IsEmpty());
}

// --- 주기 ---

TEST(EffectAbilities_GivesWhileAttached) {
    GrantScene scene;
    AbilityLogs logs;
    const ObjectHandle weapon = scene.world.Spawn();
    const ObjectHandle definition = scene.Definition();
    const ObjectHandle effect = scene.Lasting();
    auto& grant = scene.AddGrant(scene.assets.AddRule<EffectGrantAbilities>(effect), definition,
                                 EffectAbilityRemoval::Cancel);
    grant.level.value = 2.0f;
    scene.assets.Link<EffectAbilityGrant>(grant.Handle(), grant.level.table,
                                          scene.assets.Table("Growth", 1.0f, 3.0f));
    grant.level.row = scene.assets.Text("Growth");

    AbilityEffectContext context = scene.Abilities().MakeEffectContext();
    context.sourceObject = weapon;
    auto spec = scene.Abilities().MakeEffectSpec(scene.assets.Built(effect),
                                                 AbilityTemplateSet::Root, 3.0f, Move(context));
    REQUIRE(spec);
    const AbilityEffectHandle attached = scene.Apply(spec.Value());
    CHECK(scene.journal.Took("granted1 Granted1"));
    const AbilityHandle ability = scene.Handle(1);
    REQUIRE(scene.Abilities().HasAbility(ability));
    CHECK(scene.Object(ability).SourceObject() == weapon);
    CHECK(scene.Abilities().AbilityLevel(ability).ValueOr(0.0f) == 6.0f);
    CHECK(scene.Abilities().AbilityGrantingEffect(ability) == attached);

    // 효과의 레벨이 바뀌어도 준 능력은 그대로다.
    CHECK(scene.Abilities().SetEffectLevel(attached, 1.0f));
    CHECK(scene.Abilities().AbilityLevel(ability).ValueOr(0.0f) == 6.0f);

    CHECK(scene.Started(ability) && scene.journal.Took("can1 Activated1 activate1"));
    CHECK(scene.Remove(attached));
    CHECK(scene.journal.Took("end1! Ended1! removed1 Removed1") && scene.Count() == 0);

    // 코드가 준 능력에는 효과가 없다.
    const AbilityHandle direct = scene.Give(definition);
    CHECK(scene.Abilities().AbilityGrantingEffect(direct).IsNull());
    CHECK(scene.Abilities().AbilityGrantingEffect(ability).IsNull() && logs.Took(0));
}

TEST(EffectAbilities_RemovalFollowsTheEntry) {
    GrantScene scene;
    const ObjectHandle effect = scene.Lasting();
    auto& rule = scene.assets.AddRule<EffectGrantAbilities>(effect);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Cancel);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::WhenEnded);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Keep);
    const AbilityEffectHandle attached = scene.Apply(effect);
    CHECK(scene.journal.Took("granted1 Granted1 granted2 Granted2 granted3 Granted3"));
    for (uint64 serial = 1; serial <= 3; ++serial) {
        CHECK(scene.Started(scene.Handle(serial)));
    }

    scene.journal.Clear();
    CHECK(scene.Remove(attached));
    CHECK(scene.journal.Took("end1! Ended1! removed1 Removed1") && scene.Count() == 2);
    // 끝나기를 기다리는 동안 새로 시작하지 않는다.
    CHECK(scene.Object(scene.Handle(2)).End());
    CHECK(scene.journal.Took("end2 Ended2 removed2 Removed2"));
    const AbilityHandle kept = scene.Handle(3);
    CHECK(scene.Object(kept).End() && scene.Started(kept));
    CHECK(scene.Abilities().AbilityGrantingEffect(kept) == attached);
    CHECK(scene.Abilities().RemoveAbility(kept) && scene.Count() == 0);
}

TEST(EffectAbilities_InhibitionTakesAndGivesAgain) {
    GrantScene scene;
    const ObjectHandle effect = scene.Lasting();
    auto& rule = scene.assets.AddRule<EffectGrantAbilities>(effect);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Cancel);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::WhenEnded);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Keep);
    scene.InhibitWhenStunned(effect);

    // 억제된 채 붙으면 주지 않는다.
    scene.AddOwned(StunnedTag);
    const AbilityEffectHandle attached = scene.Apply(effect);
    CHECK(scene.Count() == 0 && scene.journal.Took(""));
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.journal.Took("granted1 Granted1 granted2 Granted2 granted3 Granted3"));

    // 도는 WhenEnded는 끝날 때까지 남고, 그 전에 풀리면 계속 남는다. Keep은 다시 받지 않는다.
    CHECK(scene.Started(scene.Handle(2)));
    scene.journal.Clear();
    scene.AddOwned(StunnedTag);
    CHECK(scene.journal.Took("removed1 Removed1") && scene.Count() == 2);
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.journal.Took("granted4 Granted4") && scene.Count() == 3);
    CHECK(scene.Object(scene.Handle(2)).End() && scene.journal.Took("end2 Ended2"));
    CHECK(scene.Started(scene.Handle(2)));

    // 게임이 빼기로 한 것은 되돌리지 않고 새로 준다.
    CHECK(scene.Abilities().RemoveAbility(scene.Handle(2), AbilityRemoval::WhenEnded));
    scene.AddOwned(StunnedTag);
    scene.journal.Clear();
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.journal.Took("granted5 Granted5 granted6 Granted6") && scene.Count() == 4);
    CHECK(scene.Object(scene.Handle(2)).End());
    CHECK(scene.journal.Took("end2 Ended2 removed2 Removed2"));

    // 돌지 않는 WhenEnded는 바로 빠진다. 게임이 Keep을 뺐으면 억제가 풀릴 때 다시 받는다.
    scene.AddOwned(StunnedTag);
    CHECK(scene.journal.Took("removed5 Removed5 removed6 Removed6") && scene.Count() == 1);
    CHECK(scene.Abilities().RemoveAbility(scene.Handle(3)));
    scene.journal.Clear();
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.journal.Took("granted7 Granted7 granted8 Granted8 granted9 Granted9"));
    CHECK(scene.Remove(attached) && scene.Count() == 1);
}

TEST(EffectAbilities_StacksGiveOnce) {
    GrantScene scene;
    const ObjectHandle effect = scene.Granting(scene.Definition());
    scene.assets.Edit(effect).stacking = EffectStacking::ByTarget;
    const AbilityEffectHandle attached = scene.Apply(effect);
    CHECK(scene.Apply(effect, 5.0f) == attached);
    CHECK(scene.Abilities().EffectStackCount(attached) == 2);
    CHECK(scene.journal.Took("granted1 Granted1") && scene.Count() == 1);
    CHECK(scene.Abilities().AbilityLevel(scene.Handle(1)).ValueOr(0.0f) == 1.0f);

    // 한 겹만 빠지면 그대로다.
    CHECK(scene.Abilities().RemoveEffect(attached, 1));
    CHECK(scene.journal.Took("") && scene.Count() == 1);
    CHECK(scene.Remove(attached) && scene.Count() == 0);
}

TEST(EffectAbilities_CallerValuesReachTheAbility) {
    GrantScene scene;
    // 능력의 회복량은 물약을 쓴 쪽이 정한다.
    const ObjectHandle heal = scene.assets.Effect();
    const ObjectHandle amount = scene.assets.Sub<CallerMagnitude>(heal);
    scene.assets.Get<CallerMagnitude>(amount).tag = scene.assets.Tag("Team");
    (void)scene.assets.Modifier(heal, "mana", AttributeOp::Add, amount);
    const ObjectHandle named = scene.assets.Sub<CallerMagnitude>(heal);
    scene.assets.Get<CallerMagnitude>(named).name = scene.assets.Text("Extra");
    (void)scene.assets.Modifier(heal, "mana", AttributeOp::Add, named);
    const ObjectHandle definition = scene.Definition();
    scene.assets.AddEffect(definition, "Heal", heal);
    const ObjectHandle potion = scene.Granting(definition);

    AbilityEffectSpec spec = scene.SpecOf(potion);
    CHECK(spec.SetCallerValue(scene.world.Tag("Team"), 7.0f));
    CHECK(spec.SetCallerValue(scene.assets.Text("Extra"), 3.0f));
    (void)scene.Apply(spec);
    const AttributeKey mana = AttributeKey::Of<TestVitalsSet>("mana");
    const float before = scene.world.Current(scene.component, mana);
    CHECK(scene.Object(scene.Handle(1)).ApplyEffect(scene.assets.Text("Heal")));
    CHECK(scene.world.Current(scene.component, mana) == before + 10.0f);
}

// --- 게임 코드와 얽힘 ---

TEST(EffectAbilities_RemovingTheEffectLeavesNoAbility) {
    GrantScene scene;
    // 첫 능력이 받자마자 돌며 자기를 준 효과를 뗀다.
    const ObjectHandle first = scene.Definition();
    scene.Edit(first).passive = true;
    const ObjectHandle effect = scene.Lasting();
    auto& rule = scene.assets.AddRule<EffectGrantAbilities>(effect);
    (void)scene.AddGrant(rule, first, EffectAbilityRemoval::Cancel);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Cancel);
    scene.OnCall([&scene](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Activate) {
            const AbilityEffectHandle giver =
                scene.Abilities().AbilityGrantingEffect(ability.GrantHandle());
            CHECK(!giver.IsNull() && scene.Remove(giver));
        }
    });
    CHECK(scene.Abilities().ApplyEffect(scene.SpecOf(effect)));
    CHECK(scene.journal.Took("granted1 Granted1 can1 Activated1 activate1 end1! Ended1! removed1 "
                             "Removed1 Removed2"));
    CHECK(scene.Count() == 0);
}

TEST(EffectAbilities_EffectsAppliedInsideAnAbilityGiveAfterIt) {
    GrantScene scene;
    const AbilityHandle outer = scene.Give(scene.Definition());
    // 능력의 함수 안에서는 에셋의 객체를 읽지 못한다.
    const AbilityEffectSpec effect = scene.SpecOf(scene.Granting(scene.Definition()));
    AbilityEffectHandle attached;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate) {
            attached = scene.Apply(effect);
            CHECK(scene.Count() == 1);
        } else if (call == TestAbilityCall::End) {
            // 주기로 한 능력을 받기 전에 뗀다.
            attached = scene.Apply(effect);
            CHECK(scene.Remove(attached));
        }
    });
    CHECK(scene.Started(outer));
    CHECK(scene.journal.Took("granted1 Granted1 can1 Activated1 activate1 granted2 Granted2"));
    CHECK(scene.Object(outer).End());
    CHECK(scene.journal.Took("end1 Ended1 Removed3") && scene.Count() == 2);
}

TEST(EffectAbilities_LoopsAreCut) {
    GrantScene scene;
    AbilityLogs logs;
    // 준 능력이 건 태그가 효과를 억제하고, 억제되면 능력이 빠져 태그가 사라진다.
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).passive = true;
    scene.assets.AddTag(scene.Edit(definition).ownedTags, StunnedTag);
    const ObjectHandle effect = scene.Granting(definition);
    scene.InhibitWhenStunned(effect);
    scene.recording.Reset();
    scene.probe.onCall.Reset();
    const AbilityEffectHandle attached = scene.Apply(effect);
    CHECK(logs.Took(2, 0, "CapacityExceeded"));
    CHECK(scene.Abilities().HasEffect(attached) && scene.Count() == 0);
    CHECK(!scene.Abilities().IsEffectInhibited(attached));
    CHECK(scene.Abilities().TagCount(scene.world.Tag(StunnedTag)) == 0);
    CHECK(scene.Remove(attached) && logs.Took(0));

    // 고리가 끝난 뒤에는 다시 받을 수 있다.
    CHECK(scene.Abilities().GiveAbility(scene.Built(scene.Definition())) && logs.Took(0));
}

TEST(EffectAbilities_ComponentMayLeave) {
    AbilityLogs logs;
    GrantScene scene;
    const ObjectHandle effect = scene.Granting(scene.Definition(), EffectAbilityRemoval::Keep);
    (void)scene.Apply(effect);
    scene.journal.Clear();
    // 떠나며 부르는 함수가 능력을 주는 효과를 또 걸어도 조용히 지나간다.
    const AbilityEffectSpec again = scene.SpecOf(effect);
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Removed && ability.AbilitySystem() != nullptr) {
            (void)ability.AbilitySystem()->ApplyEffect(again);
        }
    });
    scene.LeaveNow();
    CHECK(scene.journal.Took("removed1 Removed1") && logs.Took(0));
}

TEST(EffectAbilities_NeedATagDictionary) {
    AbilityScene world(WorldKind::Game, false);
    EffectScene assets(&world.dictionary);
    const ObjectHandle component = world.MakeWith<TestVitalsSet>();
    const ObjectHandle effect = assets.Effect();
    assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    auto& rule = assets.AddRule<EffectGrantAbilities>(effect);
    const ObjectHandle entry = assets.Sub<EffectAbilityGrant>(rule.Handle());
    assets.Link<EffectAbilityGrant>(entry, assets.Get<EffectAbilityGrant>(entry).ability,
                                    assets.Definition());
    assets.Append<EffectGrantAbilities>(rule.Handle(), rule.grants, entry);
    AbilitySystemComponent& abilities = world.Abilities(component);
    {
        const auto spec =
            abilities.MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
        REQUIRE(spec);
        CHECK(abilities.ApplyEffect(spec.Value()).Error() == ErrorCode::Unsupported);
    }

    world.End();
}

TEST(EffectAbilities_FailedAllocationsLeaveNothingBehind) {
    GrantScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Tagged(DashTag);
    const ObjectHandle effect = scene.Granting(definition);
    scene.assets.AddTag(scene.assets.AddRule<EffectBlockAbilities>(effect).tags, AttackTag);
    AbilityEffectSpec spec = scene.SpecOf(effect);
    CHECK(spec.SetCallerValue(scene.world.Tag("Team"), 1.0f));
    const AbilityHandle blocked = scene.Give(scene.Tagged(HeavyTag));
    scene.recording.Reset();
    scene.probe.onCall.Reset();
    bool finished = false;
    uint32 refused = 0;
    uint32 without = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Abilities().ApplyEffect(spec);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (!applied) {
            CHECK(applied.Error() == ErrorCode::OutOfMemory && logs.Took(0));
            CHECK(scene.Count() == 1 && scene.Started(blocked) && scene.Object(blocked).End());
            ++refused;
            continue;
        }

        // 능력을 주지 못해도 효과는 붙고, 막기는 듣는다.
        CHECK(scene.Refused(blocked, AbilityFailure::TagsBlocked));
        if (scene.Count() == 1) {
            CHECK(logs.Took(1, 0, "OutOfMemory"));
            ++without;
        }

        CHECK(scene.Remove(applied.Value().effect) && scene.Count() == 1);
    }

    CHECK(refused > 1 && without > 1);
}

// 셈한 레벨이 유한하지 않으면 그 능력만 주지 않는다.
TEST(EffectAbilities_OverflowingLevelSkipsTheAbility) {
    GrantScene scene;
    AbilityLogs logs;
    const ObjectHandle effect = scene.Lasting();
    auto& rule = scene.assets.AddRule<EffectGrantAbilities>(effect);
    auto& grant = scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Cancel);
    grant.level.value = NumericLimits<float>::Max();
    scene.assets.Link<EffectAbilityGrant>(grant.Handle(), grant.level.table,
                                          scene.assets.Table("Growth", 1.0f, 3.0f));
    grant.level.row = scene.assets.Text("Growth");
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Cancel);
    const AbilityEffectHandle attached = scene.Apply(effect, 3.0f);
    CHECK(logs.Took(1, 0, "not finite"));
    CHECK(scene.journal.Took("granted1 Granted1") && scene.Remove(attached) && scene.Count() == 0);
}

// 규칙을 정하지 않는 쪽은 서버가 준 것을 받는다.
TEST(EffectAbilities_OnlyTheAuthorityGives) {
    AbilityLogs logs;
    for (const NetMode mode : {NetMode::Standalone, NetMode::DedicatedServer, NetMode::Client}) {
        PreloadScene cooked;
        cooked.Publish();
        ai_cooked::AiAssetWorld game(&cooked.assets.env.allocator);
        game.game.netMode = mode;
        game.config.registerModuleTypes = &RegisterAbilityFixtures;
        game.subsystems[1] = AbilityWorldSubsystem::Type();
        REQUIRE(game.Start(*cooked.cooked.manager));
        World& world = game.Current();
        REQUIRE(world.Tags() != nullptr);
        EffectScene assets(world.Tags());
        const ObjectHandle effect = assets.Effect();
        assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        auto& rule = assets.AddRule<EffectGrantAbilities>(effect);
        const ObjectHandle entry = assets.Sub<EffectAbilityGrant>(rule.Handle());
        assets.Link<EffectAbilityGrant>(entry, assets.Get<EffectAbilityGrant>(entry).ability,
                                        assets.Definition());
        assets.Append<EffectGrantAbilities>(rule.Handle(), rule.grants, entry);

        const auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        const ObjectHandle component = ability_test::AddAbilities(world, actor.Value(), {});
        (void)logs.Took(0);
        auto borrowed = world.Resolve<AbilitySystemComponent>(component);
        REQUIRE(borrowed && borrowed.Value().Get());
        AbilitySystemComponent& abilities = *borrowed.Value().Get().Value();
        const auto spec =
            abilities.MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
        REQUIRE(spec);
        const auto applied = abilities.ApplyEffect(spec.Value());
        REQUIRE(applied && !applied.Value().effect.IsNull());
        Array<AbilityHandle> given(cooked.world.system);
        CHECK(abilities.GivenAbilities(given));
        CHECK(given.Size() == (mode == NetMode::Client ? 0u : 1u) && logs.Took(0));
        // 사본은 assets의 메모리에 있다.
        CHECK(abilities.RemoveEffect(applied.Value().effect));
    }
}

// 게임 규칙이 있는 효과도 규칙이 억제를 듣기 전에 준다. 규칙이 막으면 주지 않는다.
TEST(EffectAbilities_GivesBeforeGameRulesHear) {
    GrantScene scene;
    TestRuleProbe& probe = scene.rules;
    const ObjectHandle effect = scene.Granting(scene.Definition());
    scene.assets.AddRule<TestEffectRule>(effect).probe = &probe;
    usize given = 0;
    auto hook = Function<void(TestRuleCall, EffectRuleContext&)>::TryCreate(
        scene.world.system, [&](TestRuleCall call, EffectRuleContext&) noexcept {
            if (call == TestRuleCall::Attached) {
                CHECK(scene.Count() == 0);
            } else if (call == TestRuleCall::InhibitionChanged) {
                given = scene.Count();
            }
        });
    REQUIRE(hook);
    probe.hook = Move(hook.Value());
    const AbilityEffectHandle attached = scene.Apply(effect);
    CHECK(given == 1 && scene.Remove(attached) && scene.Count() == 0);

    probe.attaches = false;
    CHECK(!scene.Apply(effect).IsNull() && scene.Count() == 0);
}

// 능력을 받는 가운데 컴포넌트가 떠나거나 효과가 억제되었다 풀려도 남는 것과 빠지는 것이 맞다.
TEST(EffectAbilities_ChangesWhileGiving) {
    {
        AbilityLogs logs;
        GrantScene scene;
        const ObjectHandle effect = scene.Lasting();
        auto& rule = scene.assets.AddRule<EffectGrantAbilities>(effect);
        (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Cancel);
        (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Cancel);
        const AbilityEffectSpec spec = scene.SpecOf(effect);
        scene.OnCall([&scene](TestAbilityCall call, TestAbility&) noexcept {
            if (call == TestAbilityCall::Granted) {
                scene.LeaveNow();
            }
        });
        AbilitySystemComponent& abilities = scene.Abilities();
        (void)abilities.ApplyEffect(spec);
        CHECK(scene.journal.Took("granted1 Removed2 removed1 Removed1") && logs.Took(0));
    }

    GrantScene scene;
    const ObjectHandle effect = scene.Lasting();
    auto& rule = scene.assets.AddRule<EffectGrantAbilities>(effect);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Keep);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::Cancel);
    (void)scene.AddGrant(rule, scene.Definition(), EffectAbilityRemoval::WhenEnded);
    scene.InhibitWhenStunned(effect);
    bool flickers = true;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Granted && flickers) {
            flickers = false;
            scene.AddOwned(StunnedTag);
            scene.RemoveOwned(StunnedTag);
        }
    });
    const AbilityEffectHandle attached = scene.Apply(effect);
    // Cancel은 거두고 새로 준다. WhenEnded는 받기 전에 되돌아왔다.
    CHECK(scene.journal.Took("granted1 Granted1 Removed2 granted3 Granted3 granted4 Granted4"));
    CHECK(scene.Remove(attached) && scene.Count() == 1);
}

// 시작마다 객체가 다른 능력도 거두면 도는 것이 모두 끝난다.
TEST(EffectAbilities_CancelEndsEveryExecution) {
    GrantScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.Edit(definition).instancing = AbilityInstancing::PerExecution;
    const AbilityEffectHandle attached = scene.Apply(scene.Granting(definition));
    CHECK(scene.Started(scene.Handle(1)) && scene.Started(scene.Handle(1)));
    scene.journal.Clear();
    CHECK(scene.Remove(attached) && scene.Count() == 0);
    CHECK(scene.journal.Took("end1! Ended1! end1! Ended1! removed1 Removed1"));
}

// 시작하려는 가운데 준 효과가 떨어진 능력은 시작하지 않는다.
TEST(EffectAbilities_LeavingAbilityDoesNotStart) {
    for (const EffectAbilityRemoval removal :
         {EffectAbilityRemoval::Cancel, EffectAbilityRemoval::WhenEnded}) {
        // 다시 시작시키느라 앞의 것을 끝낼 때다.
        GrantScene scene;
        AbilityLogs logs;
        const ObjectHandle definition = scene.Definition();
        scene.Edit(definition).retrigger = true;
        const AbilityEffectHandle attached = scene.Apply(scene.Granting(definition, removal));
        const AbilityHandle ability = scene.Handle(1);
        CHECK(scene.Started(ability));
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == TestAbilityCall::End && scene.Abilities().HasEffect(attached)) {
                CHECK(scene.Remove(attached));
            }
        });
        scene.journal.Clear();
        CHECK(scene.Abilities().TryActivate(ability).Error() == ErrorCode::NotFound);
        CHECK(scene.journal.Took("can1 end1 Ended1 removed1 Removed1"));
        CHECK(scene.Count() == 0 && logs.Took(0));
    }

    for (const EffectAbilityRemoval removal :
         {EffectAbilityRemoval::Cancel, EffectAbilityRemoval::WhenEnded}) {
        // 시작하며 취소한 능력이 끝날 때다.
        GrantScene scene;
        const AbilityHandle heavy = scene.Give(scene.Tagged(HeavyTag));
        const ObjectHandle definition = scene.Definition();
        scene.assets.AddTag(scene.Edit(definition).cancelAbilities, AttackTag);
        const AbilityEffectHandle attached = scene.Apply(scene.Granting(definition, removal));
        CHECK(scene.Started(heavy));
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == TestAbilityCall::End) {
                CHECK(scene.Remove(attached));
            }
        });
        scene.journal.Clear();
        CHECK(scene.Refused(scene.Handle(2), AbilityFailure::Cancelled));
        CHECK(scene.journal.Took("can2 end1! Ended1! Failed2Cancelled removed2 Removed2"));
    }

    for (const bool cancels : {false, true}) {
        // 시작을 알린 뒤면 시작한 것이다. WhenEnded는 끝까지 돈다.
        GrantScene scene;
        const AbilityEffectHandle attached = scene.Apply(
            scene.Granting(scene.Definition(), cancels ? EffectAbilityRemoval::Cancel
                                                       : EffectAbilityRemoval::WhenEnded));
        const auto watch = scene.Watch([&](const AbilityEvent& event) noexcept {
            if (event.kind == AbilityEventKind::Activated) {
                CHECK(scene.Remove(attached));
            }
        });
        scene.journal.Clear();
        const AbilityHandle ability = scene.Handle(1);
        if (cancels) {
            CHECK(scene.Refused(ability, AbilityFailure::Cancelled));
            CHECK(scene.journal.Took("can1 Activated1 Ended1! removed1 Removed1"));
        } else {
            CHECK(scene.Started(ability) && scene.journal.Took("can1 Activated1 activate1"));
            CHECK(scene.Object(ability).End());
            CHECK(scene.journal.Took("end1 Ended1 removed1 Removed1"));
        }
    }
}

// --- 막기 ---

TEST(EffectAbilities_BlocksWhileAttached) {
    GrantScene scene;
    const AbilityHandle heavy = scene.Give(scene.Tagged(HeavyTag));
    const AbilityHandle dash = scene.Give(scene.Tagged(DashTag));
    CHECK(scene.Started(heavy));
    const ObjectHandle effect = scene.Lasting();
    scene.assets.AddTag(scene.assets.AddRule<EffectBlockAbilities>(effect).tags, AttackTag);
    scene.InhibitWhenStunned(effect);
    scene.assets.Edit(effect).stacking = EffectStacking::ByTarget;
    const AbilityEffectHandle attached = scene.Apply(effect);

    // 도는 능력은 그대로고 새로 시작하지 못한다.
    CHECK(scene.Abilities().IsAbilityActive(heavy) && scene.Object(heavy).End());
    CHECK(scene.Refused(heavy, AbilityFailure::TagsBlocked) && scene.Started(dash));

    // 게임이 막은 것과 따로 센다.
    const tags::TagIdSet attack = scene.Tags({"Ability.Attack"});
    CHECK(scene.Abilities().UnblockAbilities(attack));
    CHECK(scene.Refused(heavy, AbilityFailure::TagsBlocked));

    // 쌓여도 한 번이고, 억제되면 푼다.
    CHECK(scene.Apply(effect) == attached);
    scene.AddOwned(StunnedTag);
    CHECK(scene.Started(heavy) && scene.Object(heavy).End());
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.Refused(heavy, AbilityFailure::TagsBlocked));
    CHECK(scene.Remove(attached) && scene.Started(heavy));
}

// --- 취소 ---

TEST(EffectAbilities_CancelsMatchingAbilities) {
    GrantScene scene;
    const AbilityHandle heavy = scene.Give(scene.Tagged(HeavyTag));
    const AbilityHandle light = scene.Give(scene.Tagged("Ability.Attack.Light"));
    const AbilityHandle dash = scene.Give(scene.Tagged(DashTag));
    const auto startAll = [&]() noexcept {
        CHECK(scene.Started(heavy) && scene.Started(light) && scene.Started(dash));
        scene.journal.Clear();
    };
    const ObjectHandle effect = scene.assets.Effect();
    auto& rule = scene.assets.AddRule<EffectCancelAbilities>(effect);
    scene.assets.AddTag(rule.with, AttackTag);
    scene.assets.AddTag(rule.without, "Ability.Attack.Light");
    startAll();
    CHECK(scene.Apply(effect).IsNull() && scene.journal.Took("end1! Ended1!"));

    // with가 비면 without만 본다.
    const ObjectHandle rest = scene.assets.Effect();
    scene.assets.AddTag(scene.assets.AddRule<EffectCancelAbilities>(rest).without, DashTag);
    (void)scene.Apply(rest);
    CHECK(scene.journal.Took("end2! Ended2!") && scene.Abilities().IsAbilityActive(dash));

    // 취소되지 않겠다는 능력은 그대로다.
    CHECK(scene.Started(heavy) && scene.Object(heavy).SetCancelable(false));
    (void)scene.Apply(effect);
    CHECK(scene.Abilities().IsAbilityActive(heavy));
}

TEST(EffectAbilities_CancelsWhenAppliedOrExecuted) {
    GrantScene scene;
    const AbilityHandle heavy = scene.Give(scene.Tagged(HeavyTag));
    const auto cancelled = [&]() noexcept {
        const bool ended = !scene.Abilities().IsAbilityActive(heavy);
        return ended && scene.Started(heavy);
    };
    // 억제된 채 붙어도, 쌓여도 적용이다.
    const ObjectHandle applied = scene.Lasting();
    scene.assets.AddTag(scene.assets.AddRule<EffectCancelAbilities>(applied).with, AttackTag);
    scene.assets.Edit(applied).stacking = EffectStacking::ByTarget;
    scene.InhibitWhenStunned(applied);
    scene.AddOwned(StunnedTag);
    CHECK(scene.Started(heavy));
    (void)scene.Apply(applied);
    CHECK(cancelled());
    (void)scene.Apply(applied);
    CHECK(cancelled());
    scene.RemoveOwned(StunnedTag);
    CHECK(scene.Abilities().IsAbilityActive(heavy));

    // 주기 효과는 실행할 때마다다.
    const ObjectHandle periodic = scene.Lasting();
    AbilityEffect& edit = scene.assets.Edit(periodic);
    edit.period.value = 1.0f;
    edit.executeOnApply = false;
    auto& rule = scene.assets.AddRule<EffectCancelAbilities>(periodic);
    scene.assets.AddTag(rule.with, AttackTag);
    rule.when = EffectCancelWhen::Executed;
    (void)scene.Apply(periodic);
    CHECK(scene.Abilities().IsAbilityActive(heavy));
    for (uint32 beat = 0; beat < 2; ++beat) {
        CHECK(scene.world.Frame(1.0) && cancelled());
    }
}

TEST(EffectAbilities_GivesBeforeCancelling) {
    GrantScene scene;
    // 받자마자 도는 능력도 같은 효과의 취소에 맞으면 멈춘다.
    const ObjectHandle definition = scene.Tagged(DashTag);
    scene.Edit(definition).passive = true;
    const ObjectHandle effect = scene.Granting(definition);
    scene.assets.AddTag(scene.assets.AddRule<EffectCancelAbilities>(effect).with, DashTag);
    (void)scene.Apply(effect);
    CHECK(scene.journal.Took("granted1 Granted1 can1 Activated1 activate1 end1! Ended1!"));

    // 다른 능력 안에서 적용하면 그 능력의 함수가 끝난 뒤에 받지만, 취소된 것이라 돌지 않는다.
    const AbilityHandle outer = scene.Give(scene.Definition());
    const AbilityEffectSpec again = scene.SpecOf(effect);
    scene.journal.Clear();
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Activate && ability.GrantHandle() == outer) {
            (void)scene.Apply(again);
        }
    });
    CHECK(scene.Started(outer));
    CHECK(scene.journal.Took("can2 Activated2 activate2 granted3 Granted3"));
    CHECK(scene.Started(scene.Handle(3)));
}

TEST(EffectAbilities_FailedCancelIsReported) {
    GrantScene scene;
    AbilityLogs logs;
    const AbilityHandle heavy = scene.Give(scene.Tagged(HeavyTag));
    const ObjectHandle effect = scene.assets.Effect();
    scene.assets.AddTag(scene.assets.AddRule<EffectCancelAbilities>(effect).with, AttackTag);
    const AbilityEffectSpec spec = scene.SpecOf(effect);
    scene.recording.Reset();
    scene.probe.onCall.Reset();
    bool finished = false;
    uint32 kept = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        CHECK(scene.Abilities().IsAbilityActive(heavy) || scene.Started(heavy));
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Abilities().ApplyEffect(spec);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (!applied) {
            CHECK(applied.Error() == ErrorCode::OutOfMemory && logs.Took(0));
        } else if (scene.Abilities().IsAbilityActive(heavy)) {
            CHECK(logs.Took(1, 0, "could not cancel abilities"));
            ++kept;
        }
    }

    CHECK(kept == 1 && !scene.Abilities().IsAbilityActive(heavy));
}

// 효과가 주는 능력도 입력을 듣는다.
TEST(EffectAbilities_GivenAbilityHearsItsInput) {
    GrantScene scene;
    const ObjectHandle effect = scene.Lasting();
    EffectAbilityGrant& grant = scene.AddGrant(scene.assets.AddRule<EffectGrantAbilities>(effect),
                                               scene.Definition(), EffectAbilityRemoval::Cancel);
    grant.inputTag = scene.assets.Tag("Input.Primary");
    (void)scene.Apply(effect);
    const tags::TagId input = scene.world.Tag("Input.Primary");
    CHECK(scene.Abilities().AbilityInputTag(scene.Handle(1)) == input);
    scene.journal.Clear();
    REQUIRE(scene.Abilities().PressInput(input));
    CHECK(scene.journal.Took("can1 Activated1 activate1"));

    grant.inputTag = tags::Tag{Guid{3, 4}};
    const Array<AbilityEffectIssue> issues = scene.assets.Issues(effect);
    CHECK(issues.Size() == 1 && issues[0].kind == AbilityEffectIssue::Kind::UnknownTag);
}

} // namespace effect_ability_rule_tests_file

} // namespace rocks::test
