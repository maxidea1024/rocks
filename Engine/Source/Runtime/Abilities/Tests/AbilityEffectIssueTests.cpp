#include "AbilityCalculationTestSupport.h"

#include <Abilities/AbilityEffectIssue.h>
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
#include <AbilitiesTestFixtures/TestEmptyEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestEmptyEffectRule.h>
#include <AbilitiesTestFixtures/TestSecondEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestSecondEffectRule.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>
#include <Platform/PlatformMath.h>

// 효과 에셋의 검사 규칙이다(Docs/Design/Abilities 3.6절). 규칙마다 맞는 값과 틀린 값을 본다.
namespace rocks::test {
namespace {
namespace ability_effect_issue_tests_file {

using abilities_fixture::TestEffectCondition;
using abilities_fixture::TestEffectRule;
using abilities_fixture::TestEmptyEffectRule;
using abilities_fixture::TestSecondEffectRule;
using ability_test::EffectScene;
using ability_test::TestEffectExecution;
using ability_test::TestMagnitudeCalculation;
using Kind = AbilityEffectIssue::Kind;
using Part = AbilityEffectIssue::Part;

// effect의 잘못이 이것 하나인지다.
bool Only(EffectScene& scene, ObjectHandle effect, Kind kind, Part part, uint32 item = 0) noexcept {
    const Array<AbilityEffectIssue> issues = scene.Issues(effect);
    return issues.Size() == 1 && issues[0] == AbilityEffectIssue{kind, part, item};
}

float NotANumber() noexcept {
    return platform::PlatformMath::QuietNaN<float>();
}

// 끝없이 붙는 효과다.
ObjectHandle Lasting(EffectScene& scene) noexcept {
    const ObjectHandle effect = scene.Effect();
    scene.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    return effect;
}

TEST(AbilityEffectIssue_TimedEffectNeedsDuration) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    scene.Edit(effect).durationPolicy = EffectDurationPolicy::Timed;
    CHECK(Only(scene, effect, Kind::MissingDuration, Part::Duration));
    scene.SetDuration(effect, 1.0f);
    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_ConstantTimesHaveALowerLimit) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    scene.SetDuration(effect, AbilityMinimumSeconds);
    AbilityEffect& data = scene.Edit(effect);
    data.period.value = AbilityMinimumSeconds;
    CHECK(scene.Issues(effect).IsEmpty());

    data.period.value = AbilityMinimumSeconds / 2.0f;
    CHECK(Only(scene, effect, Kind::TooShort, Part::Period));
    data.period.value = -1.0f;
    CHECK(Only(scene, effect, Kind::TooShort, Part::Period));
    data.period.value = 0.0f;

    scene.SetDuration(effect, 0.0f);
    CHECK(Only(scene, effect, Kind::TooShort, Part::Duration));
    scene.SetDuration(effect, 1.0f);
    scene.Link<AbilityEffect>(effect, data.maxDuration, scene.Leveled(effect, -1.0f));
    CHECK(Only(scene, effect, Kind::TooShort, Part::MaxDuration));
}

TEST(AbilityEffectIssue_CurvedTimesAreCheckedWhenApplied) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle table = scene.Table("Time", 0.0f, 1.0f);
    const ObjectHandle duration = scene.Leveled(effect, 0.0001f);
    LeveledValue& value = scene.Get<LeveledMagnitude>(duration).magnitude;
    scene.Link<LeveledMagnitude>(duration, value.table, table);
    value.row = scene.Text("Time");
    AbilityEffect& data = scene.Edit(effect);
    data.durationPolicy = EffectDurationPolicy::Timed;
    scene.Link<AbilityEffect>(effect, data.duration, duration);
    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_ZeroTimeIsTooShortEvenWithCurve) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle table = scene.Table("Time", 1.0f, 2.0f);
    // 테이블만 고르고 value를 0으로 두었다. 곱하므로 어느 레벨에서도 0초다.
    const ObjectHandle zero = scene.Leveled(effect, 0.0f);
    LeveledValue& value = scene.Get<LeveledMagnitude>(zero).magnitude;
    scene.Link<LeveledMagnitude>(zero, value.table, table);
    value.row = scene.Text("Time");
    AbilityEffect& data = scene.Edit(effect);
    data.durationPolicy = EffectDurationPolicy::Timed;
    scene.Link<AbilityEffect>(effect, data.duration, zero);
    CHECK(Only(scene, effect, Kind::TooShort, Part::Duration));
    scene.SetDuration(effect, 1.0f);
    scene.Link<AbilityEffect>(effect, data.maxDuration, zero);
    CHECK(Only(scene, effect, Kind::TooShort, Part::MaxDuration));
}

TEST(AbilityEffectIssue_UnreadableTimeIsNotAlsoTooShort) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    AbilityEffect& data = scene.Edit(effect);
    data.durationPolicy = EffectDurationPolicy::Timed;
    const ObjectHandle gone = scene.Leveled(effect, 1.0f);
    scene.Link<AbilityEffect>(effect, data.duration, gone);
    scene.Discard(gone);
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Duration));

    // 커브를 읽지 못한 값도, 유한하지 않은 값도 길이를 말하지 못한다.
    const ObjectHandle broken = scene.Leveled(effect, AbilityMinimumSeconds / 2.0f);
    LeveledValue& value = scene.Get<LeveledMagnitude>(broken).magnitude;
    value.row = scene.Text("NoSuchRow");
    scene.Link<AbilityEffect>(effect, data.duration, broken);
    CHECK(Only(scene, effect, Kind::MissingCurveTable, Part::Duration));
    scene.Link<LeveledMagnitude>(broken, value.table, scene.Table("Time", 1.0f, 2.0f));
    CHECK(Only(scene, effect, Kind::MissingCurveRow, Part::Duration));

    scene.SetDuration(effect, 1.0f);
    data.period.value = -platform::PlatformMath::Infinity<float>();
    CHECK(Only(scene, effect, Kind::NotFinite, Part::Period));
}

