#include <Abilities/AbilityDefinitionIssue.h>

namespace rocks {

const char* DescribeAbilityDefinitionIssue(AbilityDefinitionIssue::Kind kind) noexcept {
    using Kind = AbilityDefinitionIssue::Kind;
    switch (kind) {
    case Kind::MissingClass:
        return "no ability class is chosen";
    case Kind::UnknownClass:
        return "the ability class is not registered";
    case Kind::NotAnAbility:
        return "the class is not an ability";
    case Kind::AbstractClass:
        return "the ability class is abstract and can't be created";
    case Kind::UnknownParameter:
        return "the ability class has no field with the name of the parameter";
    case Kind::ParameterType:
        return "the field of the ability class can't take the value of the parameter";
    case Kind::ParameterObject:
        return "a parameter can't point at an object; use a soft reference to an asset";
    case Kind::UnknownTag:
        return "it uses a tag that is not in the tag dictionary";
    case Kind::MalformedTagQuery:
        return "the tag query is malformed";
    case Kind::RetriggerPerExecution:
        return "retrigger needs an ability with one object per actor";
    }

    return "unknown problem";
}

const char* AbilityDefinitionPartName(AbilityDefinitionIssue::Part part) noexcept {
    using Part = AbilityDefinitionIssue::Part;
    switch (part) {
    case Part::Ability:
        return "ability";
    case Part::Parameters:
        return "parameters";
    case Part::AbilityTags:
        return "abilityTags";
    case Part::CancelAbilities:
        return "cancelAbilities";
    case Part::BlockAbilities:
        return "blockAbilities";
    case Part::OwnedTags:
        return "ownedTags";
    case Part::Activation:
        return "activation";
    }

    return "unknown";
}

} // namespace rocks
