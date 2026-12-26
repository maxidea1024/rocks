#include "AbilityEffectTestSupport.h"

#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <AbilitiesTestFixtures/TestAbility.generated.h>
#include <AbilitiesTestFixtures/TestAbility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ConstructionContext.h>
#include <Tags/Tests/TagsTestSupport.h>

// EffectScene의 정의다. 모듈 생성 헤더는 번역 단위만 include한다
// (Docs/Design/ReflectionGeneratedSources.ko.md 8절).
namespace rocks::ability_test {

namespace {

constexpr usize EffectReportBytes = 256;
constexpr float LowLevel = 1.0f;
constexpr float HighLevel = 3.0f;

constexpr StringView EffectTagText =
    R"({ tags: [ { name: "State.Stunned.Long" }, { name: "State.Rooted" }, { name: "Team" },
        { name: "Ability.Attack.Heavy" }, { name: "Ability.Attack.Light" },
        { name: "Ability.Dash" }, { name: "Input.Primary" }, { name: "Input.Dash" } ] })";

} // namespace

EffectScene::EffectScene(const tags::TagDictionary* shared, PackageKind kind,
                         NamePool* names) noexcept
    : env(names), memory(env.allocator), ownDictionary(env.allocator),
      dictionary(shared != nullptr ? *shared : ownDictionary), assets(*env.source),
      access(assets.OwnerAccess()), packageKind(kind), packages(env.allocator) {
    StringBuilder<EffectReportBytes> report(env.allocator);
    if (!env.Ready() || !generated::AbilitiesTestFixtures::RegisterModuleTypes(env.modules) ||
        (shared == nullptr &&
         !tags::tagstest::TryBuildFromText(env.allocator, EffectTagText, ownDictionary, report))) {
        platform::Fatal("The effect test scene could not be prepared");
    }
}

ObjectHandle EffectScene::Representative(TypeId type) noexcept {
    ConstructionContext transaction(assets, access);
    auto package = NewPackage(transaction, asset_test::FixedId(FirstPackage + packages.Size() + 1),
                              packageKind);
    if (!package) {
        platform::Fatal("Test package could not be made");
    }

    auto asset = NewRepresentativeAsset(transaction, package.Value(), type);
    if (!asset) {
        platform::Fatal("Test asset could not be made");
    }

    auto root = transaction.Commit();
    if (!root || !packages.TryPushBack(Move(root.Value()))) {
        platform::Fatal("Test package could not be kept");
    }

    return asset.Value();
}

ObjectHandle EffectScene::Table(StringView row, float low, float high) noexcept {
    const ObjectHandle table = Representative(TypeIdOf<CurveTableAsset>());
    auto added = Get<CurveTableAsset>(table).TryAddPlainRow(Text(row));
    if (!added || !added.Value()->TryAddKey(LowLevel, low) ||
        !added.Value()->TryAddKey(HighLevel, high)) {
        platform::Fatal("Test curve row could not be made");
    }

    return table;
}

ObjectHandle EffectScene::TangentTable(StringView row, float low, float high) noexcept {
    const ObjectHandle table = Representative(TypeIdOf<CurveTableAsset>());
    auto added = Get<CurveTableAsset>(table).TryAddTangentRow(Text(row));
    if (!added || !added.Value()->TryAddKey(LowLevel, low) ||
        !added.Value()->TryAddKey(HighLevel, high)) {
        platform::Fatal("Test curve row could not be made");
    }

    return table;
}

ObjectHandle EffectScene::Definition() noexcept {
    const ObjectHandle made = Representative(TypeIdOf<AbilityDefinition>());
    EditDefinition(made).ability = ClassRef<Ability>::Of<abilities_fixture::TestAbility>();
    return made;
}

PropertyBag& EffectScene::AddParameter(ObjectHandle definition, StringView name,
                                       PropertyBagPropertyType type, TypeId valueType) noexcept {
    PropertyBag& parameters = EditDefinition(definition).parameters;
    PropertyBagPropertyDesc desc(env.allocator);
    desc.valueType = type;
    desc.valueTypeId = valueType;
    if (!desc.name.TryAssign(name) ||
        !parameters.AddProperties(assets.Types(), env.allocator,
                                  Span<const PropertyBagPropertyDesc>(&desc, 1))) {
        platform::Fatal("Test ability parameter could not be added");
    }

    return parameters;
}

