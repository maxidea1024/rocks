#include "../Private/Script/AbilityStateText.h"
#include "AbilitySaveTestSupport.h"

#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/EffectAbilityGrant.generated.h>
#include <Abilities/EffectAbilityGrant.h>
#include <Abilities/EffectGrantAbilities.generated.h>
#include <Abilities/EffectGrantAbilities.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Gameplay/GameplayTypes.h>
#include <Platform/PlatformMath.h>
#include <Tags/TagValues.h>
#include <Tags/Tests/TagsTestSupport.h>

// 능력 체계의 상태를 저장한 값과 그것이 돌아온 모습이다(Docs/Design/Abilities 10.1–10.3절).
namespace rocks::test {

namespace ability_save_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AddAbilities;
using ability_test::Same;
using ability_test::SavedBase;
using ability_test::SaveScene;
using ability_test::SetSpec;
using ability_test::TestVitalsSet;

constexpr StringView Rooted = SaveScene::Rooted;
constexpr StringView Team = SaveScene::Team;
constexpr StringView Dash = "Ability.Dash";
constexpr StringView DashInput = "Input.Dash";
// 매니페스트에 없는 에셋이다.
constexpr uint64 MissingPackage = 0x3f;
// float로 읽은 남은 시간의 오차다(초).
constexpr float TimeError = 1.0e-3f;

bool Near(Optional<float> value, float expected) noexcept {
    return value.HasValue() && math::Abs(value.Value() - expected) <= TimeError;
}

// 버프, 독, 능력, 코드가 건 태그가 모두 있는 장면이다. buff는 최대 체력을 50 올리고, 쓰는 쪽이 넣은
// 만큼 마나를 올리고, Team 태그를 준다.
struct RichScene : SaveScene {
    RichScene() noexcept : buff(Buff("maxHealth", 50.0f)) {
        const ObjectHandle amount = assets.Sub<CallerMagnitude>(buff);
        assets.Get<CallerMagnitude>(amount).name = assets.Text(AmountName);
        (void)assets.Modifier(buff, "mana", AttributeOp::Add, amount);
        Grants(buff, Team);
        poison = Poison();
        dash = assets.Definition();
        Start();
        other = world.Spawn();
        AddLoose(owner, Rooted, 2);
        AbilityEffectSpec spec = SpecFrom(owner, buff, 3.0f);
        spec.Context().causer = other;
        spec.Context().sourceObject = other;
        spec.Context().origin.Emplace(1.0, 2.0, 3.0);
        CHECK(spec.SetCallerValue(assets.Text(AmountName), 7.0f));
        CHECK(spec.AddGrantedTag(world.Tag("State.Stunned")));
        CHECK(spec.AddAssetTag(world.Tag("Event.Hit")));
        (void)Attach(owner, spec);
        CHECK(world.Abilities(owner).SetAttributeBase(keys.health, 150.0f));
        (void)Attach(owner, poison);
        Advance(3.0);
        const tags::TagId dynamicTags[] = {world.Tag(Dash)};
        (void)Grant(owner, dash, 2.0f,
                    {.sourceObject = other,
                     .dynamicTags = Span<const tags::TagId>(dynamicTags, 1),
                     .removeAfterActivation = true,
                     .inputTag = world.Tag(DashInput)});
    }

    // component가 저장한 때의 모습인지다.
    bool LooksSaved(ObjectHandle component) noexcept {
        AbilitySystemComponent& abilities = world.Abilities(component);
        return Health(component) == 150.0f && MaxHealth(component) == 150.0f &&
               Mana(component) == 56.0f && world.Base(component, keys.mana) == 49.0f &&
               abilities.TagCount(world.Tag(Rooted)) == 2 &&
               abilities.TagCount(world.Tag(Team)) == 1 &&
               abilities.TagCount(world.Tag("State.Stunned")) == 1;
    }

    ObjectHandle buff;
    ObjectHandle poison;
    ObjectHandle dash;
    ObjectHandle other;
};

} // namespace

// --- 왕복 ---

