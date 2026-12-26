#include "AbilityCalculationTestSupport.h"
#include "AbilityEffectTestSupport.h"

#include <AbilitiesTestFixtures/TestAbility.generated.h>
#include <AbilitiesTestFixtures/TestAbility.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/EffectChance.generated.h>
#include <Abilities/EffectChance.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Base/InitializerList.h>

#include <cstdio>

// 능력 정의의 검사와 실행 사본이다(Docs/Design/Abilities 6.1절).
namespace rocks::test {

namespace ability_definition_tests_file {

namespace {

using abilities_fixture::TestAbility;
using ability_test::AbilityLogs;
using ability_test::EffectScene;
using ability_test::TestVitalsSet;

using Issue = AbilityDefinitionIssue;
using Kind = AbilityDefinitionIssue::Kind;
using Part = AbilityDefinitionIssue::Part;

// 사전에 없는 태그다.
constexpr tags::Tag MissingTag{Guid{0x4142494c00000000ull, 0x1ull}};
constexpr TypeId MissingClass{0x4142494c00000000ull, 0x2ull};

// definition의 잘못이 정확히 expected인지다.
bool HasIssues(EffectScene& scene, ObjectHandle definition,
               std::initializer_list<Issue> expected) noexcept {
    const Array<Issue> issues = scene.DefinitionIssues(definition);
    bool matched = issues.Size() == expected.size();
    usize index = 0;
    for (const Issue& issue : expected) {
        matched = matched && issues[index] == issue;
        ++index;
    }

    if (!matched) {
        for (const Issue& issue : issues) {
            printf("  %s (%s %u)\n", DescribeAbilityDefinitionIssue(issue.kind),
                   AbilityDefinitionPartName(issue.part), issue.item);
        }
    }

    return matched;
}

void AddTrigger(AbilityDefinition& data, AbilityTriggerKind kind, const tags::Tag& tag) noexcept {
    AbilityTrigger trigger;
    trigger.kind = kind;
    trigger.tag = tag;
    if (!data.triggers.TryPushBack(trigger)) {
        platform::Fatal("Test trigger could not be added");
    }
}

// seconds 동안 붙고 tag를 주는 효과다. 빈 태그는 주지 않는다.
ObjectHandle MakeCooldown(EffectScene& scene, StringView tag, float seconds = 2.0f) noexcept {
    const ObjectHandle effect = scene.Effect();
    scene.SetDuration(effect, seconds);
    if (!tag.IsEmpty()) {
        scene.AddTag(scene.AddRule<EffectGrantedTags>(effect).tags, tag);
    }

    return effect;
}

} // namespace

TEST(AbilityDefinition_ReadsEveryField) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    data.instancing = AbilityInstancing::PerActor;
    data.retrigger = true;
    data.passive = true;
    scene.AddTag(data.abilityTags, "Ability.Dash");
    scene.AddTag(data.cancelAbilities, "Ability");
    scene.AddTag(data.blockAbilities, "Team");
    scene.AddTag(data.ownedTags, "State.Rooted");
    scene.AddTag(data.activation.required, "Team");
    scene.AddTag(data.activation.ignored, "State.Stunned");
    scene.AddTag(data.source.required, "Ability");
    scene.AddTag(data.target.ignored, "Team");
    scene.AddTag(data.extraCues, "State.Rooted");
    AddTrigger(data, AbilityTriggerKind::TagAdded, scene.Tag("Ability.Dash"));
    AddTrigger(data, AbilityTriggerKind::Event, scene.Tag("Team"));
    REQUIRE(scene.AddParameter(definition, "power", PropertyBagPropertyType::Int32)
                .SetInt64("power", 7));
    CHECK(HasIssues(scene, definition, {}));

