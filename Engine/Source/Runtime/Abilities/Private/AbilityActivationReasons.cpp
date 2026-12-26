#include <Abilities/AbilityActivationReasons.h>

namespace rocks {

Result<void> AbilityActivationReasons::Add(tags::TagId tag) noexcept {
    return tag.IsValid() ? tags_.TryPushBack(tag) : Result<void>::Success();
}

} // namespace rocks