TEST(AbilitySave_WritesEveryPart) {
    RichScene scene;
    AbilityLogs logs;
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.attributes.Size() == 3 && saved.tags.Size() == 1);
    REQUIRE(saved.effects.Size() == 2 && saved.abilities.Size() == 1);
    CHECK(SavedBase(saved, scene.keys.health) == 150.0f);
    // 버프가 올린 값은 저장하지 않는다.
    CHECK(SavedBase(saved, scene.keys.maxHealth) == 100.0f);
    CHECK(SavedBase(saved, scene.keys.mana) == 49.0f);
    CHECK(saved.tags[0].tag == scene.assets.Tag(Rooted) && saved.tags[0].count == 2);

    const AbilitySavedEffect& buff = saved.effects[0];
    CHECK(buff.effect.asset == scene.assets.Edit(scene.buff).Id() && buff.level == 3.0f);
    CHECK(!buff.hasDuration && !buff.hasPeriod && buff.released && !buff.inhibitedByTags);
    REQUIRE(buff.callerValues.Size() == 1);
    CHECK(buff.callerValues[0].name.View() == SaveScene::AmountName);
    CHECK(buff.callerValues[0].value == 7.0f);
    CHECK(buff.source.kind == AbilitySavedObjectKind::System);
    CHECK(buff.instigator.kind == AbilitySavedObjectKind::Owner);
    CHECK(buff.causer.kind == AbilitySavedObjectKind::World);
    CHECK(buff.hasOrigin && buff.origin == Vec3d(1.0, 2.0, 3.0));

    const AbilitySavedEffect& poison = saved.effects[1];
    CHECK(poison.hasDuration && poison.duration == 10.0 && poison.fullDuration == 10.0);
    CHECK(poison.hasPeriod && poison.period == 2.0);
    CHECK(math::Abs(poison.elapsed - 3.0) < TimeError);
    CHECK(math::Abs(poison.untilPeriod - 1.0) < TimeError);

    const AbilitySavedAbility& dash = saved.abilities[0];
    CHECK(dash.definition.asset == scene.assets.EditDefinition(scene.dash).Id());
    CHECK(dash.level == 2.0f && dash.removeAfterActivation);
    CHECK(dash.inputTag == scene.assets.Tag(DashInput));
    REQUIRE(dash.dynamicTags.tags.Size() == 1);
    CHECK(dash.dynamicTags.tags[0] == scene.assets.Tag(Dash));
    // 저장은 게임을 바꾸지 않는다.
    CHECK(scene.LooksSaved(scene.owner) && Same(saved, scene.Save(scene.owner)));
    CHECK(logs.Took(0));
}

// 스크립트가 갖고 다니는 글에도 모든 것이 든다.
TEST(AbilitySave_TextKeepsEveryPart) {
    RichScene scene;
    const AbilitySaveState saved = scene.Save(scene.owner);
    String text(scene.world.system);
    REQUIRE(detail::AbilityStateText::Write(*scene.world.world, saved, text));
    const auto read = detail::AbilityStateText::Read(*scene.world.world, text.View());
    REQUIRE(read);
    CHECK(Same(saved, read.Value()));
}

TEST(AbilitySave_RestoresWhatItSaved) {
    RichScene scene;
    AbilityLogs logs;
    const AbilitySaveState saved = scene.Save(scene.owner);
    CHECK(scene.Restore(scene.owner, saved).IsClean());
    CHECK(scene.LooksSaved(scene.owner) && Same(saved, scene.Save(scene.owner)));

    // 다른 Actor에 복구해도 자기 것은 자기 것이다.
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean());
    CHECK(scene.LooksSaved(second) && Same(saved, scene.Save(second)));
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    const Array<AbilityEffectHandle> effects = scene.Effects(second);
    REQUIRE(effects.Size() == 2);
    const AbilityEffectContext* const context = abilities.EffectContext(effects[0]);
    REQUIRE(context != nullptr);
    CHECK(context->sourceComponent == second && context->instigator == abilities.OwnerActor());
    CHECK(context->causer == scene.other && context->sourceObject == scene.other);
    const Array<AbilityHandle> given = scene.Given(second);
    REQUIRE(given.Size() == 1);
    CHECK(abilities.AbilityInputTag(given[0]) == scene.world.Tag(DashInput));

    // 돌아온 효과를 떼면 준 것이 모두 사라진다.
    for (const AbilityEffectHandle& effect : effects) {
        CHECK(abilities.RemoveEffect(effect));
    }

    // 체력은 스스로 바뀔 때 최대에 맞춘다.
    CHECK(scene.MaxHealth(second) == 100.0f && scene.Health(second) == 150.0f);
    CHECK(scene.Mana(second) == 49.0f && abilities.TagCount(scene.world.Tag(Team)) == 0);
    CHECK(logs.Took(0));
}

// 몸이 따로 있는 컴포넌트다.
TEST(AbilitySave_AvatarStaysTheAvatar) {
    SaveScene scene;
    const ObjectHandle buff = scene.Buff("mana", 1.0f);
    scene.Start();
    AbilitySystemComponent& abilities = scene.world.Abilities(scene.owner);
    const ObjectHandle body = scene.world.Spawn();
    REQUIRE(abilities.SetActors(abilities.GetOwner(), body));
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 1);
    CHECK(saved.effects[0].causer.kind == AbilitySavedObjectKind::Avatar);

    const ObjectHandle second = scene.Fresh();
    AbilitySystemComponent& restored = scene.world.Abilities(second);
    const ObjectHandle newBody = scene.world.Spawn();
    REQUIRE(restored.SetActors(restored.GetOwner(), newBody));
    CHECK(scene.Restore(second, saved).IsClean());
    const Array<AbilityEffectHandle> effects = scene.Effects(second);
    REQUIRE(effects.Size() == 1);
    CHECK(restored.EffectContext(effects[0])->causer == newBody);
}