    const auto built = scene.BuildDefinition(definition);
    REQUIRE(built);
    const AbilityTemplateSet& set = *built.Value();
    REQUIRE(set.Ability() != nullptr);
    CHECK(set.Effects().IsEmpty() && set.TagEffects().IsEmpty());
    const AbilityDefinitionTemplate& made = *set.Ability();
    CHECK(made.asset == asset_test::FixedId(EffectScene::FirstPackage + 1));
    CHECK(!made.name.IsEmpty() && made.ability == TypeIdOf<TestAbility>());
    CHECK(made.instancing == AbilityInstancing::PerActor && made.retrigger && made.passive);
    const auto only = [&](const tags::TagIdSet& tags, StringView name) noexcept {
        return tags.Count() == 1 && tags.HasExact(scene.dictionary.Find(name));
    };
    CHECK(only(made.abilityTags, "Ability.Dash") && only(made.cancelAbilities, "Ability"));
    CHECK(only(made.blockAbilities, "Team") && only(made.ownedTags, "State.Rooted"));
    CHECK(only(made.activation.Required(), "Team"));
    CHECK(only(made.activation.Ignored(), "State.Stunned"));
    CHECK(only(made.source.Required(), "Ability") && only(made.target.Ignored(), "Team"));
    CHECK(only(made.extraCues, "State.Rooted"));
    REQUIRE(made.triggers.Size() == 2);
    CHECK(made.triggers[0].kind == AbilityTriggerKind::TagAdded);
    CHECK(made.triggers[0].tag == scene.dictionary.Find("Ability.Dash"));
    CHECK(made.triggers[1].kind == AbilityTriggerKind::Event);
    CHECK(made.triggers[1].tag == scene.dictionary.Find("Team"));
    const auto power = made.parameters.GetInt64("power");
    CHECK(power && power.Value() == 7);
    CHECK(logs.Took(0));

    // 효과로 만든 사본에는 능력이 없다.
    CHECK(scene.Built(scene.Effect())->Ability() == nullptr);
}

// 사본은 그 안의 모든 효과와 능력이 보낼 연출 신호를 겹치지 않게 모은다.
TEST(AbilityDefinition_CollectsTheCues) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    CHECK(scene.BuildDefinition(definition).Value()->CueTags().IsEmpty());
    scene.AddTag(scene.EditDefinition(definition).extraCues, "Team");
    const ObjectHandle cost = scene.Effect();
    scene.SetCost(definition, cost);
    for (const StringView tag : {"Team", "State.Rooted"}) {
        const ObjectHandle signal = scene.Sub<EffectCue>(cost);
        scene.AddTag(scene.Get<EffectCue>(signal).tags, tag);
        scene.Append<AbilityEffect>(cost, scene.Edit(cost).cues, signal);
    }

    const auto built = scene.BuildDefinition(definition);
    REQUIRE(built);
    const tags::TagIdSet& cues = built.Value()->CueTags();
    CHECK(cues.Count() == 2 && cues.HasExact(scene.dictionary.Find("Team")) &&
          cues.HasExact(scene.dictionary.Find("State.Rooted")));
}

TEST(AbilityDefinition_ChecksTheClass) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    data.ability = {};
    CHECK(HasIssues(scene, definition, {{Kind::MissingClass, Part::Ability}}));
    data.ability = ClassRef<Ability>(MissingClass);
    CHECK(HasIssues(scene, definition, {{Kind::UnknownClass, Part::Ability}}));
    data.ability = ClassRef<Ability>(TypeIdOf<TestVitalsSet>());
    CHECK(HasIssues(scene, definition, {{Kind::NotAnAbility, Part::Ability}}));
    data.ability = ClassRef<Ability>::Of<Ability>();
    CHECK(HasIssues(scene, definition, {{Kind::AbstractClass, Part::Ability}}));
}

TEST(AbilityDefinition_ChecksTheParameters) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    (void)scene.AddParameter(definition, "power", PropertyBagPropertyType::Int32);
    (void)scene.AddParameter(definition, "label", PropertyBagPropertyType::Name);
    CHECK(HasIssues(scene, definition, {}));
    // 묶음은 이름의 대소문자를 가리지 않아 첫 값의 이름이 바뀌고, 필드의 이름은 가린다. 객체를
    // 가리키는 값은 필드가 있어도 받지 않는다.
    (void)scene.AddParameter(definition, "Power", PropertyBagPropertyType::Int32);
    (void)scene.AddParameter(definition, "endsAtOnce", PropertyBagPropertyType::String);
    (void)scene.AddParameter(definition, "target", PropertyBagPropertyType::Object,
                             TypeIdOf<TestAbility>());
    CHECK(HasIssues(scene, definition,
                    {{Kind::UnknownParameter, Part::Parameters, 0},
                     {Kind::ParameterType, Part::Parameters, 2},
                     {Kind::ParameterObject, Part::Parameters, 3}}));
}

TEST(AbilityDefinition_ChecksTheTags) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    for (tags::TagSet* const set : {&data.abilityTags, &data.cancelAbilities, &data.blockAbilities,
                                    &data.ownedTags, &data.extraCues, &data.activation.required,
                                    &data.source.ignored, &data.target.required}) {
        REQUIRE(set->tags.TryPushBack(MissingTag));
    }

    CHECK(HasIssues(scene, definition,
                    {{Kind::UnknownTag, Part::AbilityTags},
                     {Kind::UnknownTag, Part::CancelAbilities},
                     {Kind::UnknownTag, Part::BlockAbilities},
                     {Kind::UnknownTag, Part::OwnedTags},
                     {Kind::UnknownTag, Part::ExtraCues},
                     {Kind::UnknownTag, Part::Activation},
                     {Kind::UnknownTag, Part::Source},
                     {Kind::UnknownTag, Part::Target}}));
}

