#include "AbilityListTestSupport.h"

#include <AbilitiesTestFixtures/TestEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestEffectRule.h>
#include <AbilitiesTestFixtures/TestRuleProbe.h>
#include <Abilities/AbilityCooldownTime.h>
#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityFailure.h>
#include <Abilities/AttributeExecution.h>
#include <Abilities/CallerMagnitude.generated.h>
#include <Abilities/CallerMagnitude.h>
#include <Abilities/EffectAdditional.generated.h>
#include <Abilities/EffectAdditional.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Abilities/TagWatchKind.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>

// 능력의 비용과 재사용 대기, 이름으로 쓰는 효과의 시험이다(Docs/Design/Abilities 6.5절).
namespace rocks::test {

namespace ability_commit_tests_file {

namespace {

using ability_test::AbilityListScene;
using ability_test::AbilityLogs;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestVitalsSet;

constexpr StringView CooldownTag = "State.Stunned.Long";
constexpr float CooldownSeconds = 4.0f;
constexpr float TimeTolerance = 0.01f;

bool IsNear(float value, float expected) noexcept {
    return math::Abs(value - expected) < TimeTolerance;
}

// 마나 10을 쓰고 4초 동안 CooldownTag를 거는 능력이다. 처음 마나는 50이다.
struct CommitScene : AbilityListScene {
    CommitScene() noexcept
        : definition(Definition()), cost(Cost(-10.0f)), cooldown(Cooldown(CooldownTag)) {
        assets.SetCost(definition, cost);
        assets.SetCooldown(definition, cooldown);
    }

    ObjectHandle Cost(float amount) noexcept {
        const ObjectHandle effect = assets.Effect();
        (void)Change(effect, "mana", amount);
        return effect;
    }

    // 태그가 비면 태그를 주지 않는다.
    ObjectHandle Cooldown(StringView tag, float seconds = CooldownSeconds) noexcept {
        const ObjectHandle effect = assets.Effect();
        assets.SetDuration(effect, seconds);
        if (!tag.IsEmpty()) {
            assets.AddTag(assets.AddRule<EffectGrantedTags>(effect).tags, tag);
        }

        return effect;
    }

    EffectModifier& Change(ObjectHandle effect, StringView attribute, float amount) noexcept {
        return assets.Get<EffectModifier>(
            assets.Modifier(effect, attribute, AttributeOp::Add, assets.Leveled(effect, amount)));
    }

    // effect를 받는 조건이다.
    tags::TagRequirements& Condition(ObjectHandle effect) noexcept {
        return assets.AddRule<EffectTagConditions>(effect).application;
    }

    float Mana() noexcept {
        return world.Current(component, keys.mana);
    }

    void SetMana(float value) noexcept {
        if (!Abilities().SetAttributeBase(keys.mana, value)) {
            platform::Fatal("Test attribute could not be set");
        }
    }

    uint32 TagCount(StringView name) noexcept {
        return Abilities().TagCount(world.Tag(name));
    }

    usize EffectCount() noexcept {
        Array<AbilityEffectHandle> effects(world.system);
        if (!Abilities().ActiveEffects(effects)) {
            platform::Fatal("Test effects could not be listed");
        }

        return effects.Size();
    }

    // 시작하지 않고 물은 답이다. 오류면 Fatal이다.
    AbilityFailure Asked(const AbilityHandle& ability) noexcept {
        const auto asked = Abilities().CanActivate(ability);
        if (!asked) {
            platform::Fatal("Test ability could not be asked");
        }

        return asked.Value();
    }

    // 도는 능력의 Commit이 failure로 거절된다.
    bool CommitRefused(TestAbility& object, AbilityFailure failure) noexcept {
        AbilityFailure told = AbilityFailure::None;
        return !object.Commit(&told) && told == failure;
    }

    // component에 effect를 바로 적용한다.
    AbilityEffectApplied Apply(ObjectHandle effect) noexcept {
        const auto spec =
            Abilities().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
        if (!spec) {
            platform::Fatal("Test effect spec could not be made");
        }

        const auto applied = Abilities().ApplyEffect(spec.Value());
        if (!applied) {
            platform::Fatal("Test effect could not be applied");
        }

        return applied.Value();
    }

    // CooldownTag가 붙을 때 function을 부른다.
    template <class Function>
    AbilityWatchHandle OnCooldownTag(Function function) noexcept {
        auto made = AbilitySystemComponent::TagWatcher::TryCreate(
            world.system,
            [function = Move(function)](const TagCountChange& change) mutable noexcept {
                if (change.now > 0) {
                    function();
                }
            });
        if (!made) {
            platform::Fatal("Test tag watcher could not be made");
        }

        auto watch = Abilities().WatchTag(world.Tag(CooldownTag), TagWatchKind::Presence,
                                          Move(made.Value()));
        if (!watch) {
            platform::Fatal("Test tag watcher could not be added");
        }

        return Move(watch.Value());
    }

    template <class Function>
    void PrepareCost(Function function) noexcept {
        SetProbe(probe.prepareCost, Move(function));
    }

    template <class Function>
    void PrepareCooldown(Function function) noexcept {
        SetProbe(probe.prepareCooldown, Move(function));
    }

    // 효과로 적을 수 없는 비용이다. 낼 때마다 ammo가 하나 준다.
    void UseAmmo(int32 rounds) noexcept {
        ammo = rounds;
        SetProbe(probe.affordsExtra, [this](const TestAbility&) noexcept { return ammo > 0; });
        SetProbe(probe.payExtra, [this](TestAbility&) noexcept { --ammo; });
    }

    TestVitalsSet& Vitals() noexcept {
        return world.Attached<TestVitalsSet>(component);
    }

    ability_test::VitalKeys keys;
    ObjectHandle definition;
    ObjectHandle cost;
    ObjectHandle cooldown;
    int32 ammo = 0;

private:
    template <class Slot, class Function>
    void SetProbe(Slot& slot, Function function) noexcept {
        auto made = Slot::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test function could not be made");
        }

