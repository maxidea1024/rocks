#include <Abilities/TagEffectIssue.h>

namespace rocks {

const char* DescribeTagEffectIssue(TagEffectIssue::Kind kind) noexcept {
    using Kind = TagEffectIssue::Kind;
    switch (kind) {
    case Kind::UnreadableEntry:
        return "the entry is missing or can't be read";
    case Kind::MissingTag:
        return "the entry has no tag";
    case Kind::UnknownTag:
        return "the tag dictionary has no such tag";
    case Kind::RelatedTags:
        return "one of the two tags contains the other";
    case Kind::MissingEffect:
        return "the entry has no effect";
    case Kind::EffectWithoutTag:
        return "an effect is chosen for a tag that is not set";
    case Kind::UnreadableEffect:
        return "an effect is missing or can't be read";
    case Kind::NotMainAsset:
        return "an effect is not the main asset of a package";
    case Kind::InstantEffect:
        return "an instant effect can't be taken away again";
    case Kind::EffectGrantsItsTag:
        return "an effect grants, or shows with a cue, a tag that the entry counts";
    }

    return "unknown problem";
}

} // namespace rocks
