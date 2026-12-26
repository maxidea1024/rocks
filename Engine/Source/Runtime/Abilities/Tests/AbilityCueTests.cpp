#include "AbilityActiveTestSupport.h"
#include "AbilityCalculationTestSupport.h"
#include "AbilityPreloadTestSupport.h"

#include <Abilities/AbilityCueNotice.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/EffectExecutionOutput.h>
#include <Abilities/IAbilityCueSink.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>

// 효과와 코드가 보내는 연출 신호다(Docs/Design/Abilities 8.2·8.3절).
namespace rocks::test {

namespace ability_cue_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::ActiveScene;
using ability_test::PreloadScene;
using ability_test::TestExecutionProbe;
using ability_test::TestVitalsSet;
using Cue = AbilityCueEvent;

constexpr StringView BurnTag = "State.Rooted";
constexpr StringView GlowTag = "Team";

// 받은 신호의 기록이다.
class CueRecorder final : public IAbilityCueSink {
public:
    static constexpr usize Capacity = 32;

    struct Seen {
        Cue event = Cue::Executed;
        tags::TagId tag{};
        ObjectHandle component{};
        ObjectHandle target{};
        AbilityCueParameters parameters{};
        bool fromEffect = false;
    };

    void HandleCue(World&, const AbilityCueNotice& notice) noexcept override {
        CHECK((notice.context != nullptr) == (notice.sourceTags != nullptr));
        CHECK((notice.context != nullptr) == (notice.targetTags != nullptr));
        if (count < Capacity) {
            seen[count++] = Seen{notice.event,  notice.tag,        notice.component,
                                 notice.target, notice.parameters, notice.context != nullptr};
        }
    }

    void PreloadCues(const tags::TagIdSet& tags) noexcept override {
        ++preloads;
        preloaded = tags.Count();
        for (const tags::TagId tag : tags.Tags()) {
            lastPreloaded = tag;
        }
    }

    // 지난 확인 뒤 받은 것이 정확히 events인지다. 본 것은 비운다. seen은 남는다.
    bool Took(std::initializer_list<Cue> events) noexcept {
        bool matched = count == events.size();
        usize index = 0;
        for (const Cue event : events) {
            matched = matched && seen[index].event == event;
            ++index;
        }

        count = 0;
        return matched;
    }

    Seen seen[Capacity]{};
    usize count = 0;
    // 미리 읽으라고 한 수와, 마지막에 받은 태그의 수와 그 가운데 끝의 것이다.
    uint32 preloads = 0;
    usize preloaded = 0;
    tags::TagId lastPreloaded{};
};

// 신호를 기록하는 장면이다.
struct CueScene : ActiveScene {
    CueScene() noexcept {
        CHECK(Subsystem().SetCueSink(cues));
    }

    ~CueScene() {
        Subsystem().ClearCueSink(cues);
    }

    AbilityWorldSubsystem& Subsystem() noexcept {
        return *world.world->GetSubsystem<AbilityWorldSubsystem>();
    }

    // data에 신호 하나를 더한다. attribute가 비었으면 크기를 보내지 않는다.
    EffectCue& AddCue(ObjectHandle data, StringView tag, StringView attribute = {}) noexcept {
        const ObjectHandle cue = assets.Sub<EffectCue>(data);
        EffectCue& signal = assets.Get<EffectCue>(cue);
        assets.AddTag(signal.tags, tag);
        if (!attribute.IsEmpty()) {
            signal.magnitude = assets.Vital(attribute);
        }

        assets.Append<AbilityEffect>(data, assets.Edit(data).cues, cue);
        return signal;
    }

    uint32 Tagged(StringView tag) noexcept {
        return Target().TagCount(world.Tag(tag));
    }

    CueRecorder cues;
};

} // namespace