        slot = Move(made.Value());
    }
};

} // namespace

TEST(AbilityCommit_PaysTheCostAndStartsTheCooldown) {
    CommitScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityHandle ability = scene.Give(scene.definition);
    TestAbility& object = scene.Object(ability);
    CHECK(!object.CooldownRemaining().HasValue());
    scene.journal.Clear();
    CHECK(scene.Started(ability) && scene.Mana() == 50.0f && scene.TagCount(CooldownTag) == 0);
    AbilityFailure failure = AbilityFailure::Cost;
    CHECK(object.Commit(&failure) && failure == AbilityFailure::None);
    CHECK(scene.journal.Took("can1 Activated1 activate1 Committed1"));
    CHECK(scene.Mana() == 40.0f && scene.TagCount(CooldownTag) == 1);
    // 대기가 걸렸으니 두 번째는 안 된다.
    CHECK(scene.CommitRefused(object, AbilityFailure::Cooldown) && scene.Mana() == 40.0f);
    REQUIRE(object.End());
    scene.journal.Clear();
    CHECK(scene.Refused(ability, AbilityFailure::Cooldown));
    CHECK(scene.journal.Took("Failed1Cooldown"));

    const auto full = abilities.CooldownRemaining(ability);
    REQUIRE(full.HasValue());
    CHECK(IsNear(full.Value().remaining, CooldownSeconds) && !full.Value().endless);
    CHECK(full.Value().duration == CooldownSeconds);
    REQUIRE(scene.world.Frame(3.0));
    const auto left = object.CooldownRemaining();
    REQUIRE(left.HasValue());
    CHECK(IsNear(left.Value().remaining, 1.0f) && left.Value().duration == CooldownSeconds);
    CHECK(scene.Refused(ability, AbilityFailure::Cooldown));
    REQUIRE(scene.world.Frame(1.1));
    CHECK(!abilities.CooldownRemaining(ability).HasValue() && scene.TagCount(CooldownTag) == 0);
    CHECK(scene.Started(ability) && object.Commit() && scene.Mana() == 30.0f && logs.Took(0));
}

// 시작할 때 낼 수 있는지 보지만 내지는 않는다.
TEST(AbilityCommit_StartChecksTheCost) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.definition);
    scene.SetMana(9.0f);
    scene.journal.Clear();
    CHECK(scene.Refused(ability, AbilityFailure::Cost));
    CHECK(scene.journal.Took("Failed1Cost"));
    // 딱 맞으면 된다.
    scene.SetMana(10.0f);
    CHECK(scene.Started(ability) && scene.Object(ability).Commit() && scene.Mana() == 0.0f);
    // 수치가 없는 소유자는 내지 못한다.
    REQUIRE(scene.Object(ability).End());
    REQUIRE(scene.world.Frame(CooldownSeconds + 1.0));
    REQUIRE(scene.Abilities().RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    CHECK(scene.Refused(ability, AbilityFailure::Cost) && logs.Took(0));
}

// 같은 수치의 변경은 합쳐서 보고, 조건이 맞지 않는 변경은 보지 않는다.
TEST(AbilityCommit_SumsTheCostOfEachAttribute) {
    CommitScene scene;
    (void)scene.Change(scene.cost, "health", -20.0f);
    (void)scene.Change(scene.cost, "mana", -30.0f);
    const ObjectHandle stunned = scene.assets.Modifier(scene.cost, "mana", AttributeOp::Add,
                                                       scene.assets.Leveled(scene.cost, -100.0f));
    scene.assets.AddTag(scene.assets.Get<EffectModifier>(stunned).targetTags.required,
                        "State.Rooted");
    const AbilityHandle ability = scene.Give(scene.definition);
    // 하나씩은 낼 수 있지만 합치면 40이다.
    scene.SetMana(39.0f);
    CHECK(scene.Asked(ability) == AbilityFailure::Cost);
    scene.SetMana(40.0f);
    CHECK(scene.Asked(ability) == AbilityFailure::None);
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.health, 19.0f));
    CHECK(scene.Asked(ability) == AbilityFailure::Cost);
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.health, 20.0f));
    scene.AddOwned("State.Rooted");
    CHECK(scene.Asked(ability) == AbilityFailure::Cost);
}

// 줄지 않는 수치는 이미 0보다 작아도 막지 않는다.
TEST(AbilityCommit_GainsNeedNothing) {
    CommitScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.assets.SetCost(definition, scene.Cost(5.0f));
    const AbilityHandle ability = scene.Give(definition);
    scene.SetMana(-8.0f);
    CHECK(scene.Started(ability) && scene.Object(ability).Commit() && scene.Mana() == -3.0f);
    // 대기가 없으면 부를 때마다 낸다.
    CHECK(scene.Object(ability).Commit() && scene.Mana() == 2.0f);
}

// 대기, 비용, 태그, 능력의 순서로 묻는다.
TEST(AbilityCommit_StartAsksInOrder) {
    CommitScene scene;
    scene.assets.AddTag(scene.Edit(scene.definition).activation.required, "Team");
    const AbilityHandle ability = scene.Give(scene.definition);
    scene.probe.allows = false;
    scene.SetMana(0.0f);
    scene.AddOwned(CooldownTag);
    CHECK(scene.Refused(ability, AbilityFailure::Cooldown));
    REQUIRE(scene.Abilities().RemoveLooseTag(scene.world.Tag(CooldownTag)));
    CHECK(scene.Refused(ability, AbilityFailure::Cost));
    scene.SetMana(50.0f);
    CHECK(scene.Refused(ability, AbilityFailure::TagsMissing));
    scene.AddOwned("Team");
    CHECK(scene.Refused(ability, AbilityFailure::Rejected));
}

// 시작한 뒤 조준하는 동안 사정이 바뀔 수 있다.
TEST(AbilityCommit_ChecksAgain) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    TestAbility& object = scene.Object(ability);
    scene.journal.Clear();
    scene.SetMana(5.0f);
    CHECK(scene.CommitRefused(object, AbilityFailure::Cost));
    CHECK(scene.Mana() == 5.0f && scene.TagCount(CooldownTag) == 0);
    scene.SetMana(50.0f);
    scene.AddOwned(CooldownTag);
    CHECK(scene.CommitRefused(object, AbilityFailure::Cooldown) && scene.Mana() == 50.0f);
    REQUIRE(scene.Abilities().RemoveLooseTag(scene.world.Tag(CooldownTag)));
    // 거절은 알리지 않고 능력도 그대로 돈다.
    CHECK(scene.journal.Took("") && object.IsActive() && logs.Took(0));
    CHECK(object.Commit() && scene.journal.Took("Committed1"));
}