// --- 수치 ---

// 버프가 돌아오기 전에 자르면 체력이 100이 된다.
TEST(AbilitySave_KeepsHealthAboveTheBaseMaximum) {
    RichScene scene;
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    const TestVitalsSet& vitals = scene.world.Attached<TestVitalsSet>(second);
    const uint32 baseChanges = vitals.baseChanges;
    const uint32 currentChanges = vitals.currentChanges;
    uint32 told = 0;
    auto made = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&told](const AttributeChange& change) noexcept {
            ++told;
            CHECK(change.old == 100.0f && change.now == 150.0f);
        });
    REQUIRE(made);
    const auto watch =
        scene.world.Abilities(second).WatchAttribute(scene.keys.health, Move(made.Value()));
    REQUIRE(watch);
    CHECK(scene.Restore(second, saved).IsClean());
    CHECK(scene.Health(second) == 150.0f && scene.world.Base(second, scene.keys.health) == 150.0f);
    CHECK(vitals.health.currentValue == 150.0f && vitals.health.baseValue == 150.0f);
    // 화면은 한 번 듣고, 최대 체력에 맞춰 체력을 고치는 hook은 돌지 않는다.
    CHECK(told == 1 && vitals.baseChanges == baseChanges);
    CHECK(vitals.currentChanges == currentChanges);

    // 그 뒤의 변화는 듣는다.
    REQUIRE(scene.world.Abilities(second).SetAttributeBase(scene.keys.mana, 10.0f));
    CHECK(vitals.currentChanges == currentChanges + 1);
}

// 체력은 이미 잘린 최대 체력까지 잘린다. 옛 최대에 맞추면 그 뒤의 피해가 보이지 않는 체력에서
// 깎인다.
TEST(AbilitySave_ClampsReadEachOther) {
    SaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.world.Abilities(scene.owner);
    REQUIRE(abilities.SetAttributeBase(scene.keys.maxHealth, 500.0f));
    REQUIRE(abilities.SetAttributeBase(scene.keys.health, 450.0f));
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    scene.world.Attached<TestVitalsSet>(second).maxHealthLimit = 200.0f;
    CHECK(scene.Restore(second, saved).clampedAttributes == 2);
    CHECK(logs.Took(0, 1, "2 attributes were"));
    CHECK(scene.MaxHealth(second) == 200.0f && scene.Health(second) == 200.0f);
    CHECK(scene.world.Base(second, scene.keys.health) == 200.0f);
}

TEST(AbilitySave_CapturedValuesStay) {
    SaveScene scene;
    const auto fromMana = [&scene](bool snapshot) noexcept {
        const ObjectHandle effect = scene.assets.Effect();
        (void)scene.assets.Modifier(
            effect, "maxHealth", AttributeOp::Add,
            scene.assets.FromAttribute(effect, "mana", AttributeCaptureSide::Source, snapshot));
        scene.assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        return effect;
    };
    const ObjectHandle frozen = fromMana(true);
    const ObjectHandle live = fromMana(false);
    scene.Start();
    const ObjectHandle source = scene.Fresh();
    (void)scene.Attach(scene.owner, scene.SpecFrom(source, frozen));
    (void)scene.Attach(scene.owner, scene.SpecFrom(source, live));
    REQUIRE(scene.world.Abilities(source).SetAttributeBase(scene.keys.mana, 80.0f));
    CHECK(scene.MaxHealth(scene.owner) == 230.0f);
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 2 && saved.effects[0].captures.Size() == 1);
    CHECK(saved.effects[0].source.kind == AbilitySavedObjectKind::World);
    CHECK(saved.effects[0].captures[0].snapshot && !saved.effects[1].captures[0].snapshot);
    CHECK(saved.effects[0].captures[0].currentValue == 50.0f);
    CHECK(saved.effects[1].captures[0].currentValue == 80.0f);

    // 원본이 있으면 굳히지 않은 것만 다시 따라간다.
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.MaxHealth(second) == 230.0f);
    REQUIRE(scene.world.Abilities(source).SetAttributeBase(scene.keys.mana, 10.0f));
    CHECK(scene.MaxHealth(second) == 160.0f);

    // 원본이 없으면 저장한 때의 값으로 남는다.
    REQUIRE(scene.world.world->DestroyActor(scene.world.Abilities(source).GetOwner()));
    REQUIRE(scene.world.world->Settle());
    const ObjectHandle third = scene.Fresh();
    CHECK(scene.Restore(third, saved).IsClean() && scene.MaxHealth(third) == 230.0f);
    const AbilitySaveState again = scene.Save(third);
    REQUIRE(again.effects.Size() == 2);
    CHECK(again.effects[0].source.kind == AbilitySavedObjectKind::None);
    CHECK(again.effects[1].captures[0].currentValue == 80.0f);
}