TEST(AbilityCue_AttachedEffectShowsUntilItEnds) {
    CueScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 10.0f);
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 5.0f);
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, 7.0f);
    (void)scene.MakeInfinite(scene.effect);
    EffectCue& signal = scene.AddCue(scene.effect, BurnTag, "maxHealth");
    signal.minLevel = 1.0f;
    signal.maxLevel = 5.0f;
    const auto applied = scene.Apply(2.0f);
    CHECK(scene.cues.Took({Cue::Started, Cue::Active}));
    const CueRecorder::Seen& seen = scene.cues.seen[0];
    CHECK(seen.tag == scene.world.Tag(BurnTag) && seen.component == scene.target);
    CHECK(seen.target == scene.Target().GetOwner() && seen.fromEffect);
    CHECK(seen.parameters.normalizedMagnitude == 0.25f && seen.parameters.level == 2.0f);
    CHECK(seen.parameters.rawMagnitude == 15.0f);
    CHECK(seen.parameters.instigator == scene.Source().GetOwner());
    CHECK(!seen.parameters.location.HasValue());
    // 보이는 동안 태그를 갖는다. 코드가 뺄 수 없다.
    CHECK(scene.Tagged(BurnTag) == 1);
    AbilityLogs logs;
    REQUIRE(scene.Target().RemoveLooseTag(scene.world.Tag(BurnTag)));
    CHECK(scene.Tagged(BurnTag) == 1 && logs.Took(0, 1));

    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.cues.Took({Cue::Removed}));
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == 15.0f && scene.Tagged(BurnTag) == 0);
}

// 붙어 있는 동안 바뀌는 태그 조건은 크기에 넣지 않는다.
TEST(AbilityCue_MagnitudeIgnoresTagConditions) {
    CueScene scene;
    scene.assets.AddTag(
        scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 10.0f).targetTags.required,
        GlowTag);
    (void)scene.MakeInfinite(scene.effect);
    (void)scene.AddCue(scene.effect, BurnTag, "maxHealth");
    (void)scene.Apply();
    REQUIRE(scene.cues.Took({Cue::Started, Cue::Active}));
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == 10.0f && scene.MaxHealth() == 100.0f);
}

// 신호는 게임 코드의 알림보다 먼저 간다. 알림이 효과를 지우거나 또 쌓아도 차례가 뒤집히지 않는다.
TEST(AbilityCue_ComesBeforeTheWatchers) {
    CueScene scene;
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    (void)scene.AddCue(scene.effect, BurnTag);
    bool stack = true;
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept {
            if (stack) {
                stack = false;
                CHECK(scene.cues.count == 2);
                (void)scene.Apply();
            }
        });
    REQUIRE(function);
    auto watch = scene.Target().WatchTag(scene.world.Tag(BurnTag), TagWatchKind::Presence,
                                         Move(function.Value()));
    REQUIRE(watch);
    (void)scene.Apply();
    CHECK(!stack && scene.cues.Took({Cue::Started, Cue::Active, Cue::Started, Cue::Active}));

    // 또 쌓은 것을 알리면 지운다.
    const AbilityWatchHandle removing =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::StacksChanged) {
                CHECK(scene.cues.count == 2);
                (void)scene.Target().RemoveEffect(event.effect);
            } else if (event.kind == AbilityEffectEventKind::Removed) {
                CHECK(scene.cues.count == 3);
            }
        });
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Started, Cue::Active, Cue::Removed}));
    CHECK(scene.Count() == 0 && scene.Tagged(BurnTag) == 0);
}

// 태그 사전이 없는 World는 신호를 모른다. 즉시 효과는 신호 없이 적용한다.
TEST(AbilityCue_WorldWithoutTagsShowsNothing) {
    CueScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    (void)scene.AddCue(scene.effect, BurnTag, "health");
    const AbilityEffectSpec instant = scene.Spec();
    const ObjectHandle lasting = scene.assets.Effect();
    (void)scene.MakeInfinite(lasting);
    (void)scene.AddCue(lasting, BurnTag);
    const AbilityEffectSpec attached = scene.SpecOf(lasting, scene.source);

    AbilityScene tagless(WorldKind::Game, false);
    const ObjectHandle plain = tagless.MakeWith<TestVitalsSet>();
    CHECK(tagless.Abilities(plain).ApplyEffect(instant).IsOk());
    CHECK(tagless.Current(plain, scene.keys.health) == 90.0f);
    CueRecorder cues;
    AbilityWorldSubsystem& subsystem = *tagless.world->GetSubsystem<AbilityWorldSubsystem>();
    REQUIRE(subsystem.SetCueSink(cues));
    CHECK(tagless.Abilities(plain).ApplyEffect(instant).IsOk());
    CHECK(tagless.Abilities(plain).ApplyEffect(attached).Error() == ErrorCode::Unsupported);
    CHECK(cues.Took({}));
    subsystem.ClearCueSink(cues);
}