// 비용이나 대기 효과를 받지 않는 소유자는 둘 다 내지 않는다. 막은 면역에도 알리지 않는다.
TEST(AbilityCommit_RefusalsApplyNothing) {
    for (const bool refusesCost : {true, false}) {
        CommitScene scene;
        AbilityLogs logs;
        const ObjectHandle refused = refusesCost ? scene.cost : scene.cooldown;
        scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(refused).tags, "Team");
        const ObjectHandle immunity = scene.assets.Effect();
        scene.assets.Edit(immunity).durationPolicy = EffectDurationPolicy::Infinite;
        scene.assets.AddTag(
            scene.assets.AddQuery(scene.assets.AddRule<EffectImmunity>(immunity).queries)
                .assetTags.required,
            "Team");
        const AbilityHandle ability = scene.Give(scene.definition);
        const AbilityHandle other = scene.Give(scene.Definition());
        CHECK(scene.Started(ability) && scene.Started(other));
        CHECK(scene.Apply(immunity).refusal == AbilityEffectRefusal::None);
        uint32 told = 0;
        auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
            scene.world.system, [&](const AbilityEffectEvent&) noexcept { ++told; });
        REQUIRE(watcher);
        const auto watch = scene.Abilities().WatchEffects(Move(watcher.Value()));
        REQUIRE(watch);
        CHECK(scene.CommitRefused(scene.Object(ability),
                                  refusesCost ? AbilityFailure::Cost : AbilityFailure::Cooldown));
        CHECK(scene.Mana() == 50.0f && scene.TagCount(CooldownTag) == 0);
        CHECK(scene.EffectCount() == 1 && told == 0 && logs.Took(0));
    }
}

// 대기 효과가 준 태그 때문에 비용을 받지 않게 되면 대기도 되돌린다.
TEST(AbilityCommit_TakesTheCooldownBack) {
    CommitScene scene;
    AbilityLogs logs;
    scene.assets.AddTag(scene.Condition(scene.cost).ignored, CooldownTag);
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability) && scene.Asked(ability) == AbilityFailure::AlreadyActive);
    scene.journal.Clear();
    CHECK(scene.CommitRefused(scene.Object(ability), AbilityFailure::Cost));
    CHECK(logs.Took(1, 0, "could be paid before the cooldown started and can't be paid after"));
    CHECK(scene.Mana() == 50.0f && scene.TagCount(CooldownTag) == 0 && scene.EffectCount() == 0);
    CHECK(scene.journal.Took(""));
}

// 대기가 붙은 것을 들은 쪽이 마나를 써 버린다.
TEST(AbilityCommit_NeverPaysMoreThanThereIs) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    const AbilityWatchHandle watch =
        scene.OnCooldownTag([&scene]() noexcept { scene.SetMana(3.0f); });
    CHECK(scene.CommitRefused(scene.Object(ability), AbilityFailure::Cost));
    CHECK(scene.Mana() == 3.0f && scene.TagCount(CooldownTag) == 0 && scene.EffectCount() == 0);
    CHECK(logs.Took(1, 0, "takes its cooldown"));
}

// 이미 쌓여 있던 대기에서는 방금 쌓은 만큼만 되돌린다.
TEST(AbilityCommit_TakesBackOnlyItsOwnStacks) {
    CommitScene scene;
    AbilityLogs logs;
    AbilityEffect& cooldown = scene.assets.Edit(scene.cooldown);
    cooldown.stacking = EffectStacking::ByTarget;
    cooldown.stackLimit = 5;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    const AbilityWatchHandle watch = scene.OnCooldownTag([&scene]() noexcept {
        scene.SetMana(3.0f);
        CHECK(scene.Apply(scene.cooldown).outcome != AbilityEffectOutcome::Refused);
    });
    scene.PrepareCooldown(
        [](const TestAbility&, AbilityEffectSpec& spec) noexcept { return spec.SetStackCount(2); });
    CHECK(scene.CommitRefused(scene.Object(ability), AbilityFailure::Cost));
    CHECK(logs.Took(1, 0, "takes its cooldown"));
    // 듣는 쪽이 건 것은 다른 사본의 같은 효과라 함께 쌓이고, 그 하나는 남는다.
    CHECK(scene.EffectCount() == 1 && scene.TagCount(CooldownTag) == 1);
}

// 대기를 들은 쪽이 능력을 끝내도 값은 치른 것이다.
TEST(AbilityCommit_EndingInsideStillPays) {
    CommitScene scene;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    TestAbility& object = scene.Object(ability);
    const AbilityWatchHandle watch =
        scene.OnCooldownTag([&object]() noexcept { CHECK(object.End()); });
    scene.journal.Clear();
    CHECK(object.Commit() && !object.IsActive() && scene.Mana() == 40.0f);
    CHECK(scene.journal.Took("end1 Ended1 Committed1"));
}

TEST(AbilityCommit_LeavingTheWorldInsidePaysNothingMore) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    const AbilityWatchHandle watch = scene.OnCooldownTag([&scene]() noexcept { scene.LeaveNow(); });
    AbilityFailure failure = AbilityFailure::None;
    CHECK(!scene.Object(ability).Commit(&failure) && failure == AbilityFailure::Rejected);
    CHECK(logs.Took(0));
}

