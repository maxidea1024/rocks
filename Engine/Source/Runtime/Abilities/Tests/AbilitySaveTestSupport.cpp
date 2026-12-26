#include "AbilitySaveTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <stdio.h>

namespace rocks::ability_test {

namespace {

// 같은 때를 다르게 셈한 시각의 차이다(초).
constexpr double SameSeconds = 1.0e-6;

bool SameTime(double left, double right) noexcept {
    return math::Abs(left - right) <= SameSeconds;
}

bool SameTags(const tags::TagSet& left, const tags::TagSet& right) noexcept {
    if (left.tags.Size() != right.tags.Size()) {
        return false;
    }

    for (usize index = 0; index < left.tags.Size(); ++index) {
        if (!(left.tags[index] == right.tags[index])) {
            return false;
        }
    }

    return true;
}

bool SameObject(const AbilitySavedObject& left, const AbilitySavedObject& right) noexcept {
    return left.kind == right.kind && left.object.entity == right.object.entity &&
           left.object.subPath.View() == right.object.subPath.View();
}

// 같은 자리의 것끼리 same으로 견준다. 다르면 what과 자리를 출력한다.
template <class Item, class Function>
bool SameItems(const char* what, const Array<Item>& left, const Array<Item>& right,
               const Function& same) noexcept {
    if (left.Size() != right.Size()) {
        printf("  %s: %zu and %zu\n", what, left.Size(), right.Size());
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!same(left[index], right[index])) {
            printf("  %s %zu differs\n", what, index);
            return false;
        }
    }

    return true;
}

bool SameValues(const Array<AbilitySavedCallerValue>& left,
                const Array<AbilitySavedCallerValue>& right) noexcept {
    return SameItems(
        "caller values", left, right,
        [](const AbilitySavedCallerValue& one, const AbilitySavedCallerValue& two) noexcept {
            return one.tag == two.tag && one.name.View() == two.name.View() &&
                   one.value == two.value;
        });
}

bool SameEffect(const AbilitySavedEffect& left, const AbilitySavedEffect& right) noexcept {
    const bool sameTimes =
        SameTime(left.elapsed, right.elapsed) && left.hasDuration == right.hasDuration &&
        SameTime(left.duration, right.duration) &&
        SameTime(left.fullDuration, right.fullDuration) && left.hasPeriod == right.hasPeriod &&
        SameTime(left.period, right.period) && SameTime(left.untilPeriod, right.untilPeriod);
    const bool sameTags = SameTags(left.grantedTags, right.grantedTags) &&
                          SameTags(left.assetTags, right.assetTags) &&
                          SameTags(left.sourceActorTags, right.sourceActorTags) &&
                          SameTags(left.extraSourceTags, right.extraSourceTags) &&
                          SameTags(left.targetTags, right.targetTags);
    const bool sameContext = SameObject(left.source, right.source) &&
                             SameObject(left.instigator, right.instigator) &&
                             SameObject(left.causer, right.causer) &&
                             SameObject(left.sourceObject, right.sourceObject) &&
                             left.hasOrigin == right.hasOrigin && left.origin == right.origin;
    const bool sameState = left.inhibitedByTags == right.inhibitedByTags &&
                           left.inhibitedByRule == right.inhibitedByRule &&
                           left.released == right.released &&
                           left.executesWhenReleased == right.executesWhenReleased;
    if (!sameTimes || !sameTags || !sameContext || !sameState) {
        printf("  times %d, tags %d, context %d, state %d\n", sameTimes, sameTags, sameContext,
               sameState);
        return false;
    }

    return left.effect.asset == right.effect.asset && left.level == right.level &&
           left.stacks == right.stacks && SameValues(left.callerValues, right.callerValues) &&
           SameItems("captures", left.captures, right.captures,
                     [](const AbilitySavedCapture& one, const AbilitySavedCapture& two) noexcept {
                         return one.attribute == two.attribute && one.side == two.side &&
                                one.snapshot == two.snapshot && one.baseValue == two.baseValue &&
                                one.currentValue == two.currentValue;
                     }) &&
           SameItems("links", left.linked, right.linked,
                     [](const AbilitySavedLink& one, const AbilitySavedLink& two) noexcept {
                         return one.effect == two.effect && one.link == two.link &&
                                one.stacksToRemove == two.stacksToRemove;
                     });
}

bool SameAbility(const AbilitySavedAbility& left, const AbilitySavedAbility& right) noexcept {
    return left.definition.asset == right.definition.asset && left.level == right.level &&
           left.inputTag == right.inputTag && SameTags(left.dynamicTags, right.dynamicTags) &&
           SameObject(left.sourceObject, right.sourceObject) &&
           left.removeAfterActivation == right.removeAfterActivation &&
           SameValues(left.callerValues, right.callerValues);
}

bool SameKit(const AbilitySavedKit& left, const AbilitySavedKit& right) noexcept {
    return left.kit.asset == right.kit.asset && left.given == right.given &&
           SameObject(left.sourceObject, right.sourceObject) &&
           SameItems(
               "kit effects", left.effects, right.effects,
               [](const AbilitySavedKitEffect& one, const AbilitySavedKitEffect& two) noexcept {
                   return one.effect == two.effect && one.stacks == two.stacks;
               }) &&
           SameItems("kit abilities", left.abilities, right.abilities,
                     [](uint32 one, uint32 two) noexcept { return one == two; });
}

} // namespace

float& SavedBase(AbilitySaveState& state, const AttributeKey& attribute) noexcept {
    for (AbilitySavedAttribute& saved : state.attributes) {
        if (saved.attribute == attribute.field) {
            return saved.baseValue;
        }
    }

    platform::Fatal("Test attribute was not saved");
}