TEST(AbilityCue_SharedCueEndsWithTheLast) {
    CueScene scene;
    (void)scene.MakeInfinite(scene.effect);
    (void)scene.AddCue(scene.effect, BurnTag);
    const ObjectHandle other = scene.assets.Effect();
    (void)scene.MakeInfinite(other);
    (void)scene.AddCue(other, BurnTag);
    (void)scene.AddCue(other, GlowTag);
    const auto first = scene.Apply();
    const auto second = scene.Apply(scene.SpecOf(other, scene.source));
    CHECK(scene.cues.Took(
        {Cue::Started, Cue::Active, Cue::Started, Cue::Active, Cue::Started, Cue::Active}));
    CHECK(scene.Tagged(BurnTag) == 2 && scene.Tagged(GlowTag) == 1);
    REQUIRE(scene.Target().RemoveEffect(first.effect));
    CHECK(scene.cues.Took({}));
    REQUIRE(scene.Target().RemoveEffect(second.effect));
    CHECK(scene.cues.Took({Cue::Removed, Cue::Removed}));
    CHECK(scene.cues.seen[0].tag == scene.world.Tag(BurnTag));
    CHECK(scene.cues.seen[1].tag == scene.world.Tag(GlowTag));
    // 다시 걸면 다시 보인다.
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Started, Cue::Active}));
}

TEST(AbilityCue_StackingShowsAgainUnlessSuppressed) {
    CueScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 10.0f);
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    (void)scene.AddCue(scene.effect, BurnTag, "maxHealth");
    const auto applied = scene.Apply();
    CHECK(scene.cues.Took({Cue::Started, Cue::Active}));
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Started, Cue::Active}));
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == 20.0f && scene.Tagged(BurnTag) == 1);
    data.suppressStackCues = true;
    (void)scene.Apply();
    CHECK(scene.cues.Took({}));
    // 일부만 빼면 계속 보인다.
    REQUIRE(scene.Target().RemoveEffect(applied.effect, 1));
    CHECK(scene.cues.Took({}));
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.cues.Took({Cue::Removed}));
    // 새로 붙는 것은 언제나 보인다.
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Started, Cue::Active}));
}

// 에셋의 신호를 고친 뒤 쌓으면 앞의 신호는 끝나고 새 신호는 막지 않는다.
TEST(AbilityCue_ChangedAssetSwapsTheCue) {
    CueScene scene;
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    data.suppressStackCues = true;
    EffectCue& signal = scene.AddCue(scene.effect, BurnTag);
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Started, Cue::Active}));
    signal.tags.tags.Clear();
    scene.assets.AddTag(signal.tags, GlowTag);
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Removed, Cue::Started, Cue::Active}));
    CHECK(scene.cues.seen[0].tag == scene.world.Tag(BurnTag));
    CHECK(scene.cues.seen[1].tag == scene.world.Tag(GlowTag));
    CHECK(scene.Tagged(BurnTag) == 0 && scene.Tagged(GlowTag) == 1);
}

TEST(AbilityCue_InhibitionHidesTheCue) {
    CueScene scene;
    (void)scene.MakeInfinite(scene.effect);
    (void)scene.AddCue(scene.effect, BurnTag);
    const auto applied = scene.Apply();
    (void)scene.cues.Took({});
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    CHECK(scene.cues.Took({Cue::Removed}) && scene.Tagged(BurnTag) == 0);
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, false));
    CHECK(scene.cues.Took({Cue::Started, Cue::Active}) && scene.Tagged(BurnTag) == 1);
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    (void)scene.cues.Took({});
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.cues.Took({}));
}