TEST(AbilityEffectIssue_UnusedCellsAreNotRead) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    AbilityEffect& data = scene.Edit(effect);
    // 주기가 0이면 테이블과 행을 쓰지 않는다.
    data.period.row = scene.Text("NoSuchRow");
    CHECK(scene.Issues(effect).IsEmpty());
    // 쌓지 않으면 넘침 칸을 쓰지 않는다.
    data.clearOnOverflow = true;
    data.stackLimit = 2;
    scene.Append<AbilityEffect>(effect, data.overflowEffects, ObjectHandle{});
    CHECK(scene.Issues(effect).IsEmpty());
    CHECK(!scene.Built(effect)->Effect(AbilityTemplateSet::Root).clearOnOverflow);
}

TEST(AbilityEffectIssue_UnusedDurationIsNotRead) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    scene.Link<AbilityEffect>(effect, scene.Edit(effect).duration, scene.Leveled(effect, -1.0f));
    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_InstantEffectHasNoPeriodOrStacks) {
    EffectScene scene;
    const ObjectHandle periodic = scene.Effect();
    scene.Edit(periodic).period.value = 1.0f;
    CHECK(Only(scene, periodic, Kind::InstantPeriod, Part::Period));
    scene.Edit(periodic).durationPolicy = EffectDurationPolicy::Infinite;
    CHECK(scene.Issues(periodic).IsEmpty());

    const ObjectHandle stacked = scene.Effect();
    scene.Edit(stacked).stacking = EffectStacking::BySource;
    CHECK(Only(scene, stacked, Kind::InstantStacking, Part::Effect));
    scene.Edit(stacked).durationPolicy = EffectDurationPolicy::Infinite;
    CHECK(scene.Issues(stacked).IsEmpty());
}

TEST(AbilityEffectIssue_ClearNeedsDeny) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    scene.Edit(effect).stacking = EffectStacking::ByTarget;
    scene.Edit(effect).stackLimit = 2;
    scene.Edit(effect).clearOnOverflow = true;
    CHECK(Only(scene, effect, Kind::ClearWithoutDeny, Part::Effect));
    scene.Edit(effect).denyOverflow = true;
    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_OverflowNeedsLimit) {
    EffectScene scene;
    const ObjectHandle spilling = Lasting(scene);
    AbilityEffect& data = scene.Edit(spilling);
    data.stacking = EffectStacking::ByTarget;
    scene.Append<AbilityEffect>(spilling, data.overflowEffects, scene.Effect());
    CHECK(Only(scene, spilling, Kind::OverflowWithoutLimit, Part::Effect));
    data.stackLimit = 2;
    CHECK(scene.Issues(spilling).IsEmpty());

    const ObjectHandle denying = Lasting(scene);
    AbilityEffect& other = scene.Edit(denying);
    other.stacking = EffectStacking::ByTarget;
    other.denyOverflow = true;
    CHECK(Only(scene, denying, Kind::OverflowWithoutLimit, Part::Effect));
    other.stackLimit = 1;
    CHECK(scene.Issues(denying).IsEmpty());
}

TEST(AbilityEffectIssue_EffectMustBeAMainAsset) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    const ObjectHandle inner = scene.Sub<AbilityEffect>(effect);
    CHECK(Only(scene, inner, Kind::NotMainAsset, Part::Effect));
    // 다른 에셋 안에 든 효과를 가리켜도 가리키는 쪽에서 알린다.
    AbilityEffect& data = scene.Edit(effect);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 2;
    scene.Append<AbilityEffect>(effect, data.overflowEffects, scene.Effect());
    scene.Append<AbilityEffect>(effect, data.overflowEffects, inner);
    CHECK(Only(scene, effect, Kind::NotMainAsset, Part::OverflowEffect, 1));
}

TEST(AbilityEffectIssue_KeepsProblemsOfOtherEffects) {
    EffectScene scene;
    const ObjectHandle first = scene.Effect();
    const ObjectHandle second = scene.Effect();
    scene.Edit(first).durationPolicy = EffectDurationPolicy::Timed;
    scene.Edit(second).durationPolicy = EffectDurationPolicy::Timed;
    Array<AbilityEffectIssue> issues(scene.env.allocator);
    REQUIRE(ValidateAbilityEffect(scene.assets, scene.access, first, scene.dictionary, issues));
    REQUIRE(ValidateAbilityEffect(scene.assets, scene.access, second, scene.dictionary, issues));
    REQUIRE(issues.Size() == 2);
    CHECK(issues[0] == issues[1]);
}

