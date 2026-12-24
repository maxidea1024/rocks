#include <Abilities/AbilityInputIssue.h>

namespace rocks {

const char* DescribeAbilityInputIssue(AbilityInputIssue::Kind kind) noexcept {
    using Kind = AbilityInputIssue::Kind;
    switch (kind) {
    case Kind::UnreadableAction:
        return "the input action is missing or can't be read";
    case Kind::ActionWithoutId:
        return "the input action has no id";
    case Kind::MissingTag:
        return "the entry has no tag";
    case Kind::UnknownTag:
        return "the tag dictionary has no such tag";
    case Kind::RepeatedEntry:
        return "an earlier entry has the same action and tag";
    }

    return "unknown problem";
}

} // namespace rocks
