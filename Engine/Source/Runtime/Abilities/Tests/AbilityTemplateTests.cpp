#include "AbilityCalculationTestSupport.h"

#include <Abilities/EffectAdditional.generated.h>
#include <Abilities/EffectAdditional.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectChance.generated.h>
#include <Abilities/EffectChance.h>
#include <Abilities/EffectCondition.generated.h>
#include <Abilities/EffectCustomCondition.generated.h>
#include <Abilities/EffectCustomCondition.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/EffectRemoveOther.generated.h>
#include <Abilities/EffectRemoveOther.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <AbilitiesTestFixtures/TestEffectCondition.generated.h>
#include <AbilitiesTestFixtures/TestEffectCondition.h>
#include <AbilitiesTestFixtures/TestEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestEffectRule.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>

// 효과 에셋을 실행 사본으로 만드는 시험이다(Docs/Design/Abilities 3.4절).
namespace rocks::test {
namespace {
namespace ability_template_tests_file {

using abilities_fixture::TestEffectRule;
using ability_test::AbilityLogs;
using ability_test::EffectScene;
using ability_test::VitalKeys;

TEST(AbilityTemplate_EmptyEffectIsInstant) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    CHECK(scene.Issues(asset).IsEmpty());
    const SharedPtr<const AbilityTemplateSet> set = scene.Built(asset);
    REQUIRE(set->Effects().Size() == 1);
    const AbilityEffectTemplate& effect = set->Effect(AbilityTemplateSet::Root);
    CHECK(effect.asset == asset_test::FixedId(EffectScene::FirstPackage + 1));
    // 대표 에셋은 이름이 비어 있어 id로 부른다.
    CHECK(effect.name.View().ByteCount() == 36);
    CHECK(effect.IsInstant());
    CHECK(!effect.HasPeriod());
    CHECK(!effect.duration.HasValue());
    CHECK(!effect.maxDuration.HasValue());
    CHECK(effect.executeOnApply);
    CHECK(effect.scaleByStacks);
    CHECK(effect.cueNeedsModifier);
    CHECK(effect.modifiers.IsEmpty());
    CHECK(effect.captures.IsEmpty());
}

TEST(AbilityTemplate_CopiesEveryField) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    const ObjectHandle spilled = scene.Effect();
    scene.SetDuration(asset, 10.0f);
    AbilityEffect& data = scene.Edit(asset);
    scene.Link<AbilityEffect>(asset, data.maxDuration, scene.Leveled(asset, 30.0f));
    data.period.value = 0.5f;
    data.executeOnApply = false;
    data.periodInhibition = EffectPeriodInhibition::Restart;
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 4;
    data.stackDuration = EffectStackDuration::Extend;
    data.stackPeriod = EffectStackPeriod::Keep;
    data.stackExpiration = EffectStackExpiration::RemoveOneAndRefresh;
    data.scaleByStacks = false;
    data.denyOverflow = true;
    data.clearOnOverflow = true;
    data.cueNeedsModifier = false;
    data.suppressStackCues = true;
    scene.Append<AbilityEffect>(asset, data.overflowEffects, spilled);

    const ObjectHandle modifier =
        scene.Modifier(asset, "health", AttributeOp::Override, scene.Leveled(asset, 7.0f));
    EffectModifier& line = scene.Get<EffectModifier>(modifier);
    line.channel = 9;
    scene.AddTag(line.sourceTags.required, "State.Rooted");
    scene.AddTag(line.targetTags.ignored, "Team");
    const tags::Tag stunned{scene.dictionary.IdOf(scene.dictionary.Find("State.Stunned"))};
    REQUIRE(tags::TryMakeTagQuery(tags::TagQueryExpressionType::NoTagsMatch,
                                  Span<const tags::Tag>(&stunned, 1), line.targetTags.query));

    const ObjectHandle cue = scene.Sub<EffectCue>(asset);
    EffectCue& signal = scene.Get<EffectCue>(cue);
    scene.AddTag(signal.tags, "State.Stunned");
    signal.magnitude = scene.Vital("mana");
    signal.minLevel = 1.0f;
    signal.maxLevel = 5.0f;
    scene.Append<AbilityEffect>(asset, data.cues, cue);