TEST(AbilityEffectIssue_OverflowEntryMustBeAnotherEffect) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    AbilityEffect& data = scene.Edit(effect);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 2;
    scene.Append<AbilityEffect>(effect, data.overflowEffects, scene.Effect());
    scene.Append<AbilityEffect>(effect, data.overflowEffects, effect);
    CHECK(Only(scene, effect, Kind::OverflowIntoItself, Part::OverflowEffect, 1));

    const ObjectHandle empty = Lasting(scene);
    AbilityEffect& other = scene.Edit(empty);
    other.stacking = EffectStacking::ByTarget;
    other.stackLimit = 2;
    scene.Append<AbilityEffect>(empty, other.overflowEffects, ObjectHandle{});
    CHECK(Only(scene, empty, Kind::Unreadable, Part::OverflowEffect));
}

TEST(AbilityEffectIssue_ModifierMustBeReadable) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    (void)scene.Modifier(effect, "health", AttributeOp::Add);
    const ObjectHandle broken = scene.Modifier(effect, "health", AttributeOp::Add);
    CHECK(scene.Issues(effect).IsEmpty());
    scene.Discard(broken);
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Modifier, 1));
}

TEST(AbilityEffectIssue_ModifierNeedsMagnitude) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle magnitude = scene.Leveled(effect, 1.0f);
    const ObjectHandle modifier = scene.Modifier(effect, "health", AttributeOp::Add, magnitude);
    scene.Discard(magnitude);
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Modifier));
    scene.Link<EffectModifier>(modifier, scene.Get<EffectModifier>(modifier).magnitude,
                               ObjectHandle{});
    CHECK(Only(scene, effect, Kind::MissingMagnitude, Part::Modifier));
}

TEST(AbilityEffectIssue_ChannelsAreZeroToNine) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle read = scene.FromAttribute(effect, "mana", AttributeCaptureSide::Source);
    const ObjectHandle modifier = scene.Modifier(effect, "health", AttributeOp::Add, read);
    scene.Get<EffectModifier>(modifier).channel = 10;
    CHECK(Only(scene, effect, Kind::InvalidChannel, Part::Modifier));
    scene.Get<EffectModifier>(modifier).channel = 9;
    CHECK(scene.Issues(effect).IsEmpty());

    // 읽는 마지막 단계는 UpToChannel일 때만 쓴다.
    AttributeMagnitude& source = scene.Get<AttributeMagnitude>(read);
    source.channel = 10;
    CHECK(scene.Issues(effect).IsEmpty());
    source.value = AttributeCaptureValue::UpToChannel;
    CHECK(Only(scene, effect, Kind::InvalidChannel, Part::Modifier));
}

TEST(AbilityEffectIssue_AttributeMustExist) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle modifier = scene.Modifier(effect, "health", AttributeOp::Add);
    AttributeRef& attribute = scene.Get<EffectModifier>(modifier).attribute;
    attribute.attribute = scene.Text("noSuchAttribute");
    CHECK(Only(scene, effect, Kind::UnknownAttribute, Part::Modifier));
    // 수치가 아닌 필드다.
    attribute.attribute = scene.Text("regeneration");
    CHECK(Only(scene, effect, Kind::UnknownAttribute, Part::Modifier));
    attribute.set = ClassRef<AttributeSet>(TypeId{Guid{1, 2}});
    CHECK(Only(scene, effect, Kind::UnknownAttributeSet, Part::Modifier));
    // 수치 묶음이 아닌 클래스다.
    attribute.set = ClassRef<AttributeSet>(TypeIdOf<AbilityEffect>());
    CHECK(Only(scene, effect, Kind::NotAttributeSet, Part::Modifier));
    attribute = AttributeRef{};
    CHECK(Only(scene, effect, Kind::MissingAttribute, Part::Modifier));
}

TEST(AbilityEffectIssue_AttributeMagnitudeNeedsAttribute) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle read = scene.Sub<AttributeMagnitude>(effect);
    (void)scene.Modifier(effect, "health", AttributeOp::Add, read);
    CHECK(Only(scene, effect, Kind::MissingAttribute, Part::Modifier));
}

TEST(AbilityEffectIssue_TagsMustBeInTheDictionary) {
    EffectScene scene;
    const tags::Tag unknown{Guid{3, 4}};
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle modifier = scene.Modifier(effect, "health", AttributeOp::Add);
    tags::TagSet& required = scene.Get<EffectModifier>(modifier).targetTags.required;
    REQUIRE(required.tags.TryPushBack(unknown));
    REQUIRE(required.tags.TryPushBack(tags::Tag{Guid{5, 6}}));
    // 같은 자리의 같은 잘못은 한 번만 알린다.
    CHECK(Only(scene, effect, Kind::UnknownTag, Part::Modifier));

    const ObjectHandle caller = scene.Effect();
    const ObjectHandle magnitude = scene.Sub<CallerMagnitude>(caller);
    scene.Get<CallerMagnitude>(magnitude).tag = unknown;
    (void)scene.Modifier(caller, "health", AttributeOp::Add, magnitude);
    CHECK(Only(scene, caller, Kind::UnknownTag, Part::Modifier));

    const ObjectHandle signal = scene.Effect();
    const ObjectHandle cue = scene.Sub<EffectCue>(signal);
    REQUIRE(scene.Get<EffectCue>(cue).tags.tags.TryPushBack(unknown));
    scene.Append<AbilityEffect>(signal, scene.Edit(signal).cues, cue);
    CHECK(Only(scene, signal, Kind::UnknownTag, Part::Cue));
}

