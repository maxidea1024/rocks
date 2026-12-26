#include <Abilities/AbilityKitIssue.h>

namespace rocks {

const char* DescribeAbilityKitIssue(AbilityKitIssue::Kind kind) noexcept {
    using Kind = AbilityKitIssue::Kind;
    switch (kind) {
    case Kind::MissingSet:
        return "the attribute set has no class";
    case Kind::UnknownSet:
        return "the attribute set class is not registered";
    case Kind::NotAnAttributeSet:
        return "the class is not an attribute set";
    case Kind::AbstractSet:
        return "the attribute set class is abstract";
    case Kind::RepeatedSet:
        return "an earlier attribute set has the same, a base or a derived class, or shares an "
               "inherited attribute";
    case Kind::UnknownAttribute:
        return "the attribute set has no attribute with the name of an initial value";
    case Kind::InitialNotFinite:
        return "an initial value is not finite";
    case Kind::UnreadableEffect:
        return "the effect is missing or can't be read";
    case Kind::UnreadableAbility:
        return "the ability is missing or can't be read";
    case Kind::NotMainAsset:
        return "the effect or ability is not the main asset of its package";
    case Kind::LevelNotFinite:
        return "the level is not finite";
    case Kind::UnknownTag:
        return "the tag dictionary has no such input tag";
    }

    return "unknown problem";
}

const char* AbilityKitPartName(AbilityKitIssue::Part part) noexcept {
    using Part = AbilityKitIssue::Part;
    switch (part) {
    case Part::AttributeSet:
        return "attribute set";
    case Part::Effect:
        return "effect";
    case Part::Ability:
        return "ability";
    }

    return "unknown part";
}

} // namespace rocks