TEST(AbilityCue_InstantEffectShowsWhatItDid) {
    CueScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -30.0f);
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, -5.0f);
    (void)scene.AddCue(scene.effect, BurnTag, "health");
    TestVitalsSet& vitals = scene.world.Attached<TestVitalsSet>(scene.target);
    // 앞의 변경은 반으로 줄이고 둘째는 막는다.
    vitals.allowHook = [](TestVitalsSet&, AttributeExecution& execution) {
        if (execution.magnitude == -10.0f) {
            return false;
        }

        execution.magnitude *= 0.5f;
        return true;
    };
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Executed}));
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == -15.0f && scene.cues.seen[0].fromEffect);
    CHECK(scene.Health() == 85.0f && scene.Tagged(BurnTag) == 0);
}

// cueNeedsModifier면 바꾼 것이 있어야 보인다. 바꿀 것이 없는 효과는 늘 보인다.
TEST(AbilityCue_NeedsAChangeWhenAsked) {
    CueScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -30.0f);
    (void)scene.AddCue(scene.effect, BurnTag, "health");
    TestVitalsSet& vitals = scene.world.Attached<TestVitalsSet>(scene.target);
    vitals.allowHook = [](TestVitalsSet&, AttributeExecution&) { return false; };
    (void)scene.Apply();
    CHECK(scene.cues.Took({}));
    scene.assets.Edit(scene.effect).cueNeedsModifier = false;
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Executed}));
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == 0.0f);

    const ObjectHandle plain = scene.assets.Effect();
    (void)scene.AddCue(plain, GlowTag);
    (void)scene.Apply(scene.SpecOf(plain, scene.source));
    CHECK(scene.cues.Took({Cue::Executed}));
    CHECK(scene.cues.seen[0].parameters.normalizedMagnitude == 1.0f);
}

// 직접 짠 계산이 한 변경도 더한다. 계산이 연출을 맡겠다고 하면 보내지 않는다.
TEST(AbilityCue_ExecutionAddsItsChanges) {
    TestExecutionProbe probe;
    CueScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    (void)scene.AddCue(scene.effect, BurnTag, "health");
    (void)scene.AddCue(scene.effect, GlowTag, "mana");
    (void)ability_test::AddExecution(scene.assets, scene.effect, &probe);
    bool handles = false;
    ability_test::Execute(
        probe, [&](const EffectExecutionContext&, EffectExecutionOutput& output) noexcept {
            output.Add(scene.keys.health, AttributeOp::Add, -5.0f);
            output.Add(scene.keys.health, AttributeOp::Add, -7.0f);
            output.Add(scene.keys.mana, AttributeOp::Add, 3.0f);
            if (handles) {
                output.HandleCues();
            }

            return Result<void>::Success();
        });
    (void)scene.Apply();
    REQUIRE(scene.cues.Took({Cue::Executed, Cue::Executed}));
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == -22.0f);
    CHECK(scene.cues.seen[1].parameters.rawMagnitude == 3.0f);
    handles = true;
    (void)scene.Apply();
    CHECK(scene.cues.Took({}) && scene.Health() == 56.0f);
}

// 계산만 있는 효과도 바꾼 것이 있어야 보인다. 계산이 낸 것이 없으면 바꾼 것이 없다.
TEST(AbilityCue_IdleExecutionShowsNothingWhenAsked) {
    TestExecutionProbe probe;
    CueScene scene;
    (void)scene.AddCue(scene.effect, BurnTag);
    (void)ability_test::AddExecution(scene.assets, scene.effect, &probe);
    (void)scene.Apply();
    CHECK(scene.cues.Took({}) && probe.calls == 1);
    scene.assets.Edit(scene.effect).cueNeedsModifier = false;
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Executed}));
}

// 효과를 잇기만 하는 항목은 바꿀 수치가 없다. 그래서 늘 보낸다.
TEST(AbilityCue_LinkOnlyExecutionAlwaysShows) {
    CueScene scene;
    (void)scene.AddCue(scene.effect, BurnTag);
    (void)ability_test::AddEntryLink(
        scene.assets, ability_test::AddEntry(scene.assets, scene.effect), scene.assets.Effect());
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Executed}));
}

