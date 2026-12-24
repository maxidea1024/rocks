#include "AbilityDefinitionReader.h"

#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinition.h>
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

    if (auto read = ReadActivation(source.activation, out.activation); !read) {
        return read;
    }

    return source.retrigger && source.instancing != AbilityInstancing::PerActor
               ? Add(Kind::RetriggerPerExecution, Part::Activation)
               : Result<void>::Success();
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

Result<void> AbilityDefinitionReader::ReadActivation(const tags::TagRequirements& source,
                                                     tags::ResolvedTagRequirements& out) noexcept {
    const auto unknown = out.Read(source);
    if (unknown) {
        return unknown.Value() == 0 ? Result<void>::Success()
                                    : Add(Kind::UnknownTag, Part::Activation);
    }

    return unknown.Error() == ErrorCode::InvalidArgument
               ? Add(Kind::MalformedTagQuery, Part::Activation)
               : Result<void>::Failure(unknown.Error());
}

} // namespace rocks
