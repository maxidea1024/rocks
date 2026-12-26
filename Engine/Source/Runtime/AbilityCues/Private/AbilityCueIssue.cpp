#include <AbilityCues/AbilityCueIssue.h>

namespace rocks {

const char* DescribeAbilityCueIssue(AbilityCueIssue::Kind kind) noexcept {
    switch (kind) {
    case AbilityCueIssue::Kind::MissingTag:
        return "the cue has no tag";
    case AbilityCueIssue::Kind::UnknownTag:
        return "the tag of the cue is not in the tag dictionary";
    case AbilityCueIssue::Kind::BadChance:
        return "the chance is not between 0 and 1";
    case AbilityCueIssue::Kind::BadSurface:
        return "the condition names a surface type above 62";
    case AbilityCueIssue::Kind::UnknownConditionTag:
        return "the condition uses a tag that is not in the tag dictionary";
    case AbilityCueIssue::Kind::MalformedTagQuery:
        return "the tag query of the condition is malformed";
    case AbilityCueIssue::Kind::BadPlacement:
        return "the rotation or scale of the placement is not finite";
    case AbilityCueIssue::Kind::UnreadableElement:
        return "the element is empty or cannot be read";
    case AbilityCueIssue::Kind::ElementRejected:
        return "the element cannot be used";
    case AbilityCueIssue::Kind::UnknownActorClass:
        return "the class of the cue actor does not exist";
    case AbilityCueIssue::Kind::NotACueActor:
        return "the class of the cue actor does not derive from AbilityCueActor";
    case AbilityCueIssue::Kind::AbstractActorClass:
        return "the class of the cue actor is abstract";
    case AbilityCueIssue::Kind::BadActorTime:
        return "a time of the cue actor is not between 0 and 60000 milliseconds";
    case AbilityCueIssue::Kind::TooManyPreallocated:
        return "more than 64 cue actors are made ahead";
    }

    return "unknown issue";
}

const char* DescribeAbilityCueList(const Optional<AbilityCueList>& list) noexcept {
    if (!list) {
        return "asset";
    }

    switch (list.Value()) {
    case AbilityCueList::Started:
        return "started";
    case AbilityCueList::Loop:
        return "loop";
    case AbilityCueList::Executed:
        return "executed";
    case AbilityCueList::Removed:
        return "removed";
    }

    return "unknown list";
}

} // namespace rocks
