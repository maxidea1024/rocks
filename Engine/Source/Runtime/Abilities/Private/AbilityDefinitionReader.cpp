#include "AbilityDefinitionReader.h"

#include "AbilityEffectReader.h"
#include "BrokenAssetReference.h"

#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBagTypes.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBagObjectLink.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>

namespace rocks {

Result<void> AbilityDefinitionReader::Add(Kind kind, Part part, uint32 item) noexcept {
    const AbilityDefinitionIssue issue{kind, part, item};
    return issues_.TryPushBack(issue);
}

Result<void> AbilityDefinitionReader::Read(ObjectHandle definition,
                                           AbilityDefinitionTemplate& out) noexcept {
    auto borrowed = assets_.Resolve<AbilityDefinition>(access_, definition);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const AbilityDefinition& source = *data.Value();
    out.asset = source.Id();
    out.instancing = source.instancing;
    out.inputStart = source.inputStart;
    out.retrigger = source.retrigger;
    out.passive = source.passive;
    if (auto read = ReadBehavior(source, out); !read) {
        return read;
    }

    if (auto read = ReadTags(source.abilityTags, Part::AbilityTags, out.abilityTags); !read) {
        return read;
    }

    if (auto read = ReadTags(source.cancelAbilities, Part::CancelAbilities, out.cancelAbilities);
        !read) {
        return read;
    }

    if (auto read = ReadTags(source.blockAbilities, Part::BlockAbilities, out.blockAbilities);
        !read) {
        return read;
    }

    if (auto read = ReadTags(source.ownedTags, Part::OwnedTags, out.ownedTags); !read) {
        return read;
    }

    if (auto read = ReadTags(source.extraCues, Part::ExtraCues, out.extraCues); !read) {
        return read;
    }

    if (auto read = ReadRequirements(source.activation, Part::Activation, out.activation); !read) {
        return read;
    }

    if (auto read = ReadRequirements(source.source, Part::Source, out.source); !read) {
        return read;
    }

    if (auto read = ReadRequirements(source.target, Part::Target, out.target); !read) {
        return read;
    }

    if (auto read = ReadTriggers(source, out); !read) {
        return read;
    }

    if (source.retrigger && source.instancing != AbilityInstancing::PerActor) {
        if (auto added = Add(Kind::RetriggerPerExecution, Part::Activation); !added) {
            return added;
        }
    }

    if (auto read = ReadEffects(source, out); !read) {
        return read;
    }

    if (auto read = ReadCost(source, out); !read) {
        return read;
    }

    return ReadCooldown(source, out);
}

Result<void> AbilityDefinitionReader::ReadBehavior(const AbilityDefinition& source,
                                                   AbilityDefinitionTemplate& out) noexcept {
    if (source.ability.IsNull()) {
        return Add(Kind::MissingClass, Part::Ability);
    }

    auto type = assets_.Types().AcquireDerivedClass(source.ability.Id(), TypeIdOf<Ability>());
    if (!type) {
        switch (type.Error()) {
        case ErrorCode::NotFound:
            return Add(Kind::UnknownClass, Part::Ability);
        case ErrorCode::InvalidArgument:
            return Add(Kind::NotAnAbility, Part::Ability);
        default:
            return Result<void>::Failure(type.Error());
        }
    }

    out.ability = source.ability.Id();
    if (HasFlag(type.Value().Schema().flags, TypeFlags::Abstract)) {
        if (auto added = Add(Kind::AbstractClass, Part::Ability); !added) {
            return added;
        }
    }

    if (auto checked = CheckParameters(source, type.Value()); !checked) {
        return checked;
    }

    auto copied = source.parameters.TryClone(allocator_);
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    out.parameters = Move(copied.Value());
    return Result<void>::Success();
}

Result<void> AbilityDefinitionReader::CheckParameters(const AbilityDefinition& source,
                                                      const TypeLease& type) noexcept {
    const Span<const PropertyBagPropertyDesc> descs = source.parameters.Descs();
    for (usize index = 0; index < descs.Size(); ++index) {
        const PropertyBagPropertyDesc& desc = descs[index];
        const uint32 item = static_cast<uint32>(index);
        Optional<Kind> problem;
        if (desc.valueType == PropertyBagPropertyType::Object ||
            desc.keyType == PropertyBagPropertyType::Object) {
            problem = Kind::ParameterObject;
        } else {
            const auto link =
                PropertyBagObjectLink::ToObject(assets_, access_, type, source.parameters, desc);
            switch (link.Error()) {
            case ErrorCode::None:
                break;
            case ErrorCode::NotFound:
                problem = Kind::UnknownParameter;
                break;
            case ErrorCode::TypeMismatch:
            case ErrorCode::Unsupported:
                problem = Kind::ParameterType;
                break;
            default:
                return Result<void>::Failure(link.Error());
            }
        }

        if (problem.HasValue()) {
            if (auto added = Add(problem.Value(), Part::Parameters, item); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityDefinitionReader::ReadTags(const tags::TagSet& source, Part part,
                                               tags::TagIdSet& out) noexcept {
    const auto unknown = tags::TryToTagIdSet(dictionary_, source, out);
    if (!unknown) {
        return Result<void>::Failure(unknown.Error());
    }

    return unknown.Value() == 0 ? Result<void>::Success() : Add(Kind::UnknownTag, part);
}

Result<Optional<uint32>> AbilityDefinitionReader::ReadEffect(ObjectHandle effect, Part part,
                                                             uint32 item,
                                                             AbilityEffectTemplate& out) noexcept {
    using Found = Result<Optional<uint32>>;
    const auto refuse = [&](Kind kind) noexcept {
        auto added = Add(kind, part, item);
        return added ? Found::Success({}) : Found::Failure(added.Error());
    };
    if (effect.IsNull()) {
        return refuse(Kind::UnreadableEffect);
    }

    Array<AbilityEffectIssue> discarded(allocator_);
    if (auto read = AbilityEffectReader(assets_, access_, dictionary_, allocator_, discarded)
                        .Read(effect, out);
        !read) {
        const ErrorCode error = read.Error();
        return detail::IsBrokenReference(error) ? refuse(Kind::UnreadableEffect)
                                                : Found::Failure(error);
    }

    if (out.asset == AssetId{}) {
        return refuse(Kind::NotMainAsset);
    }

    const uint32 place = static_cast<uint32>(linked_.Size());
    if (auto added = linked_.TryPushBack(effect); !added) {
        return Found::Failure(added.Error());
    }

    return Found::Success(Optional<uint32>(place));
}

Result<void> AbilityDefinitionReader::ReadEffects(const AbilityDefinition& source,
                                                  AbilityDefinitionTemplate& out) noexcept {
    for (usize index = 0; index < source.effects.Size(); ++index) {
        const AbilityEffectEntry& entry = source.effects[index];
        const uint32 item = static_cast<uint32>(index);
        if (entry.name.IsNone()) {
            if (auto added = Add(Kind::MissingEffectName, Part::Effects, item); !added) {
                return added;
            }
        }

        bool repeated = false;
        for (usize earlier = 0; earlier < index && !entry.name.IsNone(); ++earlier) {
            repeated = repeated || source.effects[earlier].name == entry.name;
        }

        if (repeated) {
            if (auto added = Add(Kind::RepeatedEffectName, Part::Effects, item); !added) {
                return added;
            }
        }

        AbilityEffectTemplate data(dictionary_, allocator_);
        const auto place = ReadEffect(entry.effect.Handle(), Part::Effects, item, data);
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        if (place.Value().HasValue()) {
            if (auto added = out.effects.TryPushBack({entry.name, place.Value().Value()}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityDefinitionReader::ReadCost(const AbilityDefinition& source,
                                               AbilityDefinitionTemplate& out) noexcept {
    if (source.cost.Handle().IsNull()) {
        return Result<void>::Success();
    }

    AbilityEffectTemplate data(dictionary_, allocator_);
    auto place = ReadEffect(source.cost.Handle(), Part::Cost, 0, data);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    if (!place.Value().HasValue()) {
        return Result<void>::Success();
    }

    out.cost = place.Value();
    if (!data.IsInstant()) {
        if (auto added = Add(Kind::LastingCost, Part::Cost); !added) {
            return added;
        }
    }

    for (usize index = 0; index < data.modifiers.Size(); ++index) {
        if (data.modifiers[index].op != AttributeOp::Add) {
            if (auto added = Add(Kind::CostOperation, Part::Cost, static_cast<uint32>(index));
                !added) {
                return added;
            }
        }
    }

    for (usize index = 0; index < data.executions.Size(); ++index) {
        // 효과를 잇기만 하는 항목은 수치를 바꾸지 않는다.
        if (data.executions[index].execution) {
            if (auto added = Add(Kind::CostExecution, Part::Cost, static_cast<uint32>(index));
                !added) {
                return added;
            }
        }
    }

    return data.chance.HasValue() ? Add(Kind::UncertainEffect, Part::Cost)
                                  : Result<void>::Success();
}

Result<void> AbilityDefinitionReader::ReadCooldown(const AbilityDefinition& source,
                                                   AbilityDefinitionTemplate& out) noexcept {
    if (auto read = ReadTags(source.cooldownTags, Part::CooldownTags, out.cooldownBlocks); !read) {
        return read;
    }

    if (source.cooldown.Handle().IsNull()) {
        return source.cooldownTags.tags.IsEmpty()
                   ? Result<void>::Success()
                   : Add(Kind::CooldownTagsWithoutEffect, Part::CooldownTags);
    }

    AbilityEffectTemplate data(dictionary_, allocator_);
    auto place = ReadEffect(source.cooldown.Handle(), Part::Cooldown, 0, data);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    if (!place.Value().HasValue()) {
        return Result<void>::Success();
    }

    out.cooldown = place.Value();
    // 지금은 cooldownTags만 들어 있다.
    for (const tags::TagId tag : out.cooldownBlocks.Tags()) {
        if (!data.grantedTags.HasExact(tag)) {
            if (auto added = out.cooldownTags.TryAdd(tag); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    for (const tags::TagId tag : data.grantedTags.Tags()) {
        if (auto added = out.cooldownBlocks.TryAdd(tag); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (data.IsInstant()) {
        if (auto added = Add(Kind::InstantCooldown, Part::Cooldown); !added) {
            return added;
        }
    }

    if (out.cooldownBlocks.IsEmpty()) {
        if (auto added = Add(Kind::CooldownWithoutTags, Part::Cooldown); !added) {
            return added;
        }
    }

    if (data.stacking != EffectStacking::None && !out.cooldownTags.IsEmpty()) {
        if (auto added = Add(Kind::StackingCooldownTags, Part::CooldownTags); !added) {
            return added;
        }
    }

    return data.chance.HasValue() ? Add(Kind::UncertainEffect, Part::Cooldown)
                                  : Result<void>::Success();
}

Result<void>
AbilityDefinitionReader::ReadRequirements(const tags::TagRequirements& source, Part part,
                                          tags::ResolvedTagRequirements& out) noexcept {
    const auto unknown = out.Read(source);
    if (unknown) {
        return unknown.Value() == 0 ? Result<void>::Success() : Add(Kind::UnknownTag, part);
    }

    return unknown.Error() == ErrorCode::InvalidArgument ? Add(Kind::MalformedTagQuery, part)
                                                         : Result<void>::Failure(unknown.Error());
}

Result<void> AbilityDefinitionReader::ReadTriggers(const AbilityDefinition& source,
                                                   AbilityDefinitionTemplate& out) noexcept {
    for (usize index = 0; index < source.triggers.Size(); ++index) {
        const AbilityTrigger& entry = source.triggers[index];
        const uint32 item = static_cast<uint32>(index);
        const tags::TagId tag = tags::Resolve(dictionary_, entry.tag);
        if (!tag.IsValid()) {
            const Kind kind = entry.tag == tags::Tag{} ? Kind::MissingTriggerTag : Kind::UnknownTag;
            if (auto added = Add(kind, Part::Triggers, item); !added) {
                return added;
            }

            continue;
        }

        const bool hearsOwner = entry.kind != AbilityTriggerKind::Event;
        bool repeated = false;
        for (const AbilityDefinitionTemplate::Trigger& earlier : out.triggers) {
            const bool related =
                dictionary_.Matches(earlier.tag, tag) || dictionary_.Matches(tag, earlier.tag);
            const bool bothHearOwner = hearsOwner && earlier.kind != AbilityTriggerKind::Event;
            repeated = repeated || earlier.tag == tag || (related && bothHearOwner);
        }

        if (repeated) {
            if (auto added = Add(Kind::RepeatedTrigger, Part::Triggers, item); !added) {
                return added;
            }
        }

        bool holds = false;
        for (const tags::TagId owned : out.ownedTags.Tags()) {
            holds = holds || dictionary_.Matches(owned, tag);
        }

        if (holds && hearsOwner) {
            if (auto added = Add(Kind::TriggerHoldsItself, Part::Triggers, item); !added) {
                return added;
            }
        }

        bool blocks = false;
        for (const tags::TagId ignored : out.activation.Ignored().Tags()) {
            blocks = blocks || dictionary_.Matches(tag, ignored);
        }

        if (blocks && hearsOwner) {
            if (auto added = Add(Kind::TriggerBlocksItself, Part::Triggers, item); !added) {
                return added;
            }
        }

        if (source.passive && entry.kind == AbilityTriggerKind::TagPresent) {
            if (auto added = Add(Kind::PassiveWhilePresent, Part::Triggers, item); !added) {
                return added;
            }
        }

        if (auto added = out.triggers.TryPushBack({entry.kind, tag}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