bool Same(const AbilitySaveState& left, const AbilitySaveState& right) noexcept {
    const bool sameAttributes =
        SameItems("attributes", left.attributes, right.attributes,
                  [](const AbilitySavedAttribute& one, const AbilitySavedAttribute& two) noexcept {
                      return one.attribute == two.attribute && one.baseValue == two.baseValue;
                  });
    const bool sameTags =
        SameItems("tags", left.tags, right.tags,
                  [](const AbilitySavedTag& one, const AbilitySavedTag& two) noexcept {
                      return one.tag == two.tag && one.count == two.count;
                  });
    const bool sameEffects = SameItems("effects", left.effects, right.effects, SameEffect);
    const bool sameAbilities = SameItems("abilities", left.abilities, right.abilities, SameAbility);
    const bool sameKits = SameItems("kits", left.kits, right.kits, SameKit);
    return sameAttributes && sameTags && sameEffects && sameAbilities && sameKits;
}

SaveScene::SaveScene(Span<const WorldSubsystemType> extra) noexcept : GrantPreloadScene({}, extra) {
    TestRuleProbe::UseForCooked(&rules);
}

SaveScene::~SaveScene() {
    // 끝나는 World가 부르는 함수가 시험의 지역 변수를 쓰지 않게 한다.
    recording.Reset();
    probe.hook.Reset();
    rules.hook.Reset();
    EndWorld();
    TestRuleProbe::UseForCooked(nullptr);
    CHECK(rules.liveStates == 0);
}

ObjectHandle SaveScene::Buff(StringView attribute, float amount) noexcept {
    const ObjectHandle effect = assets.Effect();
    (void)assets.Modifier(effect, attribute, AttributeOp::Add, assets.Leveled(effect, amount));
    assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    return effect;
}

ObjectHandle SaveScene::Poison() noexcept {
    const ObjectHandle effect = Buff("mana", -1.0f);
    assets.SetDuration(effect, 10.0f);
    AbilityEffect& edit = assets.Edit(effect);
    edit.period.value = 2.0f;
    edit.executeOnApply = false;
    return effect;
}

AbilityEffectSpec SaveScene::SpecFrom(ObjectHandle from, ObjectHandle effect,
                                      float level) noexcept {
    const AssetId asset = assets.Edit(effect).Id();
    const AbilityTemplateLease lease = Preload(from, asset);
    Settle();
    auto spec = world.Abilities(from).MakeEffectSpec(Ref(asset), level);
    if (!spec) {
        platform::Fatal("Test effect spec could not be made");
    }

    return Move(spec.Value());
}

AbilityEffectHandle SaveScene::Attach(ObjectHandle to, const AbilityEffectSpec& spec) noexcept {
    const auto applied = world.Abilities(to).ApplyEffect(spec);
    if (!applied || applied.Value().outcome != AbilityEffectOutcome::Attached) {
        platform::Fatal("Test effect could not be attached");
    }

    return applied.Value().effect;
}

AbilityHandle SaveScene::Grant(ObjectHandle to, ObjectHandle definition, float level,
                               const AbilityGrantOptions& options) noexcept {
    const auto given = world.Abilities(to).GiveAbility(
        Ability(assets.EditDefinition(definition).Id()), level, options);
    if (!given) {
        platform::Fatal("Test ability could not be given");
    }

    Settle();
    return given.Value();
}

void SaveScene::AddLoose(ObjectHandle to, StringView tag, uint32 count) noexcept {
    if (!world.Abilities(to).AddLooseTag(world.Tag(tag), count)) {
        platform::Fatal("Test tag could not be added");
    }
}

void SaveScene::RemoveLoose(ObjectHandle to, StringView tag, uint32 count) noexcept {
    if (!world.Abilities(to).RemoveLooseTag(world.Tag(tag), count)) {
        platform::Fatal("Test tag could not be removed");
    }
}

Array<AbilityEffectHandle> SaveScene::Effects(ObjectHandle of) noexcept {
    Array<AbilityEffectHandle> found(world.system);
    if (!world.Abilities(of).ActiveEffects(found)) {
        platform::Fatal("Test effects could not be listed");
    }

    return found;
}

Array<AbilityHandle> SaveScene::Given(ObjectHandle of) noexcept {
    Array<AbilityHandle> found(world.system);
    if (!world.Abilities(of).GivenAbilities(found)) {
        platform::Fatal("Test abilities could not be listed");
    }

    return found;
}

AbilitySaveState SaveScene::Save(ObjectHandle of, const AbilitySaveOptions& options) noexcept {
    auto saved = world.Abilities(of).SaveState(options);
    if (!saved) {
        platform::Fatal("Test ability state could not be saved");
    }

    return Move(saved.Value());
}

AbilityStateLease SaveScene::Load(const AbilitySaveState& state) noexcept {
    auto lease = world.Abilities(owner).PreloadState(state);
    if (!lease) {
        platform::Fatal("Test ability state could not be loaded");
    }

    Settle();
    if (!lease.Value().IsFinished()) {
        platform::Fatal("Test ability state did not finish loading");
    }

    return Move(lease.Value());
}

AbilityRestoreReport SaveScene::Restore(ObjectHandle to, const AbilitySaveState& state) noexcept {
    const AbilityStateLease lease = Load(state);
    const auto restored = world.Abilities(to).RestoreState(state, lease);
    if (!restored) {
        platform::Fatal("Test ability state could not be restored");
    }

    return restored.Value();
}

} // namespace rocks::ability_test