// 다른 효과의 수치를 읽는 크기는 그 효과가 돌아온 뒤에 셈한다. 저장한 순서와 상관없다.
TEST(AbilitySave_EffectsReadEachOther) {
    SaveScene scene;
    const ObjectHandle fromMana = scene.assets.Effect();
    (void)scene.assets.Modifier(
        fromMana, "maxHealth", AttributeOp::Add,
        scene.assets.FromAttribute(fromMana, "mana", AttributeCaptureSide::Target));
    scene.assets.Edit(fromMana).durationPolicy = EffectDurationPolicy::Infinite;
    const ObjectHandle mana = scene.Buff("mana", 25.0f);
    scene.Start();
    (void)scene.Attach(scene.owner, fromMana);
    (void)scene.Attach(scene.owner, mana);
    CHECK(scene.MaxHealth(scene.owner) == 175.0f);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.MaxHealth(second) == 175.0f);
    CHECK(Same(saved, scene.Save(second)));
}

// --- 태그 ---

TEST(AbilitySave_ConditionsSeeTheRestoredTags) {
    SaveScene scene;
    const ObjectHandle buff = scene.Buff("maxHealth", 50.0f);
    scene.Needs(buff, Team);
    scene.Start();
    scene.AddLoose(scene.owner, Team);
    (void)scene.Attach(scene.owner, buff);
    const AbilitySaveState works = scene.Save(scene.owner);
    scene.RemoveLoose(scene.owner, Team);
    const AbilitySaveState waits = scene.Save(scene.owner);
    REQUIRE(works.effects.Size() == 1 && waits.effects.Size() == 1);
    CHECK(!works.effects[0].inhibitedByTags && waits.effects[0].inhibitedByTags);

    CHECK(scene.Restore(scene.owner, works).IsClean() && scene.MaxHealth(scene.owner) == 150.0f);
    CHECK(Same(works, scene.Save(scene.owner)));
    CHECK(scene.Restore(scene.owner, waits).IsClean() && scene.MaxHealth(scene.owner) == 100.0f);
    CHECK(Same(waits, scene.Save(scene.owner)));
    // 억제된 채로 돌아온 효과도 태그를 얻으면 듣는다.
    scene.AddLoose(scene.owner, Team);
    CHECK(scene.MaxHealth(scene.owner) == 150.0f);
}

// 하나씩 붙이면 둘 다 억제된 채로 남는다.
TEST(AbilitySave_EffectsThatNeedEachOtherReturnTogether) {
    SaveScene scene;
    const ObjectHandle first = scene.Buff("maxHealth", 50.0f);
    scene.Grants(first, Rooted);
    scene.Needs(first, Team);
    const ObjectHandle second = scene.Buff("mana", 7.0f);
    scene.Grants(second, Team);
    scene.Needs(second, Rooted);
    scene.Start();
    scene.AddLoose(scene.owner, Team);
    (void)scene.Attach(scene.owner, first);
    (void)scene.Attach(scene.owner, second);
    scene.RemoveLoose(scene.owner, Team);
    CHECK(scene.MaxHealth(scene.owner) == 150.0f && scene.Mana(scene.owner) == 57.0f);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle other = scene.Fresh();
    CHECK(scene.Restore(other, saved).IsClean());
    CHECK(scene.MaxHealth(other) == 150.0f && scene.Mana(other) == 57.0f);
    CHECK(Same(saved, scene.Save(other)));
}

// --- 시간 ---

// 저장한 쪽과 돌아온 쪽이 같은 때에 돌고 같은 때에 끝난다.
TEST(AbilitySave_TimesGoOn) {
    SaveScene scene;
    const ObjectHandle poison = scene.Poison();
    scene.Start();
    const AbilityEffectHandle original = scene.Attach(scene.owner, poison);
    scene.Advance(3.0);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean());
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    const Array<AbilityEffectHandle> effects = scene.Effects(second);
    REQUIRE(effects.Size() == 1);
    CHECK(Near(abilities.EffectRemaining(effects[0]), 7.0f));
    CHECK(Near(abilities.EffectDuration(effects[0]), 10.0f));
    CHECK(scene.Mana(second) == 49.0f);
    scene.Advance(0.9);
    CHECK(scene.Mana(second) == 49.0f);
    scene.Advance(0.2);
    CHECK(scene.Mana(second) == 48.0f);
    scene.Advance(2.0);
    CHECK(scene.Mana(second) == 47.0f && scene.Mana(scene.owner) == 47.0f);
    CHECK(abilities.HasEffect(effects[0]));
    scene.Advance(4.0);
    CHECK(!abilities.HasEffect(effects[0]));
    CHECK(!scene.world.Abilities(scene.owner).HasEffect(original));
    CHECK(scene.Mana(second) == scene.Mana(scene.owner));
}