// 효과 하나를 여러 능력이 나눠 쓴다. 태그는 정의가, 기간은 능력이 정한다.
TEST(AbilityCommit_SharesOneCooldownEffect) {
    CommitScene scene;
    AbilityLogs logs;
    const Name seconds = scene.assets.Text("Seconds");
    const ObjectHandle shared = scene.Cooldown({});
    const ObjectHandle duration = scene.assets.Sub<CallerMagnitude>(shared);
    scene.assets.Get<CallerMagnitude>(duration).name = seconds;
    scene.assets.Link<AbilityEffect>(shared, scene.assets.Edit(shared).duration, duration);
    const auto give = [&](StringView tag, float level) noexcept {
        const ObjectHandle definition = scene.Definition();
        scene.assets.SetCooldown(definition, shared);
        scene.assets.AddTag(scene.Edit(definition).cooldownTags, tag);
        return scene.Give(definition, level);
    };
    scene.PrepareCooldown([seconds](const TestAbility& ability, AbilityEffectSpec& spec) noexcept {
        return spec.SetCallerValue(seconds, ability.Level());
    });
    const AbilityHandle slow = give("State.Rooted", 8.0f);
    const AbilityHandle fast = give("Team", 2.0f);
    CHECK(scene.Started(slow) && scene.Object(slow).Commit());
    CHECK(scene.TagCount("State.Rooted") == 1 && scene.TagCount("Team") == 0);
    CHECK(scene.Started(fast) && scene.Object(fast).Commit());
    CHECK(scene.EffectCount() == 2);
    const auto left = scene.Abilities().CooldownRemaining(slow);
    REQUIRE(left.HasValue());
    CHECK(IsNear(left.Value().remaining, 8.0f) && left.Value().duration == 8.0f);
    const auto other = scene.Abilities().CooldownRemaining(fast);
    REQUIRE(other.HasValue());
    CHECK(IsNear(other.Value().remaining, 2.0f) && other.Value().duration == 2.0f);
    REQUIRE(scene.world.Frame(2.1));
    CHECK(!scene.Abilities().CooldownRemaining(fast).HasValue());
    CHECK(scene.Abilities().CooldownRemaining(slow).HasValue() && logs.Took(0));
}

// 비용은 시작할 때와 낼 때 같은 함수를 거친다. 대기는 낼 때만 거친다.
TEST(AbilityCommit_PreparesTheCostBothTimes) {
    CommitScene scene;
    AbilityLogs logs;
    const ObjectHandle given = scene.assets.Sub<CallerMagnitude>(scene.cost);
    const Name amount = scene.assets.Text("Amount");
    scene.assets.Get<CallerMagnitude>(given).name = amount;
    (void)scene.assets.Modifier(scene.cost, "mana", AttributeOp::Add, given);
    uint32 costs = 0;
    uint32 cooldowns = 0;
    float extra = -45.0f;
    scene.PrepareCost([&](const TestAbility&, AbilityEffectSpec& spec) noexcept {
        ++costs;
        return spec.SetCallerValue(amount, extra);
    });
    scene.PrepareCooldown([&](const TestAbility&, AbilityEffectSpec&) noexcept {
        ++cooldowns;
        return Result<void>::Success();
    });
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Refused(ability, AbilityFailure::Cost) && costs == 1);
    extra = -15.0f;
    CHECK(scene.Started(ability) && costs == 2 && cooldowns == 0);
    CHECK(scene.Object(ability).Commit() && costs == 3 && cooldowns == 1);
    CHECK(scene.Mana() == 25.0f && logs.Took(0));
}

// 값을 정하지 못한 비용은 공짜가 아니다.
TEST(AbilityCommit_FailedPreparationIsNotFree) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    TestAbility& object = scene.Object(ability);
    const auto fail = [](const TestAbility&, AbilityEffectSpec&) noexcept {
        return Result<void>::Failure(ErrorCode::CorruptData);
    };
    scene.PrepareCost(fail);
    CHECK(scene.CommitRefused(object, AbilityFailure::Rejected) && logs.Took(1, 0, "CorruptData"));
    CHECK(scene.Mana() == 50.0f && scene.TagCount(CooldownTag) == 0);
    REQUIRE(object.End());
    CHECK(scene.Abilities().TryActivate(ability).Error() == ErrorCode::CorruptData);
    CHECK(scene.Abilities().CanActivate(ability).Error() == ErrorCode::CorruptData);
    CHECK(!object.IsActive());
    scene.probe.prepareCost.Reset();
    scene.PrepareCooldown(fail);
    // 시작할 때는 대기의 값을 정하지 않는다.
    CHECK(scene.Started(ability) && logs.Took(0));
    CHECK(scene.CommitRefused(object, AbilityFailure::Rejected) && logs.Took(1, 0, "CorruptData"));
    CHECK(scene.Mana() == 50.0f && scene.TagCount(CooldownTag) == 0);
}

// 넣지 않은 크기는 셈할 수 없다. 까닭은 로그에 있다.
TEST(AbilityCommit_UnknownCostIsNotFree) {
    CommitScene scene;
    AbilityLogs logs;
    const ObjectHandle given = scene.assets.Sub<CallerMagnitude>(scene.cost);
    scene.assets.Get<CallerMagnitude>(given).name = scene.assets.Text("Amount");
    (void)scene.assets.Modifier(scene.cost, "mana", AttributeOp::Add, given);
    const AbilityHandle ability = scene.Give(scene.definition);
    // 묻기만 할 때는 로그를 남기지 않는다. 화면은 프레임마다 묻는다.
    CHECK(scene.Asked(ability) == AbilityFailure::Cost && logs.Took(0));
    CHECK(scene.Refused(ability, AbilityFailure::Cost));
    CHECK(logs.Took(1, 0, "the caller did not set its value"));
}

// 돌 때만 낸다. 끝나는 동안에도 낼 수 있다.
TEST(AbilityCommit_OnlyWhileItRuns) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.definition);
    TestAbility& object = scene.Object(ability);
    CHECK(scene.CommitRefused(object, AbilityFailure::Rejected));
    uint32 asked = 0;
    auto whileAsked = decltype(scene.probe.whileAsked)::TryCreate(
        scene.world.system, [&](const TestAbility&) noexcept {
            ++asked;
            CHECK(!object.Commit() && !object.CommitCost() && !object.CommitCooldown());
        });
    REQUIRE(whileAsked);
    scene.probe.whileAsked = Move(whileAsked.Value());
    bool atActivate = true;
    bool atEnd = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility& running) noexcept {
        if (call == TestAbilityCall::Activate) {
            atActivate = running.CommitCost();
        } else if (call == TestAbilityCall::End) {
            atEnd = running.CommitCooldown();
        }
    });
    CHECK(scene.Started(ability) && asked == 1 && atActivate && scene.Mana() == 40.0f);
    CHECK(scene.TagCount(CooldownTag) == 0);
    REQUIRE(object.End());
    CHECK(atEnd && scene.TagCount(CooldownTag) == 1);
    CHECK(scene.CommitRefused(object, AbilityFailure::Rejected) && scene.Mana() == 40.0f);
    CHECK(logs.Took(0));
}