    const SharedPtr<const AbilityTemplateSet> set = scene.Built(asset);
    const AbilityEffectTemplate& effect = set->Effect(AbilityTemplateSet::Root);
    CHECK(effect.durationPolicy == EffectDurationPolicy::Timed);
    REQUIRE(effect.duration.HasValue());
    CHECK(effect.duration.Value().Get<LeveledMagnitudeTemplate>().magnitude.At(1.0f) == 10.0f);
    REQUIRE(effect.maxDuration.HasValue());
    CHECK(effect.maxDuration.Value().Get<LeveledMagnitudeTemplate>().magnitude.At(1.0f) == 30.0f);
    CHECK(effect.HasPeriod());
    CHECK(effect.period.At(1.0f) == 0.5f);
    CHECK(!effect.executeOnApply);
    CHECK(effect.periodInhibition == EffectPeriodInhibition::Restart);
    CHECK(effect.stacking == EffectStacking::ByTarget);
    CHECK(effect.stackLimit == 4);
    CHECK(effect.stackDuration == EffectStackDuration::Extend);
    CHECK(effect.stackPeriod == EffectStackPeriod::Keep);
    CHECK(effect.stackExpiration == EffectStackExpiration::RemoveOneAndRefresh);
    CHECK(!effect.scaleByStacks);
    CHECK(effect.denyOverflow);
    CHECK(effect.clearOnOverflow);
    CHECK(!effect.cueNeedsModifier);
    CHECK(effect.suppressStackCues);

    const VitalKeys keys;
    REQUIRE(effect.modifiers.Size() == 1);
    const EffectModifierTemplate& change = effect.modifiers[0];
    CHECK(change.attribute == keys.health);
    CHECK(change.op == AttributeOp::Override);
    CHECK(change.channel == 9);
    CHECK(change.magnitude.Get<LeveledMagnitudeTemplate>().magnitude.value == 7.0f);
    CHECK(change.sourceTags.Required().HasExact(scene.dictionary.Find("State.Rooted")));
    CHECK(change.targetTags.Ignored().HasExact(scene.dictionary.Find("Team")));
    CHECK(change.targetTags.Query().expressions.Size() == 1);
    REQUIRE(change.targetTags.Query().tags.Size() == 1);
    CHECK(change.targetTags.Query().tags[0] == stunned);

    REQUIRE(effect.cues.Size() == 1);
    CHECK(effect.cues[0].tags.HasExact(scene.dictionary.Find("State.Stunned")));
    CHECK(effect.cues[0].magnitude == keys.mana);
    CHECK(effect.cues[0].NormalizedLevel(2.0f) == 0.25f);

