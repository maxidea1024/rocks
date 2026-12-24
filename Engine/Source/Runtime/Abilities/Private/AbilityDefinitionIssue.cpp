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
    case Kind::UnreadableEffect:
        return "the effect is empty or can't be read";
    case Kind::NotMainAsset:
        return "the effect is not the main asset of its package";
    case Kind::MissingEffectName:
        return "the effect has no name";
    case Kind::RepeatedEffectName:
        return "another effect has the same name";
    case Kind::LastingCost:
        return "a cost must be an instant effect";
    case Kind::CostOperation:
        return "a cost can only add to attributes";
    case Kind::CostExecution:
        return "a cost can't have an execution, because it can't be checked before it is paid";
    case Kind::InstantCooldown:
        return "a cooldown can't be an instant effect";
    case Kind::CooldownWithoutTags:
        return "the cooldown gives no tag, so it would never block the ability";
    case Kind::CooldownTagsWithoutEffect:
        return "cooldownTags are used only with a cooldown effect";
    case Kind::StackingCooldownTags:
        return "a stacking cooldown can't get tags from the ability, because the stack of another "
               "ability would replace them; grant the tags in the effect";
    case Kind::UncertainEffect:
        return "a cost or a cooldown can't have a chance rule";
    case Kind::MissingTriggerTag:
        return "the trigger has no tag";
    case Kind::RepeatedTrigger:
        return "another trigger already hears this tag, a parent of it or a child of it";
    case Kind::TriggerHoldsItself:
        return "ownedTags has the tag of this trigger, so the ability would start itself again or "
               "never end";
    case Kind::TriggerBlocksItself:
        return "activation.ignored has the tag of this trigger, so the trigger could never start "
               "the ability";
    case Kind::PassiveWhilePresent:
        return "a passive ability can't also run only while its owner has a tag";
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
    case Part::Source:
        return "source";
    case Part::Target:
        return "target";
    case Part::Triggers:
        return "triggers";
    case Part::Effects:
        return "effects";
    case Part::Cost:
        return "cost";
    case Part::Cooldown:
        return "cooldown";
    case Part::CooldownTags:
        return "cooldownTags";
    case Part::ExtraCues:
        return "extraCues";
    }

    return "unknown";
}

} // namespace rocks