TEST(AbilityEffectIssue_AttributeMagnitudeIsCheckedThroughout) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle read = scene.FromAttribute(effect, "mana", AttributeCaptureSide::Source);
    (void)scene.Modifier(effect, "health", AttributeOp::Add, read);
    AttributeMagnitude& source = scene.Get<AttributeMagnitude>(read);
    CHECK(scene.Issues(effect).IsEmpty());

    for (tags::TagSet* const filter : {&source.sourceTags, &source.targetTags}) {
        REQUIRE(filter->tags.TryPushBack(tags::Tag{Guid{3, 4}}));
        CHECK(Only(scene, effect, Kind::UnknownTag, Part::Modifier));
        filter->tags.Clear();
    }

    source.curve.row = scene.Text("NoSuchRow");
    CHECK(Only(scene, effect, Kind::MissingCurveTable, Part::Modifier));
    scene.Link<AttributeMagnitude>(read, source.curve.table, scene.Table("Scale", 0.0f, 1.0f));
    CHECK(Only(scene, effect, Kind::MissingCurveRow, Part::Modifier));
    source.curve.row = scene.Text("Scale");
    CHECK(scene.Issues(effect).IsEmpty());

    for (LeveledValue* const number : {&source.coefficient, &source.preAdd, &source.postAdd}) {
        const float good = number->value;
        number->value = NotANumber();
        CHECK(Only(scene, effect, Kind::NotFinite, Part::Modifier));
        number->value = good;
    }

    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_TagQueryMustBeWellFormed) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle modifier = scene.Modifier(effect, "health", AttributeOp::Add);
    // 식 없이 태그만 있다.
    tags::TagQuery& query = scene.Get<EffectModifier>(modifier).sourceTags.query;
    REQUIRE(
        query.tags.TryPushBack(tags::Tag{scene.dictionary.IdOf(scene.dictionary.Find("Team"))}));
    CHECK(Only(scene, effect, Kind::MalformedTagQuery, Part::Modifier));

    // 깨진 질의가 같은 조건의 모르는 태그를 가리지 않는다.
    tags::TagSet& ignored = scene.Get<EffectModifier>(modifier).sourceTags.ignored;
    REQUIRE(ignored.tags.TryPushBack(tags::Tag{Guid{3, 4}}));
    const Array<AbilityEffectIssue> issues = scene.Issues(effect);
    REQUIRE(issues.Size() == 2);
    CHECK((issues[1] == AbilityEffectIssue{Kind::UnknownTag, Part::Modifier, 0}));
}

TEST(AbilityEffectIssue_CurveRowMustExist) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    const ObjectHandle table = scene.Table("Period", 1.0f, 2.0f);
    AbilityEffect& data = scene.Edit(effect);
    data.period.value = 1.0f;
    scene.Link<AbilityEffect>(effect, data.period.table, table);
    CHECK(Only(scene, effect, Kind::MissingCurveRow, Part::Period));
    data.period.row = scene.Text("Period");
    CHECK(scene.Issues(effect).IsEmpty());
    scene.Discard(table);
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Period));
}

TEST(AbilityEffectIssue_NumbersMustBeFinite) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle magnitude = scene.Leveled(effect, NotANumber());
    (void)scene.Modifier(effect, "health", AttributeOp::Add, magnitude);
    CHECK(Only(scene, effect, Kind::NotFinite, Part::Modifier));

    const ObjectHandle caller = scene.Effect();
    const ObjectHandle given = scene.Sub<CallerMagnitude>(caller);
    scene.Get<CallerMagnitude>(given).name = scene.Text("Damage");
    scene.Get<CallerMagnitude>(given).fallback = NotANumber();
    (void)scene.Modifier(caller, "health", AttributeOp::Add, given);
    CHECK(Only(scene, caller, Kind::NotFinite, Part::Modifier));
}

TEST(AbilityEffectIssue_CallerMagnitudeNeedsTagOrName) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle given = scene.Sub<CallerMagnitude>(effect);
    (void)scene.Modifier(effect, "health", AttributeOp::Add, given);
    CHECK(Only(scene, effect, Kind::MissingCallerKey, Part::Modifier));
    scene.Get<CallerMagnitude>(given).name = scene.Text("Damage");
    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_CueNeedsTagAndOrderedLevels) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle made = scene.Sub<EffectCue>(effect);
    scene.Append<AbilityEffect>(effect, scene.Edit(effect).cues, made);
    CHECK(Only(scene, effect, Kind::MissingCueTag, Part::Cue));
    EffectCue& cue = scene.Get<EffectCue>(made);
    scene.AddTag(cue.tags, "Team");
    CHECK(scene.Issues(effect).IsEmpty());
    cue.minLevel = 2.0f;
    cue.maxLevel = 1.0f;
    CHECK(Only(scene, effect, Kind::InvalidCueLevels, Part::Cue));
    cue.minLevel = NotANumber();
    CHECK(Only(scene, effect, Kind::NotFinite, Part::Cue));
    cue.minLevel = 0.0f;
    cue.magnitude.set = ClassRef<AttributeSet>::Of<ability_test::TestVitalsSet>();
    CHECK(Only(scene, effect, Kind::UnknownAttribute, Part::Cue));
    // 묶음 없이 이름만 있다.
    cue.magnitude.set = {};
    cue.magnitude.attribute = scene.Text("health");
    CHECK(Only(scene, effect, Kind::MissingAttribute, Part::Cue));
}