void EffectScene::AddInput(ObjectHandle map, ObjectHandle action, StringView tag) noexcept {
    const bool added =
        asset_test::WithBorrow<AbilityInputMap>(assets, map, [&](AbilityInputMap& data) noexcept {
            const auto index = assets.AddElement(access, map, data.entries);
            if (!index) {
                return false;
            }

            AbilityInputEntry& entry = data.entries[index.Value()];
            entry.inputTag = Tag(tag);
            return assets
                .SetElementReference(access, map, data.entries, index.Value(), entry.action, action)
                .IsOk();
        });
    if (!added) {
        platform::Fatal("Test ability input could not be added");
    }
}

AttributeSetEntry& EffectScene::AddKitSet(ObjectHandle kit, TypeId set) noexcept {
    auto entry = Get<AbilityKit>(kit).attributeSets.TryEmplaceBack(env.allocator);
    if (!entry) {
        platform::Fatal("Test attribute set could not be added");
    }

    entry.Value()->set = ClassRef<AttributeSet>(set);
    return *entry.Value();
}

void EffectScene::AddInitial(AttributeSetEntry& entry, StringView attribute, float value) noexcept {
    if (!entry.initial.TryPushBack(AttributeInitial{Text(attribute), value})) {
        platform::Fatal("Test attribute value could not be added");
    }
}

void EffectScene::AddKitEffect(ObjectHandle kit, ObjectHandle effect, float level) noexcept {
    const bool added =
        asset_test::WithBorrow<AbilityKit>(assets, kit, [&](AbilityKit& data) noexcept {
            const auto index = assets.AddElement(access, kit, data.effects);
            if (!index) {
                return false;
            }

            AbilityKitEffect& entry = data.effects[index.Value()];
            entry.level = level;
            return assets
                .SetElementReference(access, kit, data.effects, index.Value(), entry.effect, effect)
                .IsOk();
        });
    if (!added) {
        platform::Fatal("Test kit effect could not be added");
    }
}

void EffectScene::AddKitAbility(ObjectHandle kit, ObjectHandle ability, float level,
                                StringView inputTag) noexcept {
    const bool added =
        asset_test::WithBorrow<AbilityKit>(assets, kit, [&](AbilityKit& data) noexcept {
            const auto index = assets.AddElement(access, kit, data.abilities);
            if (!index) {
                return false;
            }

            AbilityKitAbility& entry = data.abilities[index.Value()];
            entry.level = level;
            entry.inputTag = Tag(inputTag);
            return assets
                .SetElementReference(access, kit, data.abilities, index.Value(), entry.ability,
                                     ability)
                .IsOk();
        });
    if (!added) {
        platform::Fatal("Test kit ability could not be added");
    }
}

Array<AbilityKitIssue> EffectScene::KitIssues(ObjectHandle kit) noexcept {
    Array<AbilityKitIssue> issues(env.allocator);
    if (!ValidateAbilityKit(assets, access, kit, dictionary, issues)) {
        platform::Fatal("Test ability kit could not be checked");
    }

    return issues;
}

Array<AbilityInputIssue> EffectScene::InputIssues(ObjectHandle map) noexcept {
    Array<AbilityInputIssue> issues(env.allocator);
    if (!ValidateAbilityInputMap(assets, access, map, dictionary, issues)) {
        platform::Fatal("Test ability input map could not be checked");
    }

    return issues;
}

Array<AbilityDefinitionIssue> EffectScene::DefinitionIssues(ObjectHandle definition) noexcept {
    Array<AbilityDefinitionIssue> issues(env.allocator);
    if (!ValidateAbilityDefinition(assets, access, definition, dictionary, issues)) {
        platform::Fatal("Test ability definition could not be checked");
    }

    return issues;
}

void EffectScene::AddEffect(ObjectHandle definition, StringView name,
                            ObjectHandle effect) noexcept {
    const bool added = asset_test::WithBorrow<AbilityDefinition>(
        assets, definition, [&](AbilityDefinition& data) noexcept {
            const auto index = assets.AddElement(access, definition, data.effects);
            if (!index) {
                return false;
            }

            AbilityEffectEntry& entry = data.effects[index.Value()];
            entry.name = name.IsEmpty() ? Name{} : Text(name);
            return assets
                .SetElementReference(access, definition, data.effects, index.Value(), entry.effect,
                                     effect)
                .IsOk();
        });
    if (!added) {
        platform::Fatal("Test ability effect could not be added");
    }
}

TagEffectEntry& EffectScene::AddTagEntry(ObjectHandle table, StringView tag, ObjectHandle effect,
                                         StringView opposingTag,
                                         ObjectHandle opposingEffect) noexcept {
    const ObjectHandle made = Sub<TagEffectEntry>(table);
    TagEffectEntry& entry = Get<TagEffectEntry>(made);
    entry.tag = Tag(tag);
    entry.opposingTag = Tag(opposingTag);
    if (!effect.IsNull()) {
        Append<TagEffectEntry>(made, entry.effects, effect);
    }

    if (!opposingEffect.IsNull()) {
        Append<TagEffectEntry>(made, entry.opposingEffects, opposingEffect);
    }

    Append<TagEffectTable>(table, Get<TagEffectTable>(table).entries, made);
    return entry;
}