// 저장한 시간을 쓸 수 없으면 새로 센다. 에셋을 고친 뒤의 옛 저장이 그렇다.
TEST(AbilitySave_BrokenTimesStartOver) {
    SaveScene scene;
    const ObjectHandle poison = scene.Poison();
    scene.Start();
    (void)scene.Attach(scene.owner, poison);
    scene.Advance(3.0);
    using Break = void (*)(AbilitySavedEffect&);
    constexpr Break Durations[] = {
        [](AbilitySavedEffect& effect) { effect.hasDuration = false; },
        [](AbilitySavedEffect& effect) { effect.fullDuration = 0.0; },
        [](AbilitySavedEffect& effect) { effect.elapsed = -1.0; },
        [](AbilitySavedEffect& effect) {
            effect.duration = platform::PlatformMath::QuietNaN<double>();
        },
    };
    const ObjectHandle second = scene.Fresh();
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    for (const Break change : Durations) {
        AbilitySaveState saved = scene.Save(scene.owner);
        change(saved.effects[0]);
        CHECK(scene.Restore(second, saved).IsClean());
        const Array<AbilityEffectHandle> effects = scene.Effects(second);
        REQUIRE(effects.Size() == 1);
        CHECK(Near(abilities.EffectRemaining(effects[0]), 10.0f));
    }

    constexpr Break Periods[] = {
        [](AbilitySavedEffect& effect) { effect.hasPeriod = false; },
        [](AbilitySavedEffect& effect) { effect.period = 0.0; },
        // 다음 주기가 주기보다 멀 수 없다.
        [](AbilitySavedEffect& effect) { effect.untilPeriod = 9.0; },
        [](AbilitySavedEffect& effect) {
            effect.untilPeriod = platform::PlatformMath::Infinity<double>();
        },
    };
    for (const Break change : Periods) {
        AbilitySaveState saved = scene.Save(scene.owner);
        change(saved.effects[0]);
        CHECK(scene.Restore(second, saved).IsClean());
        const AbilitySaveState again = scene.Save(second);
        REQUIRE(again.effects.Size() == 1);
        CHECK(math::Abs(again.effects[0].untilPeriod - 2.0) < TimeError);
        CHECK(again.effects[0].period == 2.0);
    }

    // 이미 지난 기간이면 다음 처리에서 끝난다.
    AbilitySaveState saved = scene.Save(scene.owner);
    saved.effects[0].elapsed = 60.0;
    CHECK(scene.Restore(second, saved).IsClean() && scene.Effects(second).Size() == 1);
    scene.Advance(ability_test::AbilityScene::FrameSeconds);
    CHECK(scene.Effects(second).IsEmpty());
}

// 오래 지난 기간이어도 지금부터 한 번만 다시 센다. 그 사이의 끝남을 모두 세면 프레임이 끝나지
// 않는다.
TEST(AbilitySave_LongPastTimesRestartOnce) {
    SaveScene scene;
    const ObjectHandle rage = scene.Buff("mana", 10.0f);
    scene.assets.SetDuration(rage, 1.0f);
    AbilityEffect& edit = scene.assets.Edit(rage);
    edit.stacking = EffectStacking::ByTarget;
    edit.stackExpiration = EffectStackExpiration::Refresh;
    scene.Start();
    (void)scene.Attach(scene.owner, rage);
    const ObjectHandle second = scene.Fresh();
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    for (const double elapsed : {60.0, 1.0e9, 1.0e18, 1.0e300}) {
        AbilitySaveState saved = scene.Save(scene.owner);
        REQUIRE(saved.effects.Size() == 1);
        saved.effects[0].elapsed = elapsed;
        CHECK(scene.Restore(second, saved).IsClean());
        uint32 ended = 0;
        auto made = AbilitySystemComponent::EffectWatcher::TryCreate(
            scene.world.system, [&ended](const AbilityEffectEvent& event) noexcept {
                ended += event.kind == AbilityEffectEventKind::DurationEnded ? 1u : 0u;
            });
        REQUIRE(made);
        const auto watch = abilities.WatchEffects(Move(made.Value()));
        REQUIRE(watch);
        scene.Advance(ability_test::AbilityScene::FrameSeconds);
        const Array<AbilityEffectHandle> effects = scene.Effects(second);
        REQUIRE(effects.Size() == 1);
        CHECK(ended == 1 && abilities.EffectRemaining(effects[0]).ValueOr(0.0f) > 0.9f);
    }
}

// --- 저장하지 않는 것 ---