// OnEnd가 돌아온 뒤 태그가 풀리는 것을 들은 쪽은 내게 하지 못한다.
TEST(AbilityCommit_NotAfterOnEnd) {
    CommitScene scene;
    scene.assets.AddTag(scene.Edit(scene.definition).ownedTags, "State.Rooted");
    const AbilityHandle ability = scene.Give(scene.definition);
    TestAbility& object = scene.Object(ability);
    CHECK(scene.Started(ability));
    uint32 heard = 0;
    auto watcher = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange& change) noexcept {
            ++heard;
            CHECK(change.now == 0 && scene.CommitRefused(object, AbilityFailure::Rejected));
        });
    REQUIRE(watcher);
    const auto watch = scene.Abilities().WatchTag(scene.world.Tag("State.Rooted"),
                                                  TagWatchKind::Presence, Move(watcher.Value()));
    REQUIRE(watch && object.End());
    CHECK(heard == 1 && scene.Mana() == 50.0f && scene.EffectCount() == 0);
}

// 효과로 적을 수 없는 비용은 능력이 답하고 낸다.
TEST(AbilityCommit_PaysTheExtraCost) {
    CommitScene scene;
    AbilityLogs logs;
    scene.UseAmmo(0);
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Refused(ability, AbilityFailure::Cost) && scene.ammo == 0);
    scene.ammo = 2;
    CHECK(scene.Started(ability) && scene.ammo == 2);
    TestAbility& object = scene.Object(ability);
    scene.ammo = 0;
    CHECK(scene.CommitRefused(object, AbilityFailure::Cost) && scene.EffectCount() == 0);
    scene.ammo = 2;
    CHECK(object.CommitCooldown() && scene.ammo == 2);
    CHECK(object.CommitCost() && scene.ammo == 1 && scene.Mana() == 40.0f);

    // 비용 효과가 없어도 묻고 낸다.
    const AbilityHandle free = scene.Give(scene.Definition());
    CHECK(scene.Started(free) && scene.Object(free).Commit() && scene.ammo == 0);
    CHECK(scene.CommitRefused(scene.Object(free), AbilityFailure::Cost) && logs.Took(0));
}

// 대기가 붙은 것을 들은 쪽이 마지막 탄약을 쓴다.
TEST(AbilityCommit_ExtraCostIsAskedAgain) {
    CommitScene scene;
    AbilityLogs logs;
    scene.UseAmmo(1);
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    const AbilityWatchHandle watch = scene.OnCooldownTag([&scene]() noexcept { scene.ammo = 0; });
    CHECK(scene.CommitRefused(scene.Object(ability), AbilityFailure::Cost));
    CHECK(scene.ammo == 0 && scene.Mana() == 50.0f && scene.EffectCount() == 0);
    CHECK(logs.Took(1, 0, "takes its cooldown"));
}

// 시작마다 만든 객체는 끝나면 놓는다. 남은 비용을 물을 곳이 없으니 내지 않은 것이다.
TEST(AbilityCommit_EndedExecutionPaysNothing) {
    CommitScene scene;
    AbilityLogs logs;
    scene.UseAmmo(3);
    scene.Edit(scene.definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.Give(scene.definition);
    TestAbility* running = nullptr;
    AbilityFailure failure = AbilityFailure::None;
    scene.OnCall([&](TestAbilityCall call, TestAbility& object) noexcept {
        if (call == TestAbilityCall::Activate) {
            running = &object;
            CHECK(!object.Commit(&failure));
        }
    });
    const AbilityWatchHandle watch =
        scene.OnCooldownTag([&running]() noexcept { CHECK(running->End()); });
    CHECK(scene.Started(ability) && failure == AbilityFailure::Cancelled);
    CHECK(scene.ammo == 3 && scene.Mana() == 50.0f && scene.EffectCount() == 0 && logs.Took(0));
}

// 묶음이 막은 비용은 게임이 받지 않기로 한 것이다. 쓰지 못한 비용은 내지 못한 것이다.
TEST(AbilityCommit_FailedWriteIsNotFree) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    TestAbility& object = scene.Object(ability);
    scene.Vitals().breaksBase = true;
    CHECK(scene.CommitRefused(object, AbilityFailure::Rejected));
    CHECK(logs.Took(4, 0, "DependencyFailed") && scene.Mana() == 50.0f);
    CHECK(scene.EffectCount() == 0 && scene.TagCount(CooldownTag) == 0);
    scene.Vitals().breaksBase = false;
    scene.Vitals().allowHook = [](TestVitalsSet&, AttributeExecution&) { return false; };
    CHECK(object.Commit() && scene.Mana() == 50.0f && scene.TagCount(CooldownTag) == 1);
}

// Committed를 듣고 또 내게 하는 고리는 깊이의 한도에서 그친다.
TEST(AbilityCommit_LoopsEnd) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.Definition());
    CHECK(scene.Started(ability));
    TestAbility& object = scene.Object(ability);
    uint32 committed = 0;
    AbilityFailure last = AbilityFailure::None;
    const AbilityWatchHandle watch = scene.Watch([&](const AbilityEvent& event) noexcept {
        if (event.kind == AbilityEventKind::Committed) {
            ++committed;
            // 가장 안쪽의 것만 거절된다. 바깥의 것들은 성공해 돌아온다.
            AbilityFailure failure = AbilityFailure::None;
            if (!object.Commit(&failure)) {
                last = failure;
            }
        }
    });
    CHECK(object.Commit() && committed > 1 && last == AbilityFailure::Rejected);
    CHECK(logs.Took(1, 0, "too deep"));
}