TEST(AbilityCue_PeriodicEffectShowsEveryExecution) {
    CueScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    AbilityEffect& data = scene.MakeTimed(scene.effect, 2.0f);
    data.period.value = 1.0f;
    (void)scene.AddCue(scene.effect, BurnTag, "health");
    (void)scene.Apply();
    CHECK(scene.cues.Took({Cue::Started, Cue::Active, Cue::Executed}));
    // 주기 효과의 변경은 실행할 때만 한다.
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == 0.0f);
    CHECK(scene.cues.seen[2].parameters.rawMagnitude == -10.0f);
    scene.Advance(1.0);
    CHECK(scene.cues.Took({Cue::Executed}));
    scene.Advance(1.0);
    CHECK(scene.cues.Took({Cue::Executed, Cue::Removed}));
}

TEST(AbilityCue_CarriesTheHit) {
    CueScene scene;
    (void)scene.AddCue(scene.effect, BurnTag);
    AbilityEffectSpec spec = scene.Spec();
    spec.Context().origin = Vec3d(1.0, 2.0, 3.0);
    (void)scene.Apply(spec);
    REQUIRE(scene.cues.Took({Cue::Executed}));
    CHECK(scene.cues.seen[0].parameters.location.Value() == Vec3d(1.0, 2.0, 3.0));
    CHECK(!scene.cues.seen[0].parameters.normal.HasValue());

    // 맞은 자리가 있으면 그쪽이다.
    HitResult hit;
    hit.impactPoint = Vec3d(4.0, 5.0, 6.0);
    hit.impactNormal = Vec3d(0.0, 0.0, 1.0);
    hit.physicalMaterial = asset_test::FixedId(7);
    hit.surfaceType = 5;
    spec.Context().hit = hit;
    spec.Context().causer = scene.world.Spawn();
    (void)scene.Apply(spec);
    REQUIRE(scene.cues.Took({Cue::Executed}));
    const AbilityCueParameters& parameters = scene.cues.seen[0].parameters;
    CHECK(parameters.location.Value() == Vec3d(4.0, 5.0, 6.0));
    CHECK(parameters.normal.Value() == Vec3d(0.0, 0.0, 1.0));
    CHECK(parameters.physicalMaterial == asset_test::FixedId(7) && parameters.surfaceType == 5);
    CHECK(parameters.causer == spec.Context().causer);
}

TEST(AbilityCue_CodeSendsCues) {
    CueScene scene;
    AbilitySystemComponent& abilities = scene.Target();
    const tags::TagId burn = scene.world.Tag(BurnTag);
    AbilityCueParameters parameters = abilities.MakeCueParameters();
    CHECK(parameters.instigator == abilities.GetOwner() &&
          parameters.causer == abilities.GetOwner());
    parameters.rawMagnitude = 3.0f;
    REQUIRE(abilities.ExecuteCue(burn, parameters));
    CHECK(scene.cues.Took({Cue::Executed}) && !scene.cues.seen[0].fromEffect);
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == 3.0f && scene.Tagged(BurnTag) == 0);

    const auto first = abilities.AddCue(burn, parameters);
    const auto second = abilities.AddCue(burn);
    REQUIRE(first && second);
    CHECK(!(first.Value() == second.Value()) && first.Value().Component() == scene.target);
    CHECK(scene.cues.Took({Cue::Started, Cue::Active, Cue::Started, Cue::Active}));
    // 효과와 코드가 함께 센다.
    (void)scene.MakeInfinite(scene.effect);
    (void)scene.AddCue(scene.effect, BurnTag);
    const auto applied = scene.Apply();
    (void)scene.cues.Took({});
    CHECK(scene.Tagged(BurnTag) == 3);
    REQUIRE(abilities.RemoveCue(second.Value()));
    CHECK(abilities.RemoveCue(second.Value()).Error() == ErrorCode::NotFound);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.cues.Took({}));
    CHECK(scene.Source().RemoveCue(first.Value()).Error() == ErrorCode::NotFound);
    REQUIRE(abilities.RemoveCue(first.Value()));
    CHECK(scene.cues.Took({Cue::Removed}));
    CHECK(scene.cues.seen[0].parameters.rawMagnitude == 3.0f && scene.Tagged(BurnTag) == 0);
}