// 저장하지 않는 효과와 함께 떨어질 효과가 남으면 떼어 줄 것이 없다.
TEST(AbilitySave_LinkedEffectsLeaveWithTheirOwner) {
    SaveScene scene;
    AbilityLogs logs;
    const ObjectHandle rage = scene.Buff("mana", 10.0f);
    scene.assets.Edit(rage).stacking = EffectStacking::ByTarget;
    const ObjectHandle slow = scene.Buff("maxHealth", 5.0f);
    const ObjectHandle aura = scene.Buff("maxHealth", 50.0f);
    scene.assets.Edit(aura).savable = false;
    EffectAdditional& links = scene.assets.AddRule<EffectAdditional>(aura);
    scene.assets.AddLink(links, slow).endWithOwner = true;
    EffectLink& oneStack = scene.assets.AddLink(links, rage);
    oneStack.endWithOwner = true;
    oneStack.stacksToRemove = 1;
    // 저장하는 효과에 딸린 것이다. 이쪽은 남는다.
    const ObjectHandle curse = scene.Buff("mana", 1.0f);
    scene.assets.AddLink(scene.assets.AddRule<EffectAdditional>(curse), rage).endWithOwner = true;
    scene.Start();
    (void)scene.Attach(scene.owner, aura);
    CHECK(scene.Effects(scene.owner).Size() == 3 && scene.Mana(scene.owner) == 60.0f);
    CHECK(scene.Save(scene.owner).effects.IsEmpty());
    (void)scene.Attach(scene.owner, curse);
    CHECK(scene.Effects(scene.owner).Size() == 4 && scene.Mana(scene.owner) == 71.0f);

    // 오라의 몫인 하나만 빠진다.
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 2);
    const usize child = saved.effects[0].effect.asset == scene.assets.Edit(rage).Id() ? 0 : 1;
    CHECK(saved.effects[child].stacks == 1 && saved.effects[1 - child].linked.Size() == 1);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.Mana(second) == 61.0f);
    CHECK(scene.MaxHealth(second) == 100.0f && logs.Took(0));

    // 복구할 때 돌아오지 못한 효과의 것도 같다.
    AbilitySaveState stacked = scene.Save(scene.owner);
    stacked.effects[1 - child].effect.asset = SaveScene::Id(MissingPackage);
    stacked.effects[child].stacks = 3;
    stacked.effects[1 - child].linked[0].stacksToRemove = 2;
    const AbilityRestoreReport fewer = scene.Restore(second, stacked);
    CHECK(fewer.skippedEffects == 1 && fewer.reducedStacks == 1);
    CHECK(scene.Mana(second) == 60.0f && scene.Effects(second).Size() == 1);
    stacked.effects[1 - child].linked[0].stacksToRemove = 3;
    CHECK(scene.Restore(second, stacked).skippedEffects == 2);
    CHECK(scene.Mana(second) == 50.0f && scene.Effects(second).IsEmpty());
}

// 크기를 끝내 셈하지 못한 효과도 자기에게 딸린 것과 함께 빠진다.
TEST(AbilitySave_LinkedEffectsLeaveWithTheUncalculated) {
    SaveScene scene;
    AbilityLogs logs;
    const ObjectHandle slow = scene.Buff("mana", -10.0f);
    const ObjectHandle curse = scene.assets.Effect();
    const ObjectHandle amount = scene.assets.Sub<CallerMagnitude>(curse);
    scene.assets.Get<CallerMagnitude>(amount).name = scene.assets.Text(SaveScene::AmountName);
    (void)scene.assets.Modifier(curse, "maxHealth", AttributeOp::Add, amount);
    scene.assets.Edit(curse).durationPolicy = EffectDurationPolicy::Infinite;
    scene.assets.AddLink(scene.assets.AddRule<EffectAdditional>(curse), slow).endWithOwner = true;
    scene.Start();
    AbilityEffectSpec spec = scene.SpecFrom(scene.owner, curse);
    REQUIRE(spec.SetCallerValue(scene.assets.Text(SaveScene::AmountName), 7.0f));
    (void)scene.Attach(scene.owner, spec);
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 2);
    for (AbilitySavedEffect& effect : saved.effects) {
        effect.callerValues.Clear();
    }

    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).skippedEffects == 2);
    CHECK(scene.Effects(second).IsEmpty() && scene.Mana(second) == 50.0f);
    CHECK(scene.MaxHealth(second) == 100.0f);
    (void)logs.logs.Pump();
    CHECK(logs.sink.errors >= 1 && logs.sink.warnings == 1);
}