    REQUIRE(effect.overflowEffects.Size() == 1);
    CHECK(set->Effect(effect.overflowEffects[0]).asset ==
          asset_test::FixedId(EffectScene::FirstPackage + 2));
}

// 규칙 하나하나가 실행 사본의 자기 칸으로 간다.
void AddEveryRule(EffectScene& scene, ObjectHandle asset) noexcept {
    scene.AddTag(scene.AddRule<EffectAssetTags>(asset).tags, "Team");
    scene.AddTag(scene.AddRule<EffectGrantedTags>(asset).tags, "State.Stunned");
    EffectTagConditions& conditions = scene.AddRule<EffectTagConditions>(asset);
    scene.AddTag(conditions.application.required, "State.Rooted");
    scene.AddTag(conditions.ongoing.required, "State");
    scene.AddTag(conditions.removal.ignored, "Team");
    EffectChance& chance = scene.AddRule<EffectChance>(asset);
    const ObjectHandle table = scene.Table("Chance", 0.0f, 1.0f);
    scene.Link<EffectChance>(chance.Handle(), chance.chance.table, table);
    chance.chance.row = scene.Text("Chance");
    chance.chance.value = 0.5f;
    EffectCustomCondition& custom = scene.AddRule<EffectCustomCondition>(asset);
    for (uint32 count = 0; count < 2; ++count) {
        scene.Append<EffectCustomCondition>(
            custom.Handle(), custom.conditions,
            scene.Sub<abilities_fixture::TestEffectCondition>(custom.Handle()));
    }

    TestEffectRule& game = scene.AddRule<TestEffectRule>(asset);
    scene.AddTag(game.tags, "Team");
    scene.AddTag(game.requirements.required, "Team");

    EffectQuery& query = scene.AddQuery(scene.AddRule<EffectImmunity>(asset).queries);
    scene.AddTag(query.owningTags.required, "State.Stunned");
    scene.AddTag(query.assetTags.required, "State.Rooted");
    scene.AddTag(query.sourceTags.ignored, "Team");
    query.attribute = scene.Vital("mana");
    query.effect.asset = asset_test::FixedId(7);
    EffectRemoveOther& removes = scene.AddRule<EffectRemoveOther>(asset);
    for (const StringView tag : {StringView("Team"), StringView("State")}) {
        scene.AddTag(scene.AddQuery(removes.queries).assetTags.required, tag);
    }

    EffectAdditional& additional = scene.AddRule<EffectAdditional>(asset);
    additional.copyCallerData = true;
    const ObjectHandle linked = scene.Effect();
    scene.Edit(linked).durationPolicy = EffectDurationPolicy::Infinite;
    EffectLink& link = scene.AddLink(additional, linked);
    link.endWithOwner = true;
    link.stacksToRemove = 2;
    scene.AddTag(link.requiredSourceTags, "Team");
    (void)scene.AddLink(additional, linked);
    scene.Append<EffectAdditional>(additional.Handle(), additional.onCompleteAlways,
                                   scene.Effect());
    scene.Append<EffectAdditional>(additional.Handle(), additional.onExpired, linked);
    scene.Append<EffectAdditional>(additional.Handle(), additional.onRemovedEarly, asset);
}

TEST(AbilityTemplate_CopiesTheRules) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    scene.Edit(asset).durationPolicy = EffectDurationPolicy::Infinite;
    {
        const auto plain = scene.Built(asset);
        const AbilityEffectTemplate& effect = plain->Effect(AbilityTemplateSet::Root);
        CHECK(effect.assetTags.IsEmpty() && effect.grantedTags.IsEmpty());
        CHECK(effect.applicationTags.IsEmpty() && effect.ongoingTags.IsEmpty());
        CHECK(effect.removalTags.IsEmpty() && !effect.chance.HasValue());
        CHECK(effect.conditions.IsEmpty() && effect.rules.IsEmpty());
        CHECK(effect.executions.IsEmpty());
        CHECK(effect.owningTags.IsEmpty() && !effect.copyCallerData);
        CHECK(effect.immunity.IsEmpty() && effect.removeOther.IsEmpty());
        CHECK(effect.onApplied.IsEmpty() && effect.onCompleteAlways.IsEmpty());
        CHECK(effect.onExpired.IsEmpty() && effect.onRemovedEarly.IsEmpty());
    }

    AddEveryRule(scene, asset);
    const auto set = scene.Built(asset);
    const AbilityEffectTemplate& effect = set->Effect(AbilityTemplateSet::Root);
    const auto tag = [&](StringView name) noexcept { return scene.dictionary.Find(name); };
    CHECK(effect.assetTags.Count() == 1 && effect.assetTags.HasExact(tag("Team")));
    CHECK(effect.grantedTags.Count() == 1 && effect.grantedTags.HasExact(tag("State.Stunned")));
    CHECK(effect.applicationTags.Required().HasExact(tag("State.Rooted")));
    CHECK(effect.ongoingTags.Required().HasExact(tag("State")));
    CHECK(effect.removalTags.Ignored().HasExact(tag("Team")));
    REQUIRE(effect.chance.HasValue());
    CHECK(effect.chance.Value().At(3.0f) == 0.5f && effect.chance.Value().At(1.0f) == 0.0f);
    CHECK(effect.conditions.Size() == 2 && effect.rules.Size() == 1);
    CHECK(effect.owningTags.Count() == 2 && effect.owningTags.HasExact(tag("Team")) &&
          effect.owningTags.HasExact(tag("State.Stunned")));

