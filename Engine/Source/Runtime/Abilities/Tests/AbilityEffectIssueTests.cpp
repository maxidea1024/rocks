#include "AbilityEffectTestSupport.h"

#include <Abilities/AbilityEffectIssue.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>
#include <Platform/PlatformMath.h>

// 효과 에셋의 검사 규칙이다(Docs/Design/Abilities 3.6절). 규칙마다 맞는 값과 틀린 값을 본다.
namespace rocks::test {
namespace {
namespace ability_effect_issue_tests_file {

using ability_test::EffectScene;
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