TEST(AbilityEffectIssue_OneRuleOfEachKind) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    (void)scene.AddRule<EffectChance>(effect);
    (void)scene.AddRule<TestEffectRule>(effect);
    // 파생한 클래스는 다른 종류다.
    (void)scene.AddRule<TestSecondEffectRule>(effect);
    CHECK(scene.Issues(effect).IsEmpty());
    (void)scene.AddRule<EffectChance>(effect);
    CHECK(Only(scene, effect, Kind::DuplicateRule, Part::Rule, 3));

    const ObjectHandle game = Lasting(scene);
    (void)scene.AddRule<TestEffectRule>(game);
    (void)scene.AddRule<TestEffectRule>(game);
    CHECK(Only(scene, game, Kind::DuplicateRule, Part::Rule, 1));
}

TEST(AbilityEffectIssue_RuleMustBeReadable) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    (void)scene.AddRule<EffectChance>(effect);
    scene.Append<AbilityEffect>(effect, scene.Edit(effect).rules, ObjectHandle{});
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Rule, 1));
}

TEST(AbilityEffectIssue_InstantEffectHasNoLastingRules) {
    EffectScene scene;
    const ObjectHandle granting = scene.Effect();
    scene.AddTag(scene.AddRule<EffectGrantedTags>(granting).tags, "Team");
    CHECK(Only(scene, granting, Kind::InstantRule, Part::Rule));
    scene.Edit(granting).durationPolicy = EffectDurationPolicy::Infinite;
    CHECK(scene.Issues(granting).IsEmpty());

    // 태그 조건은 적용 조건만 쓴다.
    const ObjectHandle effect = scene.Effect();
    EffectTagConditions& conditions = scene.AddRule<EffectTagConditions>(effect);
    scene.AddTag(conditions.application.required, "Team");
    CHECK(scene.Issues(effect).IsEmpty());
    for (tags::TagRequirements* const lasting : {&conditions.ongoing, &conditions.removal}) {
        scene.AddTag(lasting->ignored, "State");
        CHECK(Only(scene, effect, Kind::InstantRule, Part::Rule));
        lasting->ignored.tags.Clear();
    }

    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_GrantedTagsMustNotBreakTheConditions) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    scene.AddTag(scene.AddRule<EffectGrantedTags>(effect).tags, "State.Stunned.Long");
    EffectTagConditions& conditions = scene.AddRule<EffectTagConditions>(effect);
    // 부모 태그도 맞는다. 붙자마자 스스로 꺼진다.
    scene.AddTag(conditions.ongoing.ignored, "State.Stunned");
    CHECK(Only(scene, effect, Kind::RuleBreaksItself, Part::Rule, 1));
    conditions.ongoing.ignored.tags.Clear();

    // 붙자마자 스스로 지워진다.
    scene.AddTag(conditions.removal.required, "State.Stunned");
    CHECK(Only(scene, effect, Kind::RuleBreaksItself, Part::Rule, 1));
    // 다른 태그도 있어야 지워지면 잘못이 아니다.
    scene.AddTag(conditions.removal.required, "Team");
    CHECK(scene.Issues(effect).IsEmpty());
    conditions.removal.required.tags.Clear();
    scene.AddTag(conditions.removal.required, "State.Stunned");
    scene.AddTag(conditions.removal.ignored, "Team");
    CHECK(scene.Issues(effect).IsEmpty());

    // 스스로 켜 두는 것은 괜찮다.
    conditions.removal.required.tags.Clear();
    conditions.removal.ignored.tags.Clear();
    scene.AddTag(conditions.ongoing.required, "State.Stunned");
    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_RuleValuesAreChecked) {
    EffectScene scene;
    const tags::Tag unknown{Guid{3, 4}};
    const ObjectHandle effect = Lasting(scene);
    tags::TagSet& own = scene.AddRule<EffectAssetTags>(effect).tags;
    tags::TagSet& granted = scene.AddRule<EffectGrantedTags>(effect).tags;
    EffectTagConditions& conditions = scene.AddRule<EffectTagConditions>(effect);
    LeveledValue& chance = scene.AddRule<EffectChance>(effect).chance;
    CHECK(scene.Issues(effect).IsEmpty());

    struct TagCell {
        tags::TagSet* tags;
        uint32 item;
    };
    for (const TagCell cell :
         {TagCell{&own, 0}, TagCell{&granted, 1}, TagCell{&conditions.application.ignored, 2},
          TagCell{&conditions.ongoing.required, 2}, TagCell{&conditions.removal.required, 2}}) {
        REQUIRE(cell.tags->tags.TryPushBack(unknown));
        CHECK(Only(scene, effect, Kind::UnknownTag, Part::Rule, cell.item));
        cell.tags->tags.Clear();
    }

    chance.value = NotANumber();
    CHECK(Only(scene, effect, Kind::NotFinite, Part::Rule, 3));
    chance.value = 0.5f;
    chance.row = scene.Text("NoSuchRow");
    CHECK(Only(scene, effect, Kind::MissingCurveTable, Part::Rule, 3));
}