    REQUIRE(effect.immunity.Size() == 1 && effect.removeOther.Size() == 2);
    const AbilityEffectQuery& query = effect.immunity[0];
    CHECK(query.owningTags.Required().HasExact(tag("State.Stunned")));
    CHECK(query.assetTags.Required().HasExact(tag("State.Rooted")));
    CHECK(query.sourceTags.Ignored().HasExact(tag("Team")));
    CHECK(query.attribute == VitalKeys{}.mana && query.effect == asset_test::FixedId(7));
    CHECK(effect.removeOther[0].assetTags.Required().HasExact(tag("Team")));
    CHECK(effect.removeOther[1].assetTags.Required().HasExact(tag("State")));
}

// 원본의 마나로 크기를 셈하고, 이어지는 효과가 둘인 실행 계산을 하는 즉시 효과로 만든다.
void AddCalculations(EffectScene& scene, ObjectHandle asset) noexcept {
    const ObjectHandle made = ability_test::Calculated(scene, asset, nullptr, "mana");
    CalculatedMagnitude& magnitude = scene.Get<CalculatedMagnitude>(made);
    magnitude.coefficient.value = 2.0f;
    magnitude.preAdd.value = 3.0f;
    magnitude.postAdd.value = 4.0f;
    scene.Link<CalculatedMagnitude>(made, magnitude.finalCurve.table,
                                    scene.Table("Final", 0.0f, 1.0f));
    magnitude.finalCurve.row = scene.Text("Final");
    (void)scene.Modifier(asset, "health", AttributeOp::Add, made);

    const ObjectHandle entry = ability_test::AddExecution(scene, asset, nullptr, "mana", "health");
    EffectCaptureModifier& change =
        ability_test::AddCaptureModifier(scene, entry, "health", AttributeCaptureSide::Target,
                                         AttributeOp::Multiply, scene.Leveled(entry, 0.5f));
    change.channel = 3;
    scene.AddTag(change.sourceTags.required, "Team");
    scene.AddTag(change.targetTags.ignored, "State");
    const ObjectHandle linked = scene.Effect();
    scene.AddTag(ability_test::AddEntryLink(scene, entry, linked).requiredSourceTags, "Team");
    (void)ability_test::AddEntryLink(scene, entry, linked);
    (void)ability_test::AddEntryLink(scene, ability_test::AddEntry(scene, asset), linked);
}

TEST(AbilityTemplate_CopiesTheCalculations) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    AddCalculations(scene, asset);
    EffectAdditional& additional = scene.AddRule<EffectAdditional>(asset);
    (void)scene.AddLink(additional, scene.Effect());
    const auto set = scene.Built(asset);
    CHECK(set->Effects().Size() == 3);
    const AbilityEffectTemplate& effect = set->Effect(AbilityTemplateSet::Root);
    const VitalKeys keys;
    REQUIRE(effect.modifiers.Size() == 1 && effect.captures.Size() == 3);
    CHECK((effect.captures[0] == AttributeCapture{keys.mana, AttributeCaptureSide::Source, false}));
    CHECK((effect.captures[1] == AttributeCapture{keys.mana, AttributeCaptureSide::Source, true}));
    CHECK(
        (effect.captures[2] == AttributeCapture{keys.health, AttributeCaptureSide::Target, false}));
    const auto& magnitude = effect.modifiers[0].magnitude.Get<CalculatedMagnitudeTemplate>();
    CHECK(magnitude.calculation && magnitude.finalCurve);
    CHECK(magnitude.captures.Size() == 1 && magnitude.captures[0] == 0);
    CHECK(magnitude.coefficient.value == 2.0f && magnitude.preAdd.value == 3.0f);
    CHECK(magnitude.postAdd.value == 4.0f && magnitude.finalCurve->Evaluate(2.0f) == 0.5f);

    REQUIRE(effect.executions.Size() == 2);
    const EffectExecutionTemplate& first = effect.executions[0];
    CHECK(first.execution);
    REQUIRE(first.captureModifiers.Size() == 1 && first.links.Size() == 2);
    const EffectCaptureModifierTemplate& change = first.captureModifiers[0];
    CHECK(change.side == AttributeCaptureSide::Target && change.modifier.channel == 3);
    CHECK(change.modifier.attribute == keys.health);
    CHECK(change.modifier.op == AttributeOp::Multiply);
    CHECK(change.modifier.magnitude.Get<LeveledMagnitudeTemplate>().magnitude.value == 0.5f);
    CHECK(change.modifier.sourceTags.Required().HasExact(scene.dictionary.Find("Team")));
    CHECK(change.modifier.targetTags.Ignored().HasExact(scene.dictionary.Find("State")));
    CHECK(first.links[0].requiredSourceTags.HasExact(scene.dictionary.Find("Team")));
    const EffectExecutionTemplate& second = effect.executions[1];
    CHECK(!second.execution && second.captureModifiers.IsEmpty());
    REQUIRE(second.links.Size() == 1 && effect.onApplied.Size() == 1);

    // 가리키는 효과는 하나고, 항목의 번호는 모두 다르다.
    CHECK(first.links[0].effect == first.links[1].effect);
    CHECK(first.links[0].effect == second.links[0].effect);
    CHECK(first.links[0].effect != effect.onApplied[0].effect);
    const uint32 numbers[] = {effect.onApplied[0].number, first.links[0].number,
                              first.links[1].number, second.links[0].number};
    for (usize one = 0; one < 4; ++one) {
        for (usize other = 0; other < one; ++other) {
            CHECK(numbers[one] != numbers[other]);
        }
    }
}