// 묻는 동안 미룬 알림이 컴포넌트를 World에서 뺀다.
TEST(AbilityCommit_LeavingWhileAsked) {
    for (const bool starts : {true, false}) {
        CommitScene scene;
        AbilityLogs logs;
        const AbilityHandle ability = scene.Give(scene.definition);
        auto watcher = AbilitySystemComponent::TagWatcher::TryCreate(
            scene.world.system, [&scene](const TagCountChange&) noexcept { scene.LeaveNow(); });
        REQUIRE(watcher);
        const auto watch = scene.Abilities().WatchTag(
            scene.world.Tag("Team"), TagWatchKind::Presence, Move(watcher.Value()));
        REQUIRE(watch);
        TestAbility& object = scene.Object(ability);
        CHECK(starts || scene.Started(ability));
        // 계산 안에서 바꾼 태그의 알림은 계산이 끝난 뒤로 미뤄진다.
        scene.PrepareCost([&scene](const TestAbility&, AbilityEffectSpec&) noexcept {
            scene.AddOwned("Team");
            return Result<void>::Success();
        });
        if (starts) {
            CHECK(scene.Abilities().TryActivate(ability).Error() == ErrorCode::NotFound);
        } else {
            CHECK(scene.CommitRefused(object, AbilityFailure::Rejected));
        }

        CHECK(logs.Took(0));
    }
}

// 다시 시작하는 능력과 스스로 시작하는 능력도 값을 본다.
TEST(AbilityCommit_EveryStartChecksThePrices) {
    CommitScene scene;
    scene.Edit(scene.definition).retrigger = true;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability) && scene.Object(ability).Commit());
    scene.journal.Clear();
    // 앞의 것이 도는 채로 막히므로 끝나지 않는다.
    CHECK(scene.Refused(ability, AbilityFailure::Cooldown));
    CHECK(scene.Object(ability).IsActive() && scene.journal.Took("Failed1Cooldown"));
    const ObjectHandle passive = scene.Definition();
    scene.assets.SetCost(passive, scene.Cost(-60.0f));
    scene.Edit(passive).passive = true;
    CHECK(!scene.Abilities().IsAbilityActive(scene.Give(passive)));
    CHECK(scene.journal.Took("granted2 Granted2 Failed2Cost"));
}

// 대기를 걸 수 없는 까닭은 저마다 적용하기 전에 안다.
TEST(AbilityCommit_CooldownRefusalsPayNothing) {
    // 이미 가득 쌓인 대기가 억제되어 있다. 막지는 않지만 더 쌓지 못한다.
    {
        CommitScene scene;
        AbilityLogs logs;
        AbilityEffect& full = scene.assets.Edit(scene.cooldown);
        full.stacking = EffectStacking::ByTarget;
        full.stackLimit = 1;
        full.denyOverflow = true;
        scene.assets.AddTag(
            scene.assets.AddRule<EffectTagConditions>(scene.cooldown).ongoing.ignored, "Team");
        const AbilityHandle ability = scene.Give(scene.definition);
        CHECK(scene.Started(ability) && scene.Object(ability).Commit());
        scene.AddOwned("Team");
        CHECK(scene.CommitRefused(scene.Object(ability), AbilityFailure::Cooldown));
        CHECK(scene.Mana() == 40.0f && scene.EffectCount() == 1 && logs.Took(0));
    }

    // 기간을 셈하지 못한다.
    {
        CommitScene scene;
        AbilityLogs logs;
        const ObjectHandle given = scene.assets.Sub<CallerMagnitude>(scene.cooldown);
        scene.assets.Get<CallerMagnitude>(given).name = scene.assets.Text("Seconds");
        scene.assets.Link<AbilityEffect>(scene.cooldown, scene.assets.Edit(scene.cooldown).duration,
                                         given);
        const AbilityHandle ability = scene.Give(scene.definition);
        CHECK(scene.Started(ability));
        CHECK(scene.CommitRefused(scene.Object(ability), AbilityFailure::Cooldown));
        CHECK(scene.Mana() == 50.0f && scene.EffectCount() == 0 && logs.Took(1));
    }

    // 게임이 만든 규칙이 거절한다.
    {
        abilities_fixture::TestRuleProbe rules;
        rules.allows = false;
        CommitScene scene;
        AbilityLogs logs;
        scene.assets.AddRule<abilities_fixture::TestEffectRule>(scene.cooldown).probe = &rules;
        const AbilityHandle ability = scene.Give(scene.definition);
        CHECK(scene.Started(ability));
        CHECK(scene.CommitRefused(scene.Object(ability), AbilityFailure::Cooldown));
        CHECK(scene.Mana() == 50.0f && scene.EffectCount() == 0 && logs.Took(0));
    }
}

// 하나씩 낼 때는 Committed를 알리지 않고, 내지 않는 쪽은 보지 않는다.
TEST(AbilityCommit_PaysOneAtATime) {
    CommitScene scene;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    TestAbility& object = scene.Object(ability);
    scene.journal.Clear();
    CHECK(object.CommitCooldown() && scene.TagCount(CooldownTag) == 1 && scene.Mana() == 50.0f);
    AbilityFailure failure = AbilityFailure::None;
    CHECK(!object.CommitCooldown(&failure) && failure == AbilityFailure::Cooldown);
    CHECK(object.CommitCost() && scene.Mana() == 40.0f);
    scene.SetMana(9.0f);
    CHECK(!object.CommitCost(&failure) && failure == AbilityFailure::Cost && scene.Mana() == 9.0f);
    CHECK(scene.journal.Took(""));
}

// 비용도 대기도 없는 능력의 Commit은 알리기만 한다.
TEST(AbilityCommit_WithoutPricesOnlyTells) {
    CommitScene scene;
    const AbilityHandle ability = scene.Give(scene.Definition());
    CHECK(scene.Started(ability));
    scene.journal.Clear();
    CHECK(scene.Object(ability).Commit() && scene.Object(ability).CommitCost());
    CHECK(scene.journal.Took("Committed1") && scene.EffectCount() == 0);
}

// 시작마다 새 객체를 쓰는 능력도 같은 길이다.
TEST(AbilityCommit_WorksPerExecution) {
    CommitScene scene;
    scene.Edit(scene.definition).instancing = AbilityInstancing::PerExecution;
    const AbilityHandle ability = scene.Give(scene.definition);
    bool paid = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility& object) noexcept {
        if (call == TestAbilityCall::Activate) {
            paid = object.Commit() && object.End().IsOk();
            // 끝난 뒤의 객체는 내지 못한다.
            CHECK(!object.Commit());
        }
    });
    CHECK(scene.Started(ability) && paid && scene.Mana() == 40.0f);
    CHECK(scene.Refused(ability, AbilityFailure::Cooldown));
}