TEST(AbilityEffectIssue_GameRuleReportsItsOwnProblems) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    TestEffectRule& rule = scene.AddRule<TestEffectRule>(effect);
    CHECK(scene.Issues(effect).IsEmpty());

    rule.amount.value = -1.0f;
    const Array<AbilityEffectIssue> rejected = scene.Issues(effect);
    REQUIRE(rejected.Size() == 1);
    CHECK(rejected[0].kind == Kind::RuleRejected && rejected[0].part == Part::Rule);
    CHECK(StringView(DescribeAbilityEffectIssue(rejected[0])) == "the amount must not be negative");
    rule.amount.value = NotANumber();
    CHECK(Only(scene, effect, Kind::NotFinite, Part::Rule));
    rule.amount.value = 1.0f;

    REQUIRE(rule.tags.tags.TryPushBack(tags::Tag{Guid{3, 4}}));
    CHECK(Only(scene, effect, Kind::UnknownTag, Part::Rule));
    rule.tags.tags.Clear();
    REQUIRE(rule.requirements.ignored.tags.TryPushBack(tags::Tag{Guid{3, 4}}));
    CHECK(Only(scene, effect, Kind::UnknownTag, Part::Rule));
    rule.requirements.ignored.tags.Clear();
    rule.attribute.set = ClassRef<AttributeSet>::Of<ability_test::TestVitalsSet>();
    rule.attribute.attribute = scene.Text("noSuchAttribute");
    CHECK(Only(scene, effect, Kind::UnknownAttribute, Part::Rule));
    rule.attribute.attribute = scene.Text("health");
    CHECK(scene.Issues(effect).IsEmpty());

    rule.makesNothing = true;
    CHECK(Only(scene, effect, Kind::NoRuntimeRule, Part::Rule));

    const ObjectHandle empty = scene.Effect();
    (void)scene.AddRule<TestEmptyEffectRule>(empty);
    CHECK(Only(scene, empty, Kind::NoRuntimeRule, Part::Rule));
}

TEST(AbilityEffectIssue_CustomConditionsAreChecked) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    (void)scene.AddRule<EffectChance>(effect);
    const ObjectHandle rule = scene.Sub<EffectCustomCondition>(effect);
    scene.Append<AbilityEffect>(effect, scene.Edit(effect).rules, rule);
    EffectCustomCondition& conditions = scene.Get<EffectCustomCondition>(rule);
    CHECK(scene.Issues(effect).IsEmpty());

    const ObjectHandle condition = scene.Sub<TestEffectCondition>(rule);
    scene.Append<EffectCustomCondition>(rule, conditions.conditions, condition);
    CHECK(scene.Issues(effect).IsEmpty());
    scene.Get<TestEffectCondition>(condition).makesNothing = true;
    CHECK(Only(scene, effect, Kind::NoRuntimeRule, Part::Rule, 1));
    scene.Get<TestEffectCondition>(condition).makesNothing = false;
    scene.Append<EffectCustomCondition>(rule, conditions.conditions, ObjectHandle{});
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Rule, 1));
}

TEST(AbilityEffectIssue_QueriesAreChecked) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    (void)scene.AddRule<EffectChance>(effect);
    EffectQuery& query = scene.AddQuery(scene.AddRule<EffectImmunity>(effect).queries);
    CHECK(Only(scene, effect, Kind::EmptyQuery, Part::Rule, 1));
    // 칸 하나면 된다.
    for (tags::TagRequirements* const field :
         {&query.owningTags, &query.assetTags, &query.sourceTags}) {
        scene.AddTag(field->required, "Team");
        CHECK(scene.Issues(effect).IsEmpty());
        REQUIRE(field->ignored.tags.TryPushBack(tags::Tag{Guid{3, 4}}));
        CHECK(Only(scene, effect, Kind::UnknownTag, Part::Rule, 1));
        field->required.tags.Clear();
        field->ignored.tags.Clear();
    }

    query.attribute = scene.Vital("health");
    CHECK(scene.Issues(effect).IsEmpty());
    // 묶음이나 이름만 적은 것은 빈 칸이 아니다.
    query.attribute.attribute = {};
    CHECK(Only(scene, effect, Kind::UnknownAttribute, Part::Rule, 1));
    query.attribute = scene.Vital("health");
    query.attribute.set = {};
    CHECK(Only(scene, effect, Kind::MissingAttribute, Part::Rule, 1));
    query.attribute = scene.Vital("noSuchAttribute");
    CHECK(Only(scene, effect, Kind::UnknownAttribute, Part::Rule, 1));
    query.attribute = {};
    query.effect.asset = asset_test::FixedId(7);
    CHECK(scene.Issues(effect).IsEmpty());
    REQUIRE(query.effect.objectPath.TryAssign("Inner"));
    CHECK(Only(scene, effect, Kind::NotMainAsset, Part::Rule, 1));
}

TEST(AbilityEffectIssue_ImmunityAndRemovingFitTheDuration) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    AbilityEffect& data = scene.Edit(effect);
    EffectImmunity& immunity = scene.AddRule<EffectImmunity>(effect);
    EffectRemoveOther& removes = scene.AddRule<EffectRemoveOther>(effect);
    // 빈 규칙은 아무 일도 하지 않으므로 잘못이 아니다.
    CHECK(scene.Issues(effect).IsEmpty());
    scene.AddTag(scene.AddQuery(immunity.queries).assetTags.required, "Team");
    CHECK(Only(scene, effect, Kind::InstantRule, Part::Rule, 0));
    immunity.queries.Clear();
    scene.AddTag(scene.AddQuery(removes.queries).assetTags.required, "Team");
    CHECK(scene.Issues(effect).IsEmpty());
    data.durationPolicy = EffectDurationPolicy::Infinite;
    CHECK(scene.Issues(effect).IsEmpty());
    data.period.value = 1.0f;
    CHECK(Only(scene, effect, Kind::PeriodicRemoveOther, Part::Rule, 1));
    removes.queries.Clear();
    CHECK(scene.Issues(effect).IsEmpty());
}