TEST(AbilitySave_LeavesOutWhatOthersGiveBack) {
    SaveScene scene;
    AbilityLogs logs;
    const ObjectHandle table = scene.assets.TagTable();
    const ObjectHandle haste = scene.Buff("mana", 5.0f);
    (void)scene.assets.AddTagEntry(table, Rooted, haste);
    const ObjectHandle aura = scene.Buff("maxHealth", 10.0f);
    scene.assets.Edit(aura).savable = false;
    const ObjectHandle ability = scene.assets.Definition();
    const ObjectHandle wings = scene.Buff("maxHealth", 1.0f);
    EffectGrantAbilities& rule = scene.assets.AddRule<EffectGrantAbilities>(wings);
    const ObjectHandle grant = scene.assets.Sub<EffectAbilityGrant>(rule.Handle());
    scene.assets.Link<EffectAbilityGrant>(
        grant, scene.assets.Get<EffectAbilityGrant>(grant).ability, ability);
    scene.assets.Append<EffectGrantAbilities>(rule.Handle(), rule.grants, grant);
    scene.Publish();
    const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
    const auto withTable = [&]() noexcept {
        const ObjectHandle made =
            AddAbilities(*scene.world.world, scene.world.Spawn(), Span<const SetSpec>(&vitals, 1),
                         {}, scene.assets.Get<TagEffectTable>(table).Id());
        scene.Settle();
        scene.Advance(ability_test::AbilityScene::FrameSeconds);
        return made;
    };
    scene.owner = withTable();
    scene.AddLoose(scene.owner, Rooted);
    (void)scene.Attach(scene.owner, aura);
    const AbilityEffectHandle applied = scene.Attach(scene.owner, wings);
    CHECK(scene.Effects(scene.owner).Size() == 3 && scene.Given(scene.owner).Size() == 1);
    CHECK(scene.Mana(scene.owner) == 55.0f);

    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 1);
    CHECK(saved.effects[0].effect.asset == scene.assets.Edit(wings).Id());
    CHECK(saved.abilities.IsEmpty());

    // 태그 효과 테이블은 돌아온 태그를 보고 한 번만 건다. 효과는 자기 능력을 다시 준다.
    const ObjectHandle second = withTable();
    for (const ObjectHandle target : {second, scene.owner}) {
        CHECK(scene.Restore(target, saved).IsClean());
        CHECK(scene.Effects(target).Size() == 2 && scene.Mana(target) == 55.0f);
        CHECK(scene.MaxHealth(target) == 101.0f);
        REQUIRE(scene.Given(target).Size() == 1);
        CHECK(Same(saved, scene.Save(target)));
        scene.RemoveLoose(target, Rooted);
        CHECK(scene.Effects(target).Size() == 1 && scene.Mana(target) == 50.0f);
        scene.AddLoose(target, Rooted);
    }

    CHECK(!scene.world.Abilities(scene.owner).HasEffect(applied) && logs.Took(0));
}

// 효과가 떨어진 뒤에도 남는 능력은 저장한다. 효과에 넣었던 크기도 함께다.
TEST(AbilitySave_KeepsAbilitiesTheirEffectLeft) {
    SaveScene scene;
    const ObjectHandle ability = scene.assets.Definition();
    const ObjectHandle lesson = scene.Buff("mana", 1.0f);
    EffectGrantAbilities& rule = scene.assets.AddRule<EffectGrantAbilities>(lesson);
    const ObjectHandle grant = scene.assets.Sub<EffectAbilityGrant>(rule.Handle());
    EffectAbilityGrant& edit = scene.assets.Get<EffectAbilityGrant>(grant);
    scene.assets.Link<EffectAbilityGrant>(grant, edit.ability, ability);
    edit.removal = EffectAbilityRemoval::Keep;
    scene.assets.Append<EffectGrantAbilities>(rule.Handle(), rule.grants, grant);
    scene.Start();
    AbilityEffectSpec spec = scene.SpecFrom(scene.owner, lesson);
    REQUIRE(spec.SetCallerValue(scene.world.Tag(Team), 4.0f));
    const AbilityEffectHandle applied = scene.Attach(scene.owner, spec);
    CHECK(scene.Save(scene.owner).abilities.IsEmpty());
    REQUIRE(scene.world.Abilities(scene.owner).RemoveEffect(applied));
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.abilities.Size() == 1 && saved.abilities[0].callerValues.Size() == 1);
    CHECK(saved.abilities[0].callerValues[0].tag == scene.assets.Tag(Team));
    CHECK(saved.abilities[0].callerValues[0].value == 4.0f);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.Given(second).Size() == 1);
    CHECK(Same(saved, scene.Save(second)));
}

TEST(AbilitySave_QueryPicksEffects) {
    RichScene scene;
    AbilityEffectQuery query(scene.world.dictionary, scene.world.system);
    query.effect = scene.assets.Edit(scene.poison).Id();
    const AbilitySaveState saved = scene.Save(scene.owner, {.effects = &query});
    REQUIRE(saved.effects.Size() == 1);
    CHECK(saved.effects[0].effect.asset == query.effect);
    // 나머지는 그대로 담는다.
    CHECK(saved.attributes.Size() == 3 && saved.tags.Size() == 1 && saved.abilities.Size() == 1);

    tags::TagDictionary other(scene.world.system);
    StringBuilder<256> report(scene.world.system);
    REQUIRE(tags::tagstest::TryBuildFromText(scene.world.system, R"({ tags: [ { name: "X" } ] })",
                                             other, report));
    AbilityEffectQuery foreign(other, scene.world.system);
    tags::TagRequirements requirements(scene.world.system);
    REQUIRE(requirements.required.tags.TryPushBack(tags::FromTagId(other, other.Find("X"))));
    REQUIRE(foreign.assetTags.Read(requirements));
    CHECK(scene.world.Abilities(scene.owner).SaveState({.effects = &foreign}).Error() ==
          ErrorCode::InvalidArgument);
}