TEST(AbilityCue_RefusesWrongTagsAndWorlds) {
    CueScene scene;
    CHECK(scene.Target().ExecuteCue({}).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Target().AddCue({}).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Target().RemoveCue({}).Error() == ErrorCode::NotFound);
    const tags::TagId burn = scene.world.Tag(BurnTag);
    AbilityScene editing(WorldKind::Editor);
    CHECK(editing.Abilities(editing.Make()).ExecuteCue(burn).Error() == ErrorCode::NotReady);
    AbilityScene tagless(WorldKind::Game, false);
    CHECK(tagless.Abilities(tagless.Make()).AddCue(burn).Error() == ErrorCode::Unsupported);

    // 태그의 수가 넘치면 켜지 않는다.
    REQUIRE(scene.Target().AddLooseTag(burn, NumericLimits<uint32>::Max()));
    CHECK(scene.Target().AddCue(burn).Error() == ErrorCode::Overflow);
    (void)scene.MakeInfinite(scene.effect);
    (void)scene.AddCue(scene.effect, GlowTag);
    (void)scene.AddCue(scene.effect, BurnTag);
    CHECK(scene.Target().ApplyEffect(scene.Spec()).Error() == ErrorCode::Overflow);
    CHECK(scene.cues.Took({}) && scene.Tagged(GlowTag) == 0 && scene.Count() == 0);
}

TEST(AbilityCue_LeavingComponentEndsEveryCue) {
    CueScene scene;
    (void)scene.MakeInfinite(scene.effect);
    (void)scene.AddCue(scene.effect, BurnTag);
    (void)scene.Apply();
    REQUIRE(scene.Target().AddCue(scene.world.Tag(GlowTag)));
    (void)scene.cues.Took({});
    const ObjectHandle target = scene.target;
    // 이때도 신호가 알림보다 먼저다.
    usize before = 0;
    const AbilityWatchHandle watch =
        scene.Watch(target, [&](const AbilityEffectEvent&) noexcept { before = scene.cues.count; });
    REQUIRE(scene.world.world->DestroyActor(scene.Target().GetOwner()));
    REQUIRE(scene.world.Frame());
    CHECK(scene.cues.Took({Cue::Removed, Cue::Removed}));
    CHECK(scene.cues.seen[0].component == target && scene.cues.seen[1].component == target);
    CHECK(before == 2 && !scene.cues.seen[0].fromEffect);
    CHECK(scene.cues.seen[0].parameters.instigator.IsNull());
}

TEST(AbilityCue_OneSinkForAWorld) {
    CueScene scene;
    AbilityLogs logs;
    CueRecorder other;
    AbilityWorldSubsystem& subsystem = scene.Subsystem();
    CHECK(subsystem.SetCueSink(scene.cues).IsOk());
    CHECK(subsystem.SetCueSink(other).Error() == ErrorCode::AlreadyExists);
    subsystem.ClearCueSink(other);
    const tags::TagId burn = scene.world.Tag(BurnTag);
    REQUIRE(scene.Target().ExecuteCue(burn));
    CHECK(scene.cues.Took({Cue::Executed}));
    subsystem.ClearCueSink(scene.cues);
    // 받는 곳이 없어도 세는 일은 그대로다.
    const auto added = scene.Target().AddCue(burn);
    REQUIRE(added);
    CHECK(scene.cues.Took({}) && scene.Tagged(BurnTag) == 1 && logs.Took(0));
    REQUIRE(subsystem.SetCueSink(other));
    REQUIRE(scene.Target().RemoveCue(added.Value()));
    CHECK(other.Took({Cue::Removed}));
    subsystem.ClearCueSink(other);
}