TEST(AbilityEffectIssue_LinksAreChecked) {
    EffectScene scene;
    const ObjectHandle effect = Lasting(scene);
    const ObjectHandle lasting = Lasting(scene);
    const ObjectHandle instant = scene.Effect();
    EffectAdditional& rule = scene.AddRule<EffectAdditional>(effect);
    EffectLink& link = scene.AddLink(rule, lasting);
    const auto linkTo = [&](ObjectHandle target) noexcept {
        scene.Link<EffectLink>(link.Handle(), link.effect, target);
    };
    link.endWithOwner = true;
    CHECK(scene.Issues(effect).IsEmpty());
    linkTo(instant);
    CHECK(Only(scene, effect, Kind::InstantLink, Part::Rule));
    link.endWithOwner = false;
    CHECK(scene.Issues(effect).IsEmpty());
    linkTo({});
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Rule));
    // 하위 효과는 이어서 걸 수 없다. 대표 에셋이어야 한다.
    linkTo(scene.Sub<AbilityEffect>(effect));
    CHECK(Only(scene, effect, Kind::NotMainAsset, Part::Rule));

    // 자기 자신은 끝없이 돈다. 원본의 태그로도 끊지 못한다.
    linkTo(effect);
    CHECK(Only(scene, effect, Kind::LinkIntoItself, Part::Rule));
    scene.AddTag(link.requiredSourceTags, "Team");
    CHECK(Only(scene, effect, Kind::LinkIntoItself, Part::Rule));
    linkTo(lasting);
    CHECK(scene.Issues(effect).IsEmpty());
    REQUIRE(link.requiredSourceTags.tags.TryPushBack(tags::Tag{Guid{3, 4}}));
    CHECK(Only(scene, effect, Kind::UnknownTag, Part::Rule));
    link.requiredSourceTags.tags.Clear();

    // 즉시 효과는 떨어질 때가 없다. 함께 떨어지지도 못한다.
    scene.Edit(effect).durationPolicy = EffectDurationPolicy::Instant;
    CHECK(scene.Issues(effect).IsEmpty());
    link.endWithOwner = true;
    CHECK(Only(scene, effect, Kind::InstantLink, Part::Rule));
    link.endWithOwner = false;
    for (ObjectRefArray<AbilityEffect> EffectAdditional::* const field :
         {&EffectAdditional::onCompleteAlways, &EffectAdditional::onExpired,
          &EffectAdditional::onRemovedEarly}) {
        const ObjectHandle asset = Lasting(scene);
        EffectAdditional& completes = scene.AddRule<EffectAdditional>(asset);
        scene.Append<EffectAdditional>(completes.Handle(), completes.*field, instant);
        CHECK(scene.Issues(asset).IsEmpty());
        scene.Edit(asset).durationPolicy = EffectDurationPolicy::Instant;
        CHECK(Only(scene, asset, Kind::InstantRule, Part::Rule));
        scene.Edit(asset).durationPolicy = EffectDurationPolicy::Infinite;
        scene.Append<EffectAdditional>(completes.Handle(), completes.*field, ObjectHandle{});
        CHECK(Only(scene, asset, Kind::Unreadable, Part::Rule));
    }

    scene.Append<EffectAdditional>(rule.Handle(), rule.onApplied, ObjectHandle{});
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Rule));
}

TEST(AbilityEffectIssue_CalculatedMagnitude) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle made = ability_test::Calculated(scene, effect, nullptr, "mana");
    (void)scene.Modifier(effect, "health", AttributeOp::Add, made);
    CHECK(scene.Issues(effect).IsEmpty());
    CalculatedMagnitude& magnitude = scene.Get<CalculatedMagnitude>(made);
    const ObjectHandle calculation = magnitude.calculation.Handle();
    TestMagnitudeCalculation& code = scene.Get<TestMagnitudeCalculation>(calculation);
    code.makesNothing = true;
    CHECK(Only(scene, effect, Kind::NoRuntimeRule, Part::Modifier));
    code.makesNothing = false;
    code.attribute.attribute = scene.Text("noSuchAttribute");
    CHECK(Only(scene, effect, Kind::UnknownAttribute, Part::Modifier));
    code.attribute = scene.Vital("mana");

    scene.Link<CalculatedMagnitude>(made, magnitude.calculation, {});
    CHECK(Only(scene, effect, Kind::MissingCalculation, Part::Modifier));
    scene.Link<CalculatedMagnitude>(made, magnitude.calculation, calculation);
    for (LeveledValue CalculatedMagnitude::* const field :
         {&CalculatedMagnitude::coefficient, &CalculatedMagnitude::preAdd,
          &CalculatedMagnitude::postAdd}) {
        (magnitude.*field).value = NotANumber();
        CHECK(Only(scene, effect, Kind::NotFinite, Part::Modifier));
        (magnitude.*field).value = 1.0f;
    }

    magnitude.finalCurve.row = scene.Text("Final");
    CHECK(Only(scene, effect, Kind::MissingCurveTable, Part::Modifier));
}