TEST(AbilityDefinition_ChecksTheTriggers) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    AddTrigger(data, AbilityTriggerKind::Event, {});
    AddTrigger(data, AbilityTriggerKind::Event, MissingTag);
    AddTrigger(data, AbilityTriggerKind::TagAdded, scene.Tag("State.Stunned"));
    // 종류가 달라도 같은 태그다. 이벤트는 상위 태그와 겹쳐도 한 번만 시작한다.
    AddTrigger(data, AbilityTriggerKind::Event, scene.Tag("State.Stunned"));
    AddTrigger(data, AbilityTriggerKind::Event, scene.Tag("State"));
    CHECK(HasIssues(scene, definition,
                    {{Kind::MissingTriggerTag, Part::Triggers, 0},
                     {Kind::UnknownTag, Part::Triggers, 1},
                     {Kind::RepeatedTrigger, Part::Triggers, 3}}));
    // 소유자의 태그를 듣는 것은 상위와 하위가 겹쳐도 두 번 시작한다.
    data.triggers.Clear();
    AddTrigger(data, AbilityTriggerKind::TagAdded, scene.Tag("State.Stunned"));
    AddTrigger(data, AbilityTriggerKind::TagPresent, scene.Tag("State.Stunned.Long"));
    AddTrigger(data, AbilityTriggerKind::TagPresent, scene.Tag("State"));
    AddTrigger(data, AbilityTriggerKind::TagPresent, scene.Tag("Team"));
    CHECK(HasIssues(
        scene, definition,
        {{Kind::RepeatedTrigger, Part::Triggers, 1}, {Kind::RepeatedTrigger, Part::Triggers, 2}}));
}

// 자기 자신과 어긋나는 항목이다. 이벤트는 소유자의 태그와 상관없다.
TEST(AbilityDefinition_TriggersMustNotFightTheirAbility) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    // 하위 태그를 쥐고 있어도 상위 태그를 가진 것이다.
    scene.AddTag(data.ownedTags, "State.Stunned.Long");
    AddTrigger(data, AbilityTriggerKind::TagPresent, scene.Tag("State.Stunned"));
    AddTrigger(data, AbilityTriggerKind::TagPresent, scene.Tag("State.Rooted"));
    CHECK(HasIssues(scene, definition, {{Kind::TriggerHoldsItself, Part::Triggers, 0}}));
    data.triggers.Clear();
    AddTrigger(data, AbilityTriggerKind::TagAdded, scene.Tag("State.Stunned.Long"));
    AddTrigger(data, AbilityTriggerKind::Event, scene.Tag("State"));
    CHECK(HasIssues(scene, definition, {{Kind::TriggerHoldsItself, Part::Triggers, 0}}));

    data.ownedTags.tags.Clear();
    data.triggers.Clear();
    scene.AddTag(data.activation.ignored, "State.Stunned");
    AddTrigger(data, AbilityTriggerKind::TagAdded, scene.Tag("State.Stunned.Long"));
    AddTrigger(data, AbilityTriggerKind::Event, scene.Tag("State.Stunned"));
    CHECK(HasIssues(scene, definition, {{Kind::TriggerBlocksItself, Part::Triggers, 0}}));
    // 하위 태그를 막는 것은 괜찮다. 다른 하위 태그로 얻을 수 있다.
    data.triggers.Clear();
    AddTrigger(data, AbilityTriggerKind::TagPresent, scene.Tag("State"));
    CHECK(HasIssues(scene, definition, {}));

    data.passive = true;
    CHECK(HasIssues(scene, definition, {{Kind::PassiveWhilePresent, Part::Triggers, 0}}));
    data.triggers.Clear();
    AddTrigger(data, AbilityTriggerKind::TagAdded, scene.Tag("Team"));
    CHECK(HasIssues(scene, definition, {}));
}

TEST(AbilityDefinition_ChecksTheActivation) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    data.instancing = AbilityInstancing::PerExecution;
    CHECK(HasIssues(scene, definition, {}));
    data.retrigger = true;
    // 식 없이 태그만 있는 질의다.
    REQUIRE(data.activation.query.tags.TryPushBack(scene.Tag("Team")));
    CHECK(HasIssues(scene, definition,
                    {{Kind::MalformedTagQuery, Part::Activation},
                     {Kind::RetriggerPerExecution, Part::Activation}}));
}