// 묻기만 하는 것은 알리지 않고 아무것도 바꾸지 않는다.
TEST(AbilityCommit_AskingTellsNobody) {
    CommitScene scene;
    AbilityLogs logs;
    const AbilityHandle ability = scene.Give(scene.definition);
    scene.journal.Clear();
    CHECK(scene.Asked(ability) == AbilityFailure::None && scene.journal.Took("can1"));
    scene.SetMana(0.0f);
    CHECK(scene.Asked(ability) == AbilityFailure::Cost && scene.journal.Took(""));
    scene.SetMana(50.0f);
    scene.probe.allows = false;
    CHECK(scene.Asked(ability) == AbilityFailure::Rejected && scene.journal.Took("can1"));
    scene.probe.allows = true;
    REQUIRE(scene.Abilities().SetActivationInhibited(true));
    CHECK(scene.Asked(ability) == AbilityFailure::Inhibited);
    REQUIRE(scene.Abilities().SetActivationInhibited(false));
    CHECK(!scene.Abilities().IsAbilityActive(ability) && scene.EffectCount() == 0);
    REQUIRE(scene.Abilities().RemoveAbility(ability));
    CHECK(scene.Abilities().CanActivate(ability).Error() == ErrorCode::NotFound);
    CHECK(!scene.Abilities().CooldownRemaining(ability).HasValue() && logs.Took(0));
}

// 남은 시간은 막고 있는 것 가운데 가장 늦게 끝나는 것이다.
TEST(AbilityCommit_RemainingIsTheLatest) {
    CommitScene scene;
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityHandle ability = scene.Give(scene.definition);
    (void)scene.Apply(scene.cooldown);
    REQUIRE(scene.world.Frame(1.0));
    const AbilityEffectHandle longer = scene.Apply(scene.Cooldown(CooldownTag, 9.0f)).effect;
    // 다른 태그를 주는 효과는 상관없다.
    (void)scene.Apply(scene.Cooldown("Team", 20.0f));
    const auto both = abilities.CooldownRemaining(ability);
    REQUIRE(both.HasValue());
    CHECK(IsNear(both.Value().remaining, 9.0f) && both.Value().duration == 9.0f);
    REQUIRE(abilities.RemoveEffect(longer));
    const auto first = abilities.CooldownRemaining(ability);
    REQUIRE(first.HasValue());
    CHECK(IsNear(first.Value().remaining, 3.0f) && first.Value().duration == CooldownSeconds);

    const ObjectHandle endless = scene.Cooldown(CooldownTag);
    scene.assets.Edit(endless).durationPolicy = EffectDurationPolicy::Infinite;
    scene.assets.Link<AbilityEffect>(endless, scene.assets.Edit(endless).duration, {});
    const AbilityEffectHandle forever = scene.Apply(endless).effect;
    const auto never = abilities.CooldownRemaining(ability);
    CHECK(never.HasValue() && never.Value().endless);
    REQUIRE(abilities.RemoveEffect(forever));
    REQUIRE(scene.world.Frame(5.0));
    CHECK(!abilities.CooldownRemaining(ability).HasValue());
    // 코드로 건 태그에는 끝나는 시각이 없다.
    scene.AddOwned(CooldownTag);
    const auto loose = abilities.CooldownRemaining(ability);
    CHECK(loose.HasValue() && loose.Value().endless);
    // 끝나는 효과가 함께 막아도 끝나는 때를 모른다.
    (void)scene.Apply(scene.cooldown);
    const auto together = abilities.CooldownRemaining(ability);
    CHECK(together.HasValue() && together.Value().endless);
    REQUIRE(abilities.RemoveLooseTag(scene.world.Tag(CooldownTag)));
    CHECK(!abilities.CooldownRemaining(ability).Value().endless);
    // 도는 능력이 쥔 태그도 그렇다.
    const ObjectHandle holder = scene.Definition();
    scene.assets.AddTag(scene.Edit(holder).ownedTags, CooldownTag);
    const AbilityHandle holding = scene.Give(holder);
    CHECK(scene.Started(holding) && abilities.CooldownRemaining(ability).Value().endless);
    REQUIRE(abilities.CancelAbility(holding));
    CHECK(!abilities.CooldownRemaining(ability).Value().endless);
}

// 억제된 대기 효과는 태그를 거두므로 막지 않는다.
TEST(AbilityCommit_InhibitedCooldownDoesNotBlock) {
    CommitScene scene;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.cooldown).ongoing.ignored,
                        "Team");
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability) && scene.Object(ability).Commit());
    REQUIRE(scene.Object(ability).End());
    CHECK(scene.Asked(ability) == AbilityFailure::Cooldown);
    scene.AddOwned("Team");
    CHECK(!scene.Abilities().CooldownRemaining(ability).HasValue());
    CHECK(scene.Asked(ability) == AbilityFailure::None);
}

// 능력을 빼도 건 대기는 남는다. 다시 받아도 막힌다.
TEST(AbilityCommit_CooldownOutlivesTheAbility) {
    CommitScene scene;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability) && scene.Object(ability).Commit());
    REQUIRE(scene.Abilities().RemoveAbility(ability));
    CHECK(scene.Asked(scene.Give(scene.definition)) == AbilityFailure::Cooldown);
}

// 능력이 건 효과가 부르는 효과도 능력의 태그를 원본의 태그로 받는다.
TEST(AbilityCommit_LinkedEffectsKnowTheAbilityTags) {
    CommitScene scene;
    const ObjectHandle first = scene.assets.Effect();
    const ObjectHandle second = scene.assets.Effect();
    const ObjectHandle amount = scene.assets.Modifier(second, "health", AttributeOp::Add,
                                                      scene.assets.Leveled(second, -7.0f));
    scene.assets.AddTag(scene.assets.Get<EffectModifier>(amount).sourceTags.required,
                        "Ability.Attack.Heavy");
    EffectAdditional& rule = scene.assets.AddRule<EffectAdditional>(first);
    (void)scene.assets.AddLink(rule, second);
    rule.copyCallerData = true;
    scene.assets.AddEffect(scene.definition, "Hit", first);
    scene.assets.AddTag(scene.Edit(scene.definition).abilityTags, "Ability.Attack.Heavy");
    CHECK(scene.Object(scene.Give(scene.definition)).ApplyEffect(scene.assets.Text("Hit")));
    CHECK(scene.world.Current(scene.component, scene.keys.health) == 93.0f);
}