// 이어지는 효과도 같은 묶음에 들고, 여러 번 가리켜도 하나다.
TEST(AbilityTemplate_CopiesTheLinkedEffects) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    scene.Edit(asset).durationPolicy = EffectDurationPolicy::Infinite;
    AddEveryRule(scene, asset);
    const auto set = scene.Built(asset);
    CHECK(set->Effects().Size() == 3);
    const AbilityEffectTemplate& effect = set->Effect(AbilityTemplateSet::Root);
    CHECK(effect.copyCallerData);
    REQUIRE(effect.onApplied.Size() == 2);
    const EffectLinkTemplate& first = effect.onApplied[0];
    CHECK(first.endWithOwner && first.stacksToRemove == 2);
    CHECK(first.requiredSourceTags.HasExact(scene.dictionary.Find("Team")));
    CHECK(set->Effect(first.effect).durationPolicy == EffectDurationPolicy::Infinite);
    const EffectLinkTemplate& second = effect.onApplied[1];
    // 수를 적지 않으면 모두 뺀다.
    CHECK(!second.endWithOwner && second.stacksToRemove == EffectLinkTemplate::AllStacks);
    CHECK(second.requiredSourceTags.IsEmpty() && second.effect == first.effect);
    REQUIRE(effect.onCompleteAlways.Size() == 1 && effect.onExpired.Size() == 1 &&
            effect.onRemovedEarly.Size() == 1);
    CHECK(set->Effect(effect.onCompleteAlways[0]).IsInstant());
    CHECK(effect.onExpired[0] == first.effect);
    CHECK(effect.onRemovedEarly[0] == AbilityTemplateSet::Root);
}

TEST(AbilityTemplate_CueLevelIsClamped) {
    SystemAllocator allocator;
    const tags::TagDictionary dictionary(allocator);
    EffectCueTemplate cue(dictionary, allocator);
    // 범위가 없으면 늘 1이다.
    CHECK(cue.NormalizedLevel(0.0f) == 1.0f);
    cue.minLevel = 2.0f;
    cue.maxLevel = 4.0f;
    CHECK(cue.NormalizedLevel(1.0f) == 0.0f);
    CHECK(cue.NormalizedLevel(3.0f) == 0.5f);
    CHECK(cue.NormalizedLevel(9.0f) == 1.0f);
}

TEST(AbilityTemplate_CurveRowOutlivesItsTable) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    const ObjectHandle table = scene.Table("Damage", 2.0f, 6.0f);
    const ObjectHandle magnitude = scene.Leveled(asset, 10.0f);
    LeveledValue& value = scene.Get<LeveledMagnitude>(magnitude).magnitude;
    scene.Link<LeveledMagnitude>(magnitude, value.table, table);
    value.row = scene.Text("Damage");
    (void)scene.Modifier(asset, "health", AttributeOp::Add, magnitude);

    const SharedPtr<const AbilityTemplateSet> set = scene.Built(asset);
    scene.Discard(asset);
    scene.Discard(table);
    const LeveledValueTemplate& copied = set->Effect(AbilityTemplateSet::Root)
                                             .modifiers[0]
                                             .magnitude.Get<LeveledMagnitudeTemplate>()
                                             .magnitude;
    CHECK(!copied.IsConstant());
    CHECK(copied.At(1.0f) == 20.0f);
    CHECK(copied.At(2.0f) == 40.0f);
    CHECK(copied.At(3.0f) == 60.0f);
}