tags::Tag EffectScene::Tag(StringView name) const noexcept {
    return name.IsEmpty() ? tags::Tag{} : tags::Tag{dictionary.IdOf(dictionary.Find(name))};
}

Array<TagEffectIssue> EffectScene::TableIssues(ObjectHandle table) noexcept {
    Array<TagEffectIssue> issues(env.allocator);
    if (!ValidateTagEffectTable(assets, access, table, dictionary, issues)) {
        platform::Fatal("Test tag effect table could not be checked");
    }

    return issues;
}

Name EffectScene::Text(StringView text) noexcept {
    auto name = assets.Names()->TryIntern(text);
    if (!name) {
        platform::Fatal("Test name could not be made");
    }

    return name.Value();
}

AttributeRef EffectScene::Vital(StringView attribute) noexcept {
    AttributeRef ref;
    ref.set = ClassRef<AttributeSet>::Of<TestVitalsSet>();
    ref.attribute = Text(attribute);
    return ref;
}

ObjectHandle EffectScene::Leveled(ObjectHandle effect, float value) noexcept {
    const ObjectHandle made = Sub<LeveledMagnitude>(effect);
    Get<LeveledMagnitude>(made).magnitude.value = value;
    return made;
}

ObjectHandle EffectScene::FromAttribute(ObjectHandle effect, StringView attribute,
                                        AttributeCaptureSide side, bool snapshot) noexcept {
    const ObjectHandle made = Sub<AttributeMagnitude>(effect);
    AttributeMagnitude& magnitude = Get<AttributeMagnitude>(made);
    magnitude.attribute = Vital(attribute);
    magnitude.side = side;
    magnitude.snapshot = snapshot;
    return made;
}

ObjectHandle EffectScene::Modifier(ObjectHandle effect, StringView attribute, AttributeOp op,
                                   ObjectHandle magnitude) noexcept {
    const ObjectHandle made = Sub<EffectModifier>(effect);
    EffectModifier& modifier = Get<EffectModifier>(made);
    modifier.attribute = Vital(attribute);
    modifier.op = op;
    Link<EffectModifier>(made, modifier.magnitude,
                         magnitude.IsNull() ? Leveled(effect, 1.0f) : magnitude);
    Append<AbilityEffect>(effect, Edit(effect).modifiers, made);
    return made;
}

void EffectScene::SetDuration(ObjectHandle effect, float seconds) noexcept {
    AbilityEffect& data = Edit(effect);
    data.durationPolicy = EffectDurationPolicy::Timed;
    Link<AbilityEffect>(effect, data.duration, Leveled(effect, seconds));
}

void EffectScene::AddTag(tags::TagSet& out, StringView name) noexcept {
    const tags::TagId found = dictionary.Find(name);
    if (!found.IsValid() || !out.tags.TryPushBack(tags::Tag{dictionary.IdOf(found)})) {
        platform::Fatal("Test tag could not be added");
    }
}

Array<AbilityEffectIssue> EffectScene::Issues(ObjectHandle effect) noexcept {
    Array<AbilityEffectIssue> issues(env.allocator);
    if (!ValidateAbilityEffect(assets, access, effect, dictionary, issues)) {
        platform::Fatal("Test effect could not be checked");
    }

    return issues;
}

SharedPtr<const AbilityTemplateSet> EffectScene::Built(ObjectHandle effect) noexcept {
    auto made = Build(effect);
    if (!made) {
        platform::Fatal("Test effect template could not be built");
    }

    return Move(made.Value());
}

void EffectScene::Discard(ObjectHandle handle) noexcept {
    if (!assets.Discard(access, handle)) {
        platform::Fatal("Test asset object could not be discarded");
    }
}

EffectQuery& EffectScene::AddQuery(Array<EffectQuery>& queries) noexcept {
    auto added = queries.TryEmplaceBack(env.allocator);
    if (!added) {
        platform::Fatal("Test effect query could not be added");
    }

    return *added.Value();
}

EffectLink& EffectScene::AddLink(EffectAdditional& rule, ObjectHandle effect) noexcept {
    const ObjectHandle made = Sub<EffectLink>(rule.Handle());
    EffectLink& link = Get<EffectLink>(made);
    Link<EffectLink>(made, link.effect, effect);
    Append<EffectAdditional>(rule.Handle(), rule.onApplied, made);
    return link;
}

} // namespace rocks::ability_test