// --- 달라진 게임 ---

TEST(AbilitySave_SkipsWhatTheGameLost) {
    RichScene scene;
    AbilityLogs logs;
    AbilitySaveState saved = scene.Save(scene.owner);
    const AssetId missing = SaveScene::Id(MissingPackage);
    const tags::Tag unknownTag{Guid{3, 4}};
    REQUIRE(saved.effects.Size() == 2 && saved.abilities.Size() == 1);
    saved.effects[1].effect.asset = missing;
    saved.effects[0].assetTags.tags[0] = unknownTag;
    saved.abilities[0].definition.asset = missing;
    REQUIRE(saved.attributes.TryPushBack(AbilitySavedAttribute{.attribute = Guid{9, 9}}));
    REQUIRE(saved.tags.TryPushBack(AbilitySavedTag{.tag = unknownTag, .count = 1}));

    const ObjectHandle second = scene.Fresh();
    const AbilityStateLease lease = scene.Load(saved);
    CHECK(logs.Took(0, 2, "can't be loaded"));
    const auto restored = scene.world.Abilities(second).RestoreState(saved, lease);
    REQUIRE(restored);
    const AbilityRestoreReport& report = restored.Value();
    CHECK(!report.IsClean() && report.skippedEffects == 1 && report.skippedAbilities == 1);
    CHECK(report.skippedAttributes == 1 && report.skippedTags == 2);
    CHECK(report.reducedStacks == 0 && report.clampedAttributes == 0);
    // 능력마다 까닭 한 줄과, 모두의 수 한 줄이다.
    CHECK(logs.Took(1, 1,
                    "1 effects, 1 abilities, 0 ability kits, 1 attributes and 2 tags "
                    "are left out"));
    CHECK(scene.MaxHealth(second) == 150.0f && scene.Effects(second).Size() == 1);
    CHECK(scene.Given(second).IsEmpty());
}

TEST(AbilitySave_SkipsBrokenNumbers) {
    RichScene scene;
    AbilityLogs logs;
    const float broken = platform::PlatformMath::QuietNaN<float>();
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 2 && saved.abilities.Size() == 1);
    saved.effects[1].level = broken;
    saved.abilities[0].level = broken;
    SavedBase(saved, scene.keys.mana) = broken;
    const ObjectHandle second = scene.Fresh();
    const AbilityRestoreReport report = scene.Restore(second, saved);
    CHECK(report.skippedEffects == 1 && report.skippedAbilities == 1);
    CHECK(report.skippedAttributes == 1);
    CHECK(logs.Took(1, 1, "differs from the saved one"));
    // 적지 못한 수치는 지금 바탕값 그대로다.
    CHECK(scene.world.Base(second, scene.keys.mana) == 50.0f && scene.Health(second) == 150.0f);

    // 넣은 값이 사라진 크기는 셈할 수 없다.
    AbilitySaveState unset = scene.Save(scene.owner);
    unset.effects[0].callerValues.Clear();
    CHECK(scene.Restore(second, unset).skippedEffects == 1);
    CHECK(scene.MaxHealth(second) == 100.0f && scene.Effects(second).Size() == 1);
    CHECK(scene.world.Abilities(second).TagCount(scene.world.Tag(Team)) == 0);
    (void)logs.logs.Pump();
    CHECK(logs.sink.errors >= 1 && logs.sink.warnings == 1);
}

TEST(AbilitySave_FollowsNewLimits) {
    SaveScene scene;
    AbilityLogs logs;
    const ObjectHandle rage = scene.Buff("mana", 10.0f);
    scene.assets.Edit(rage).stacking = EffectStacking::ByTarget;
    scene.assets.Edit(rage).stackLimit = 3;
    scene.Start();
    (void)scene.Attach(scene.owner, rage);
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 1);
    saved.effects[0].stacks = 5;
    SavedBase(saved, scene.keys.health) = 500.0f;
    const ObjectHandle second = scene.Fresh();
    const AbilityRestoreReport report = scene.Restore(second, saved);
    CHECK(report.reducedStacks == 1 && report.clampedAttributes == 1);
    CHECK(report.skippedEffects == 0 && logs.Took(0, 1, "1 effects lost stacks"));
    CHECK(scene.Mana(second) == 80.0f && scene.Health(second) == 100.0f);
    CHECK(scene.world.Base(second, scene.keys.health) == 100.0f);
    const Array<AbilityEffectHandle> effects = scene.Effects(second);
    REQUIRE(effects.Size() == 1);
    CHECK(scene.world.Abilities(second).EffectStackCount(effects[0]) == 3);
}

} // namespace ability_save_tests_file

} // namespace rocks::test