TEST(AbilityTemplate_CopiesTangentRow) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    const ObjectHandle table = scene.TangentTable("Smooth", 2.0f, 6.0f);
    const ObjectHandle magnitude = scene.Leveled(asset, 10.0f);
    LeveledValue& value = scene.Get<LeveledMagnitude>(magnitude).magnitude;
    scene.Link<LeveledMagnitude>(magnitude, value.table, table);
    value.row = scene.Text("Smooth");
    (void)scene.Modifier(asset, "health", AttributeOp::Add, magnitude);

    const SharedPtr<const AbilityTemplateSet> set = scene.Built(asset);
    scene.Discard(table);
    const LeveledValueTemplate& copied = set->Effect(AbilityTemplateSet::Root)
                                             .modifiers[0]
                                             .magnitude.Get<LeveledMagnitudeTemplate>()
                                             .magnitude;
    CHECK(copied.At(1.0f) == 20.0f);
    CHECK(copied.At(3.0f) == 60.0f);
}

TEST(AbilityTemplate_ZeroPeriodIsNoPeriodEvenWithCurve) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    const ObjectHandle table = scene.Table("Period", 1.0f, 2.0f);
    AbilityEffect& data = scene.Edit(asset);
    scene.Link<AbilityEffect>(asset, data.period.table, table);
    data.period.row = scene.Text("Period");
    // 0을 곱하므로 주기가 없는 Instant 효과다.
    CHECK(scene.Issues(asset).IsEmpty());
    CHECK(!scene.Built(asset)->Effect(AbilityTemplateSet::Root).HasPeriod());
}

TEST(AbilityTemplate_ReadsAttributeAndCallerMagnitudes) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    const ObjectHandle table = scene.Table("Scale", 0.0f, 1.0f);
    const ObjectHandle read =
        scene.FromAttribute(asset, "mana", AttributeCaptureSide::Target, true);
    AttributeMagnitude& source = scene.Get<AttributeMagnitude>(read);
    source.value = AttributeCaptureValue::UpToChannel;
    source.channel = 3;
    scene.Link<AttributeMagnitude>(read, source.curve.table, table);
    source.curve.row = scene.Text("Scale");
    scene.AddTag(source.sourceTags, "Team");
    scene.AddTag(source.targetTags, "State.Rooted");
    source.coefficient.value = 2.0f;
    source.preAdd.value = 3.0f;
    source.postAdd.value = 4.0f;
    (void)scene.Modifier(asset, "health", AttributeOp::Add, read);

    const ObjectHandle given = scene.Sub<CallerMagnitude>(asset);
    CallerMagnitude& caller = scene.Get<CallerMagnitude>(given);
    caller.tag = tags::Tag{scene.dictionary.IdOf(scene.dictionary.Find("Team"))};
    caller.name = scene.Text("Damage");
    caller.optional = true;
    caller.fallback = -5.0f;
    (void)scene.Modifier(asset, "health", AttributeOp::Add, given);

    const VitalKeys keys;
    const SharedPtr<const AbilityTemplateSet> set = scene.Built(asset);
    const AbilityEffectTemplate& effect = set->Effect(AbilityTemplateSet::Root);
    const auto& attribute = effect.modifiers[0].magnitude.Get<AttributeMagnitudeTemplate>();
    REQUIRE(effect.captures.Size() == 1);
    CHECK(attribute.capture == 0);
    CHECK((effect.captures[0] == AttributeCapture{keys.mana, AttributeCaptureSide::Target, true}));
    CHECK(attribute.value == AttributeCaptureValue::UpToChannel);
    CHECK(attribute.channel == 3);
    REQUIRE(attribute.curve);
    CHECK(attribute.curve->Evaluate(2.0f) == 0.5f);
    CHECK(attribute.sourceTags.HasExact(scene.dictionary.Find("Team")));
    CHECK(attribute.targetTags.HasExact(scene.dictionary.Find("State.Rooted")));
    CHECK(attribute.coefficient.value == 2.0f);
    CHECK(attribute.preAdd.value == 3.0f);
    CHECK(attribute.postAdd.value == 4.0f);

    const auto& byCaller = effect.modifiers[1].magnitude.Get<CallerMagnitudeTemplate>();
    CHECK(byCaller.tag == scene.dictionary.Find("Team"));
    CHECK(byCaller.name == scene.Text("Damage"));
    CHECK(byCaller.optional);
    CHECK(byCaller.fallback == -5.0f);
}

