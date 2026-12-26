#include <Abilities/AbilityFailure.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionary.h>

namespace rocks {

namespace {

ROCKS_DEFINE_TAG(AbilityFailNotReady, "Ability.ActivateFail.NotReady");
ROCKS_DEFINE_TAG(AbilityFailNoAvatar, "Ability.ActivateFail.NoAvatar");
ROCKS_DEFINE_TAG(AbilityFailInhibited, "Ability.ActivateFail.Inhibited");
ROCKS_DEFINE_TAG(AbilityFailAlreadyActive, "Ability.ActivateFail.AlreadyActive");
ROCKS_DEFINE_TAG(AbilityFailCooldown, "Ability.ActivateFail.Cooldown");
ROCKS_DEFINE_TAG(AbilityFailCost, "Ability.ActivateFail.Cost");
ROCKS_DEFINE_TAG(AbilityFailTagsBlocked, "Ability.ActivateFail.TagsBlocked");
ROCKS_DEFINE_TAG(AbilityFailTagsMissing, "Ability.ActivateFail.TagsMissing");
ROCKS_DEFINE_TAG(AbilityFailInputBlocked, "Ability.ActivateFail.InputBlocked");
ROCKS_DEFINE_TAG(AbilityFailRejected, "Ability.ActivateFail.Rejected");
ROCKS_DEFINE_TAG(AbilityFailCancelled, "Ability.ActivateFail.Cancelled");

} // namespace

const char* AbilityFailureName(AbilityFailure failure) noexcept {
    switch (failure) {
    case AbilityFailure::None:
        return "None";
    case AbilityFailure::NotReady:
        return "NotReady";
    case AbilityFailure::NoAvatar:
        return "NoAvatar";
    case AbilityFailure::Inhibited:
        return "Inhibited";
    case AbilityFailure::AlreadyActive:
        return "AlreadyActive";
    case AbilityFailure::Cooldown:
        return "Cooldown";
    case AbilityFailure::Cost:
        return "Cost";
    case AbilityFailure::TagsBlocked:
        return "TagsBlocked";
    case AbilityFailure::TagsMissing:
        return "TagsMissing";
    case AbilityFailure::InputBlocked:
        return "InputBlocked";
    case AbilityFailure::Rejected:
        return "Rejected";
    case AbilityFailure::Cancelled:
        return "Cancelled";
    }

    return "Unknown";
}

tags::TagId AbilityFailureTag(const tags::TagDictionary& dictionary,
                              AbilityFailure failure) noexcept {
    // World의 사전이 native 태그를 묶은 사전이 아닐 수 있으므로 이름으로 찾는다.
    switch (failure) {
    case AbilityFailure::None:
        return {};
    case AbilityFailure::NotReady:
        return dictionary.Find(AbilityFailNotReady.Name());
    case AbilityFailure::NoAvatar:
        return dictionary.Find(AbilityFailNoAvatar.Name());
    case AbilityFailure::Inhibited:
        return dictionary.Find(AbilityFailInhibited.Name());
    case AbilityFailure::AlreadyActive:
        return dictionary.Find(AbilityFailAlreadyActive.Name());
    case AbilityFailure::Cooldown:
        return dictionary.Find(AbilityFailCooldown.Name());
    case AbilityFailure::Cost:
        return dictionary.Find(AbilityFailCost.Name());
    case AbilityFailure::TagsBlocked:
        return dictionary.Find(AbilityFailTagsBlocked.Name());
    case AbilityFailure::TagsMissing:
        return dictionary.Find(AbilityFailTagsMissing.Name());
    case AbilityFailure::InputBlocked:
        return dictionary.Find(AbilityFailInputBlocked.Name());
    case AbilityFailure::Rejected:
        return dictionary.Find(AbilityFailRejected.Name());
    case AbilityFailure::Cancelled:
        return dictionary.Find(AbilityFailCancelled.Name());
    }

    return {};
}

} // namespace rocks