// 잘못마다 Error 한 줄이고 사본을 만들지 않는다.
TEST(AbilityDefinition_BrokenOnesAreNotBuilt) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    data.instancing = AbilityInstancing::PerExecution;
    data.retrigger = true;
    (void)scene.AddParameter(definition, "speed", PropertyBagPropertyType::Float32);
    CHECK(scene.BuildDefinition(definition).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(2, 0, "retrigger needs an ability with one object per actor (activation 0)"));
}

// 여러 곳에서 쓰는 효과의 사본은 하나다.
TEST(AbilityDefinition_ReadsTheEffects) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle definition = scene.Definition();
    const ObjectHandle cost = scene.Effect();
    (void)scene.Modifier(cost, "mana", AttributeOp::Add, scene.Leveled(cost, -10.0f));
    const ObjectHandle cooldown = MakeCooldown(scene, "State.Stunned.Long");
    scene.SetCost(definition, cost);
    scene.SetCooldown(definition, cooldown);
    scene.AddEffect(definition, "Hit", scene.Effect());
    scene.AddEffect(definition, "Pay", cost);
    // 효과가 이미 주는 태그는 더하지 않는다.
    scene.AddTag(scene.EditDefinition(definition).cooldownTags, "State.Stunned.Long");
    scene.AddTag(scene.EditDefinition(definition).cooldownTags, "Team");
    CHECK(HasIssues(scene, definition, {}));

    const auto built = scene.BuildDefinition(definition);
    REQUIRE(built);
    const AbilityTemplateSet& set = *built.Value();
    REQUIRE(set.Ability() != nullptr);
    const AbilityDefinitionTemplate& made = *set.Ability();
    CHECK(set.Effects().Size() == 3 && made.effects.Size() == 2);
    REQUIRE(made.cost.HasValue() && made.cooldown.HasValue() && made.effects.Size() == 2);
    CHECK(made.effects[0].name == scene.Text("Hit") && made.effects[1].name == scene.Text("Pay"));
    CHECK(made.effects[1].effect == made.cost.Value());
    const auto assetOf = [&](ObjectHandle effect) noexcept {
        return scene.Built(effect)->Effect(AbilityTemplateSet::Root).asset;
    };
    CHECK(set.Effect(made.cost.Value()).asset == assetOf(cost));
    CHECK(set.Effect(made.cooldown.Value()).asset == assetOf(cooldown));
    const tags::TagId team = scene.dictionary.Find("Team");
    const tags::TagId stunned = scene.dictionary.Find("State.Stunned.Long");
    CHECK(made.cooldownTags.Count() == 1 && made.cooldownTags.HasExact(team));
    CHECK(made.cooldownBlocks.Count() == 2 && made.cooldownBlocks.HasExact(team));
    CHECK(made.cooldownBlocks.HasExact(stunned) && logs.Took(0));
}

TEST(AbilityDefinition_ChecksTheNamedEffects) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle discarded = scene.Effect();
    scene.AddEffect(definition, "Hit", effect);
    scene.AddEffect(definition, "", effect);
    scene.AddEffect(definition, "Hit", effect);
    scene.AddEffect(definition, "Empty");
    scene.AddEffect(definition, "Gone", discarded);
    // 이름이 빈 것끼리는 겹친 것이 아니다.
    scene.AddEffect(definition, "", effect);
    // 다른 에셋 안에 든 효과다.
    scene.AddEffect(definition, "Inner", scene.Sub<AbilityEffect>(effect));
    scene.Discard(discarded);
    CHECK(HasIssues(scene, definition,
                    {{Kind::MissingEffectName, Part::Effects, 1},
                     {Kind::RepeatedEffectName, Part::Effects, 2},
                     {Kind::UnreadableEffect, Part::Effects, 3},
                     {Kind::UnreadableEffect, Part::Effects, 4},
                     {Kind::MissingEffectName, Part::Effects, 5},
                     {Kind::NotMainAsset, Part::Effects, 6}}));
}