TEST(AbilityTemplate_ReadsEachAttributeOnce) {
    EffectScene scene;
    const ObjectHandle asset = scene.Effect();
    const auto add = [&](StringView attribute, AttributeCaptureSide side, bool snapshot) noexcept {
        (void)scene.Modifier(asset, "health", AttributeOp::Add,
                             scene.FromAttribute(asset, attribute, side, snapshot));
    };
    add("mana", AttributeCaptureSide::Source, false);
    add("mana", AttributeCaptureSide::Target, false);
    add("mana", AttributeCaptureSide::Source, false);
    add("mana", AttributeCaptureSide::Source, true);
    add("maxHealth", AttributeCaptureSide::Source, false);
    // 기간의 크기도 같은 목록을 쓴다.
    AbilityEffect& data = scene.Edit(asset);
    data.durationPolicy = EffectDurationPolicy::Timed;
    scene.Link<AbilityEffect>(
        asset, data.duration,
        scene.FromAttribute(asset, "maxHealth", AttributeCaptureSide::Source));

    const SharedPtr<const AbilityTemplateSet> set = scene.Built(asset);
    const AbilityEffectTemplate& effect = set->Effect(AbilityTemplateSet::Root);
    CHECK(effect.captures.Size() == 4);
    const auto captureOf = [&](usize modifier) noexcept {
        return effect.modifiers[modifier].magnitude.Get<AttributeMagnitudeTemplate>().capture;
    };
    CHECK(captureOf(0) == captureOf(2));
    CHECK(captureOf(0) != captureOf(1));
    CHECK(captureOf(0) != captureOf(3));
    CHECK(effect.duration.Value().Get<AttributeMagnitudeTemplate>().capture == captureOf(4));
}

TEST(AbilityTemplate_FollowsEffectsThatOverflowIntoEachOther) {
    EffectScene scene;
    const ObjectHandle first = scene.Effect();
    const ObjectHandle second = scene.Effect();
    const ObjectHandle third = scene.Effect();
    const auto link = [&](ObjectHandle from, ObjectHandle to) noexcept {
        AbilityEffect& data = scene.Edit(from);
        data.stacking = EffectStacking::ByTarget;
        data.stackLimit = 2;
        data.durationPolicy = EffectDurationPolicy::Infinite;
        scene.Append<AbilityEffect>(from, data.overflowEffects, to);
    };
    link(first, second);
    link(first, third);
    link(second, first);
    link(third, second);

    const SharedPtr<const AbilityTemplateSet> set = scene.Built(first);
    REQUIRE(set->Effects().Size() == 3);
    const auto assetAt = [&](uint32 effect, usize item) noexcept {
        return set->Effect(set->Effect(effect).overflowEffects[item]).asset;
    };
    const uint32 toSecond = set->Effect(AbilityTemplateSet::Root).overflowEffects[0];
    const uint32 toThird = set->Effect(AbilityTemplateSet::Root).overflowEffects[1];
    CHECK(set->Effect(toSecond).asset == asset_test::FixedId(EffectScene::FirstPackage + 2));
    CHECK(set->Effect(toThird).asset == asset_test::FixedId(EffectScene::FirstPackage + 3));
    CHECK(assetAt(toSecond, 0) == asset_test::FixedId(EffectScene::FirstPackage + 1));
    CHECK(set->Effect(toThird).overflowEffects[0] == toSecond);
}