// 효과를 읽으면 그것이 보낼 신호를 받는 곳에 알린다.
TEST(AbilityCue_TellsWhatToReadAhead) {
    PreloadScene scene;
    const ObjectHandle burn = scene.assets.Effect();
    const ObjectHandle signal = scene.assets.Sub<EffectCue>(burn);
    scene.assets.AddTag(scene.assets.Get<EffectCue>(signal).tags, BurnTag);
    scene.assets.Append<AbilityEffect>(burn, scene.assets.Edit(burn).cues, signal);
    (void)scene.assets.Effect();
    scene.Publish();
    CueRecorder cues;
    AbilityWorldSubsystem& subsystem = scene.Subsystem();
    REQUIRE(subsystem.SetCueSink(cues));
    CHECK(cues.preloads == 0);
    const auto quiet = subsystem.Preload(scene.Ref(PreloadScene::Id(2)));
    auto lease = subsystem.Preload(scene.Ref(PreloadScene::Id(1)));
    REQUIRE(quiet && lease && cues.preloads == 0);
    // 기다리던 함수보다 먼저 알린다.
    uint32 toldBefore = 0;
    auto finished = AbilityTemplateLease::Finished::TryCreate(
        scene.world.system, [&](ErrorCode) noexcept { toldBefore = cues.preloads; });
    REQUIRE(finished && lease.Value().OnFinished(Move(finished.Value())));
    scene.Settle();
    CHECK(cues.preloads == 1 && cues.preloaded == 1 && toldBefore == 1);
    CHECK(cues.lastPreloaded == scene.world.Tag(BurnTag));
    // 살아 있는 사본은 다시 만들지 않는다.
    const auto shared = subsystem.Preload(scene.Ref(PreloadScene::Id(1)));
    REQUIRE(shared && subsystem.SetCueSink(cues));
    CHECK(shared.Value().IsReady() && cues.preloads == 1);

    // 늦게 온 곳에는 이미 읽은 것을 알린다.
    subsystem.ClearCueSink(cues);
    CueRecorder late;
    REQUIRE(subsystem.SetCueSink(late));
    CHECK(late.preloads == 1 && late.lastPreloaded == scene.world.Tag(BurnTag));
    subsystem.ClearCueSink(late);
}

TEST(AbilityCue_AllocationFailureShowsNothing) {
    CueScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 10.0f);
    scene.MakeInfinite(scene.effect).stacking = EffectStacking::ByTarget;
    (void)scene.AddCue(scene.effect, BurnTag);
    const AbilityEffectSpec spec = scene.Spec();
    for (usize attempt = 1;; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        scene.world.memory.DisableFailure();
        if (applied) {
            break;
        }

        CHECK(applied.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.cues.Took({}) && scene.Tagged(BurnTag) == 0);
    }

    CHECK(scene.cues.Took({Cue::Started, Cue::Active}) && scene.Tagged(BurnTag) == 1);
    // 쌓다가 실패하면 앞의 신호가 그대로다.
    for (usize attempt = 1;; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        scene.world.memory.DisableFailure();
        if (applied) {
            break;
        }

        CHECK(applied.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.cues.Took({}) && scene.Tagged(BurnTag) == 1);
    }

    CHECK(scene.cues.Took({Cue::Started, Cue::Active}) && scene.Tagged(BurnTag) == 1);
    for (usize attempt = 1;; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto added = scene.Target().AddCue(scene.world.Tag(GlowTag));
        scene.world.memory.DisableFailure();
        if (added) {
            break;
        }

        CHECK(added.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.cues.Took({}) && scene.Tagged(GlowTag) == 0);
    }

    CHECK(scene.cues.Took({Cue::Started, Cue::Active}) && scene.Tagged(GlowTag) == 1);
}

TEST(AbilityCue_RemapsWhatItKeeps) {
    CueScene scene;
    const ObjectHandle old = scene.world.Spawn();
    ObjectHandle renewed = scene.world.Spawn();
    AbilityCueParameters parameters;
    parameters.instigator = old;
    parameters.attachComponent = old;
    const auto added = scene.Target().AddCue(scene.world.Tag(BurnTag), parameters);
    REQUIRE(added);
    struct Change {
        ObjectHandle from;
        ObjectHandle to;
    };

    Change change{old, renewed};
    REQUIRE(scene.world.world->RemapRegeneratedHandles(
        [](void* user, ObjectHandle handle) noexcept {
            const Change& data = *static_cast<const Change*>(user);
            return handle == data.from ? data.to : handle;
        },
        &change));
    (void)scene.cues.Took({});
    REQUIRE(scene.Target().RemoveCue(added.Value()));
    CHECK(scene.cues.seen[0].parameters.instigator == renewed);
    CHECK(scene.cues.seen[0].parameters.attachComponent == renewed);
}

} // namespace ability_cue_tests_file

} // namespace rocks::test