TEST(AbilityEffectIssue_Executions) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle empty = ability_test::AddEntry(scene, effect);
    CHECK(Only(scene, effect, Kind::EmptyExecution, Part::Execution));
    (void)ability_test::AddEntryLink(scene, empty, scene.Effect());
    CHECK(scene.Issues(effect).IsEmpty());

    const ObjectHandle entry = ability_test::AddExecution(scene, effect, nullptr, "mana", "health");
    CHECK(scene.Issues(effect).IsEmpty());
    TestEffectExecution& code =
        scene.Get<TestEffectExecution>(scene.Get<EffectExecutionEntry>(entry).execution.Handle());
    code.makesNothing = true;
    CHECK(Only(scene, effect, Kind::NoRuntimeRule, Part::Execution, 1));
    code.makesNothing = false;
    code.target.attribute = scene.Text("noSuchAttribute");
    CHECK(Only(scene, effect, Kind::UnknownAttribute, Part::Execution, 1));
    code.target = scene.Vital("health");

    // 붙어 있기만 하는 효과는 실행하지 않는다.
    AbilityEffect& data = scene.Edit(effect);
    data.durationPolicy = EffectDurationPolicy::Infinite;
    CHECK(Only(scene, effect, Kind::ExecutionNeverRuns, Part::Execution));
    data.period.value = 1.0f;
    CHECK(scene.Issues(effect).IsEmpty());
    scene.Append<AbilityEffect>(effect, data.executions, ObjectHandle{});
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Execution, 2));
}

// 계산이 잡는 수치만, 그 주인 쪽에서만 고칠 수 있다.
TEST(AbilityEffectIssue_CaptureModifiers) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle entry = ability_test::AddExecution(scene, effect, nullptr, "mana", "health");
    EffectCaptureModifier& change =
        ability_test::AddCaptureModifier(scene, entry, "mana", AttributeCaptureSide::Source,
                                         AttributeOp::Add, scene.Leveled(entry, 1.0f));
    CHECK(scene.Issues(effect).IsEmpty());
    change.side = AttributeCaptureSide::Target;
    CHECK(Only(scene, effect, Kind::UncapturedAttribute, Part::Execution));
    change.attribute = scene.Vital("health");
    CHECK(scene.Issues(effect).IsEmpty());
    change.attribute = AttributeRef{};
    CHECK(Only(scene, effect, Kind::MissingAttribute, Part::Execution));
    change.attribute = scene.Vital("health");
    change.channel = 10;
    CHECK(Only(scene, effect, Kind::InvalidChannel, Part::Execution));
    change.channel = 9;
    CHECK(scene.Issues(effect).IsEmpty());

    // 계산이 없으면 잡는 수치도 없다.
    const ObjectHandle plain = scene.Effect();
    const ObjectHandle linkOnly = ability_test::AddEntry(scene, plain);
    (void)ability_test::AddEntryLink(scene, linkOnly, scene.Effect());
    (void)ability_test::AddCaptureModifier(scene, linkOnly, "mana", AttributeCaptureSide::Source,
                                           AttributeOp::Add, scene.Leveled(linkOnly, 1.0f));
    CHECK(Only(scene, plain, Kind::UncapturedAttribute, Part::Execution));

    (void)ability_test::AddCaptureModifier(scene, entry, "mana", AttributeCaptureSide::Source,
                                           AttributeOp::Add, {});
    CHECK(Only(scene, effect, Kind::MissingMagnitude, Part::Execution));
}

TEST(AbilityEffectIssue_ExecutionLinks) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle entry = ability_test::AddEntry(scene, effect);
    EffectLink& link = ability_test::AddEntryLink(scene, entry, effect);
    CHECK(Only(scene, effect, Kind::LinkIntoItself, Part::Execution));
    // 걸리는 순간에도 실행하는 주기 효과는 새로 붙거나 주기를 다시 세면서 끝없이 이어진다.
    AbilityEffect& data = scene.Edit(effect);
    data.durationPolicy = EffectDurationPolicy::Infinite;
    data.period.value = 1.0f;
    CHECK(Only(scene, effect, Kind::LinkIntoItself, Part::Execution));
    data.stacking = EffectStacking::ByTarget;
    data.stackPeriod = EffectStackPeriod::Restart;
    CHECK(Only(scene, effect, Kind::LinkIntoItself, Part::Execution));
    data.executeOnApply = false;
    CHECK(scene.Issues(effect).IsEmpty());
    data.executeOnApply = true;
    data.stackPeriod = EffectStackPeriod::Keep;
    CHECK(scene.Issues(effect).IsEmpty());

    // 계산이 고르는 것은 계산이 끝낸다.
    const ObjectHandle chosen = scene.Effect();
    (void)ability_test::AddEntryLink(
        scene, ability_test::AddExecution(scene, chosen, nullptr, "mana"), chosen);
    CHECK(scene.Issues(chosen).IsEmpty());

    link.endWithOwner = true;
    CHECK(scene.Issues(effect).IsEmpty());
    scene.Link<EffectLink>(link.Handle(), link.effect, scene.Effect());
    CHECK(Only(scene, effect, Kind::InstantLink, Part::Execution));
    scene.Link<EffectLink>(link.Handle(), link.effect, {});
    CHECK(Only(scene, effect, Kind::Unreadable, Part::Execution));
}

TEST(AbilityEffectIssue_EveryProblemHasText) {
    const StringView unknownKind = "unknown problem";
    for (uint32 kind = 0; kind <= static_cast<uint32>(Kind::InvalidCueLevels); ++kind) {
        CHECK(StringView(DescribeAbilityEffectIssue(static_cast<Kind>(kind))) != unknownKind);
    }

    const StringView unknownPart = "unknown part";
    for (uint32 part = 0; part <= static_cast<uint32>(Part::Cue); ++part) {
        CHECK(StringView(AbilityEffectPartName(static_cast<Part>(part))) != unknownPart);
    }
}

} // namespace ability_effect_issue_tests_file
} // namespace
} // namespace rocks::test