TEST(AbilityTemplate_ReportsEveryProblemOfEveryEffect) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle first = scene.Effect();
    const ObjectHandle second = scene.Effect();
    AbilityEffect& data = scene.Edit(first);
    data.durationPolicy = EffectDurationPolicy::Infinite;
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 1;
    // denyOverflow가 없다.
    data.clearOnOverflow = true;
    scene.Append<AbilityEffect>(first, data.overflowEffects, second);
    scene.Append<AbilityEffect>(first, data.modifiers, ObjectHandle{});
    // 넘침 효과의 잘못이다.
    scene.Append<AbilityEffect>(second, scene.Edit(second).cues, scene.Sub<EffectCue>(second));

    CHECK(scene.Build(first).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(3, 0, "the cue has no tag (cue 0)"));
}

TEST(AbilityTemplate_RefusesEffectWithoutAssetId) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle outer = scene.Effect();
    const ObjectHandle inner = scene.Sub<AbilityEffect>(outer);
    CHECK(scene.Build(inner).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "it is not the main asset of a package (effect 0)"));
}

TEST(AbilityTemplate_RefusesObjectThatIsGone) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle asset = scene.Effect();
    scene.Discard(asset);
    CHECK(scene.Build(asset).Error() == ErrorCode::Destroyed);
    Array<AbilityEffectIssue> issues(scene.env.allocator);
    CHECK(ValidateAbilityEffect(scene.assets, scene.access, asset, scene.dictionary, issues)
              .Error() == ErrorCode::Destroyed);
    CHECK(issues.IsEmpty());
    CHECK(logs.Took(0));
}

TEST(AbilityTemplate_ReportsAllocationFailure) {
    EffectScene scene;
    AbilityLogs logs;
    const ObjectHandle asset = scene.Effect();
    const ObjectHandle other = scene.Effect();
    const ObjectHandle table = scene.Table("Damage", 1.0f, 2.0f);
    const ObjectHandle magnitude = scene.FromAttribute(asset, "mana", AttributeCaptureSide::Source);
    AttributeMagnitude& source = scene.Get<AttributeMagnitude>(magnitude);
    scene.Link<AttributeMagnitude>(magnitude, source.curve.table, table);
    source.curve.row = scene.Text("Damage");
    scene.AddTag(source.sourceTags, "Team");
    (void)scene.Modifier(asset, "health", AttributeOp::Add, magnitude);
    const ObjectHandle given = scene.Sub<CallerMagnitude>(asset);
    scene.Get<CallerMagnitude>(given).name = scene.Text("Damage");
    EffectModifier& line =
        scene.Get<EffectModifier>(scene.Modifier(asset, "health", AttributeOp::Add, given));
    scene.AddTag(line.sourceTags.required, "Team");
    scene.AddTag(line.sourceTags.ignored, "State.Rooted");
    const tags::Tag team{scene.dictionary.IdOf(scene.dictionary.Find("Team"))};
    REQUIRE(tags::TryMakeTagQuery(tags::TagQueryExpressionType::AnyTagsMatch,
                                  Span<const tags::Tag>(&team, 1), line.targetTags.query));
    scene.SetDuration(asset, 5.0f);
    AbilityEffect& data = scene.Edit(asset);
    data.stacking = EffectStacking::BySource;
    data.stackLimit = 1;
    scene.Append<AbilityEffect>(asset, data.overflowEffects, other);
    const ObjectHandle cue = scene.Sub<EffectCue>(asset);
    scene.AddTag(scene.Get<EffectCue>(cue).tags, "Team");
    scene.Append<AbilityEffect>(asset, data.cues, cue);
    AddEveryRule(scene, asset);
    // 다른 효과를 지우는 효과는 주기를 갖지 못하므로, 즉시 효과인 넘침 효과에 더한다.
    AddCalculations(scene, other);

    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        const auto made = scene.Build(asset);
        scene.memory.DisableFailure();
        finished = made.Error() != ErrorCode::OutOfMemory;
        CHECK(!finished || (made.IsOk() && attempt > 1));
    }

    // 메모리가 없는 것은 에셋의 잘못이 아니다.
    CHECK(logs.Took(0));
}

} // namespace ability_template_tests_file
} // namespace
} // namespace rocks::test
