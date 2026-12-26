#include <Abilities/AbilityEffectIssue.h>

namespace rocks {

const char* DescribeAbilityEffectIssue(AbilityEffectIssue::Kind kind) noexcept {
    using Kind = AbilityEffectIssue::Kind;
    switch (kind) {
    case Kind::Unreadable:
        return "it is empty or can't be read";
    case Kind::NotMainAsset:
        return "it is not the main asset of a package";
    case Kind::MissingDuration:
        return "a timed effect needs a duration";
    case Kind::TooShort:
        return "the time is shorter than one millisecond";
    case Kind::InstantPeriod:
        return "an instant effect can't have a period";
    case Kind::InstantStacking:
        return "an instant effect can't stack";
    case Kind::ClearWithoutDeny:
        return "clearOnOverflow does nothing without denyOverflow";
    case Kind::OverflowWithoutLimit:
        return "overflow settings do nothing without a stack limit";
    case Kind::OverflowIntoItself:
        return "the effect overflows into itself";
    case Kind::MissingMagnitude:
        return "the modifier has no magnitude";
    case Kind::InvalidChannel:
        return "the channel must be 0 to 9";
    case Kind::MissingAttribute:
        return "no attribute is chosen";
    case Kind::UnknownAttributeSet:
        return "the attribute set class is not registered";
    case Kind::NotAttributeSet:
        return "the class is not an attribute set";
    case Kind::UnknownAttribute:
        return "the attribute set has no such attribute";
    case Kind::UnknownTag:
        return "it uses a tag that is not in the tag dictionary";
    case Kind::MalformedTagQuery:
        return "the tag query is malformed";
    case Kind::MissingCurveTable:
        return "a curve row is chosen without a curve table";
    case Kind::MissingCurveRow:
        return "the curve table has no such row";
    case Kind::NotFinite:
        return "a number is not finite";
    case Kind::MissingCallerKey:
        return "a set-by-caller magnitude needs a tag or a name";
    case Kind::DuplicateRule:
        return "the effect already has a rule of this class";
    case Kind::InstantRule:
        return "an instant effect can't have a rule that needs a lasting effect";
    case Kind::EmptyQuery:
        return "the query is empty and selects no effect";
    case Kind::PeriodicRemoveOther:
        return "a periodic effect can't remove other effects; use ongoing tag conditions";
    case Kind::InstantLink:
        return "an effect can't end together with an instant effect";
    case Kind::LinkIntoItself:
        return "the effect applies itself again each time it is applied";
    case Kind::RuleBreaksItself:
        return "the tags the effect grants break its own tag conditions";
    case Kind::RuleRejected:
        return "the rule rejects its data";
    case Kind::NoRuntimeRule:
        return "the class makes no runtime object";
    case Kind::MissingCalculation:
        return "no calculation is chosen";
    case Kind::EmptyExecution:
        return "the execution has neither a calculation nor linked effects";
    case Kind::ExecutionNeverRuns:
        return "only an instant or periodic effect runs executions";
    case Kind::UncapturedAttribute:
        return "the execution doesn't capture this attribute from this side";
    case Kind::MissingCueTag:
        return "the cue has no tag";
    case Kind::InvalidCueLevels:
        return "the cue's highest level is below its lowest level";
    case Kind::DuplicateAbility:
        return "the rule gives the same ability twice";
    case Kind::EmptyCancel:
        return "no tags are chosen; to cancel every ability, choose the root of the ability tags";
    case Kind::CancelNeverRuns:
        return "only an instant or periodic effect can cancel abilities when it executes";
    }

    return "unknown problem";
}

const char* DescribeAbilityEffectIssue(const AbilityEffectIssue& issue) noexcept {
    return issue.problem != nullptr ? issue.problem : DescribeAbilityEffectIssue(issue.kind);
}

const char* AbilityEffectPartName(AbilityEffectIssue::Part part) noexcept {
    using Part = AbilityEffectIssue::Part;
    switch (part) {
    case Part::Effect:
        return "effect";
    case Part::Duration:
        return "duration";
    case Part::MaxDuration:
        return "maximum duration";
    case Part::Period:
        return "period";
    case Part::Modifier:
        return "modifier";
    case Part::OverflowEffect:
        return "overflow effect";
    case Part::Rule:
        return "rule";
    case Part::Execution:
        return "execution";
    case Part::Cue:
        return "cue";
    }

    return "unknown part";
}

} // namespace rocks