// 낼 수 있는지를 내기 전에 정확히 알 수 있어야 한다.
TEST(AbilityDefinition_ChecksTheCost) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    const ObjectHandle cost = scene.Effect();
    scene.SetCost(definition, cost);
    (void)scene.Modifier(cost, "mana", AttributeOp::Add);
    // 효과를 잇기만 하는 실행 항목은 수치를 바꾸지 않는다.
    (void)ability_test::AddEntryLink(scene, ability_test::AddEntry(scene, cost), scene.Effect());
    CHECK(HasIssues(scene, definition, {}));
    (void)ability_test::AddExecution(scene, cost, nullptr, "mana", "health");
    scene.SetDuration(cost, 1.0f);
    (void)scene.Modifier(cost, "mana", AttributeOp::Multiply);
    (void)scene.AddRule<EffectChance>(cost);
    CHECK(HasIssues(scene, definition,
                    {{Kind::LastingCost, Part::Cost},
                     {Kind::CostOperation, Part::Cost, 1},
                     {Kind::CostExecution, Part::Cost, 1},
                     {Kind::UncertainEffect, Part::Cost}}));
}

TEST(AbilityDefinition_ChecksTheCooldown) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    scene.SetCooldown(definition, scene.Effect());
    CHECK(HasIssues(
        scene, definition,
        {{Kind::InstantCooldown, Part::Cooldown}, {Kind::CooldownWithoutTags, Part::Cooldown}}));
    const ObjectHandle untagged = MakeCooldown(scene, {});
    scene.SetCooldown(definition, untagged);
    CHECK(HasIssues(scene, definition, {{Kind::CooldownWithoutTags, Part::Cooldown}}));
    // 태그는 효과가 주어도 되고 정의가 더해도 된다.
    tags::TagSet& added = scene.EditDefinition(definition).cooldownTags;
    scene.AddTag(added, "Team");
    CHECK(HasIssues(scene, definition, {}));
    // 다른 능력이 쌓으면 정의가 더한 태그가 사라진다. 효과가 주는 태그는 괜찮다.
    scene.Edit(untagged).stacking = EffectStacking::ByTarget;
    CHECK(HasIssues(scene, definition, {{Kind::StackingCooldownTags, Part::CooldownTags}}));
    const ObjectHandle tagged = MakeCooldown(scene, "Team");
    scene.Edit(tagged).stacking = EffectStacking::ByTarget;
    scene.SetCooldown(definition, tagged);
    CHECK(HasIssues(scene, definition, {}));
    scene.SetCooldown(definition, untagged);
    scene.Edit(untagged).stacking = EffectStacking::None;
    (void)scene.AddRule<EffectChance>(untagged);
    CHECK(HasIssues(scene, definition, {{Kind::UncertainEffect, Part::Cooldown}}));
    REQUIRE(added.tags.TryPushBack(MissingTag));
    scene.SetCooldown(definition, {});
    CHECK(HasIssues(scene, definition,
                    {{Kind::UnknownTag, Part::CooldownTags},
                     {Kind::CooldownTagsWithoutEffect, Part::CooldownTags}}));
}

TEST(AbilityDefinition_NeedsADefinition) {
    EffectScene scene;
    CHECK(scene.BuildDefinition(scene.Effect()).Error() == ErrorCode::TypeMismatch);
    Array<Issue> issues(scene.env.allocator);
    CHECK(ValidateAbilityDefinition(scene.assets, scene.access, scene.Effect(), scene.dictionary,
                                    issues)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(issues.IsEmpty());
}

TEST(AbilityDefinition_BuildSurvivesOutOfMemory) {
    EffectScene scene;
    const ObjectHandle definition = scene.Definition();
    AbilityDefinition& data = scene.EditDefinition(definition);
    scene.AddTag(data.abilityTags, "Ability.Dash");
    scene.AddTag(data.ownedTags, "State.Rooted");
    scene.AddTag(data.activation.required, "Team");
    AddTrigger(data, AbilityTriggerKind::Event, scene.Tag("Team"));
    (void)scene.AddParameter(definition, "power", PropertyBagPropertyType::Int32);
    const ObjectHandle cost = scene.Effect();
    (void)scene.Modifier(cost, "mana", AttributeOp::Add);
    scene.SetCost(definition, cost);
    scene.SetCooldown(definition, MakeCooldown(scene, "State.Stunned.Long"));
    scene.AddEffect(definition, "Pay", cost);
    scene.AddTag(data.cooldownTags, "Team");
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        const auto built = scene.BuildDefinition(definition);
        finished = scene.memory.Attempts() < attempt;
        scene.memory.DisableFailure();
        CHECK(finished ? built.IsOk() : built.Error() == ErrorCode::OutOfMemory);
        failures += finished ? 0u : 1u;
        REQUIRE(built || built.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(failures > 3);
}

} // namespace ability_definition_tests_file
} // namespace rocks::test