// 이름으로 쓰는 효과의 문맥은 능력을 가리키고, 능력의 태그는 원본의 태그다.
TEST(AbilityCommit_EffectsKnowTheirAbility) {
    CommitScene scene;
    const Name hit = scene.assets.Text("Hit");
    const ObjectHandle damage = scene.assets.Effect();
    const ObjectHandle amount = scene.assets.Modifier(damage, "health", AttributeOp::Add,
                                                      scene.assets.Leveled(damage, -7.0f));
    scene.assets.AddTag(scene.assets.Get<EffectModifier>(amount).sourceTags.required,
                        "Ability.Attack.Heavy");
    scene.assets.AddEffect(scene.definition, "Hit", damage);
    scene.assets.AddTag(scene.Edit(scene.definition).abilityTags, "Ability.Attack.Heavy");
    const ObjectHandle weapon = scene.world.Spawn();
    const AbilityHandle ability = scene.Give(scene.definition, 3.0f, {.sourceObject = weapon});
    TestAbility& object = scene.Object(ability);
    const auto spec = object.MakeEffectSpec(hit);
    REQUIRE(spec);
    const AbilityEffectContext& context = spec.Value().Context();
    CHECK(spec.Value().Level() == 3.0f && context.ability == ability);
    CHECK(context.abilityLevel == 3.0f && context.sourceObject == weapon);
    CHECK(context.abilityDefinition == object.Definition()->asset);
    CHECK(context.sourceComponent == scene.component);
    CHECK(object.MakeEffectSpec(scene.assets.Text("Miss")).Error() == ErrorCode::NotFound);
    CHECK(object.ApplyEffect(scene.assets.Text("Miss")).Error() == ErrorCode::NotFound);

    // 돌고 있지 않아도 쓴다.
    CHECK(object.ApplyEffect(hit) &&
          scene.world.Current(scene.component, scene.keys.health) == 93.0f);
    const ObjectHandle victim = scene.world.Spawn();
    const ability_test::SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
    const ObjectHandle other =
        scene.world.Give(victim, Span<const ability_test::SetSpec>(&vitals, 1));
    REQUIRE(scene.world.Frame());
    CHECK(object.ApplyEffectTo(victim, hit) &&
          scene.world.Current(other, scene.keys.health) == 93.0f);
    CHECK(object.ApplyEffectTo(other, hit) &&
          scene.world.Current(other, scene.keys.health) == 86.0f);
    CHECK(object.ApplyEffectTo(scene.world.Spawn(), hit).Error() == ErrorCode::NotFound);
}

// 뺀 능력의 객체는 효과를 만들지 못한다.
TEST(AbilityCommit_RemovedAbilitiesMakeNothing) {
    CommitScene scene;
    const Name hit = scene.assets.Text("Hit");
    scene.assets.AddEffect(scene.definition, "Hit", scene.Cost(-1.0f));
    const AbilityHandle ability = scene.Give(scene.definition);
    TestAbility& object = scene.Object(ability);
    REQUIRE(scene.Abilities().RemoveAbility(ability));
    CHECK(object.MakeEffectSpec(hit).Error() == ErrorCode::NotReady);
    CHECK(object.ApplyEffect(hit).Error() == ErrorCode::NotReady);
    CHECK(object.ApplyEffectTo(scene.component, hit).Error() == ErrorCode::NotReady);
    CHECK(!object.Commit() && !object.CooldownRemaining().HasValue());
}

// 컴포넌트를 다시 만들면 붙은 효과의 문맥도 새 능력을 가리킨다.
TEST(AbilityCommit_ContextFollowsRegeneration) {
    CommitScene scene;
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability) && scene.Object(ability).Commit());
    Array<AbilityEffectHandle> effects(scene.world.system);
    REQUIRE(scene.Abilities().ActiveEffects(effects));
    REQUIRE(effects.Size() == 1);
    struct Change {
        ObjectHandle from;
        ObjectHandle to;
    };

    Change change{scene.component, scene.world.Spawn()};
    REQUIRE(scene.world.world->RemapRegeneratedHandles(
        [](void* user, ObjectHandle handle) noexcept {
            const Change& data = *static_cast<const Change*>(user);
            return handle == data.from ? data.to : handle;
        },
        &change));
    const AbilityEffectContext* const context = scene.Abilities().EffectContext(effects[0]);
    REQUIRE(context != nullptr);
    CHECK(context->ability.Component() == change.to && context->ability.serial == ability.serial);
}

// 어느 할당이 실패해도 둘 다 내거나 둘 다 내지 않는다.
TEST(AbilityCommit_SurvivesOutOfMemory) {
    CommitScene scene;
    scene.recording.Reset();
    scene.assets.AddTag(scene.Edit(scene.definition).cooldownTags, "State.Rooted");
    const AbilityHandle ability = scene.Give(scene.definition);
    CHECK(scene.Started(ability));
    TestAbility& object = scene.Object(ability);
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        AbilityFailure failure = AbilityFailure::None;
        const bool paid = object.Commit(&failure);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        CHECK(paid || failure == AbilityFailure::Rejected);
        CHECK(scene.Mana() == (paid ? 40.0f : 50.0f));
        CHECK(scene.TagCount(CooldownTag) == (paid ? 1u : 0u));
        CHECK(scene.TagCount("State.Rooted") == (paid ? 1u : 0u));
        CHECK(scene.EffectCount() == (paid ? 1u : 0u));
        failures += paid ? 0u : 1u;
        // 할당이 실패해도 끝까지 낸 것이면 다음을 위해 되돌린다.
        if (paid && !finished) {
            scene.SetMana(50.0f);
            REQUIRE(scene.world.Frame(CooldownSeconds + 1.0));
        }

        REQUIRE(paid || !finished);
    }

    CHECK(failures > 3);
}

} // namespace ability_commit_tests_file
} // namespace rocks::test
