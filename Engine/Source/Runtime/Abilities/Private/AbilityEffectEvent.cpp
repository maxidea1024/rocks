#include "EffectQueryMatch.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityEffectEvent.h>

namespace rocks {

Result<bool> AbilityEffectEvent::Matches(const AbilityEffectQuery& query) const noexcept {
    return detail::MatchesQuery(query, spec, effect, spec.MemoryAllocator());
}

const tags::TagIdSet& AbilityEffectEvent::SourceTags() const noexcept {
    return spec.SourceTags();
}

const tags::TagIdSet& AbilityEffectEvent::TargetTags() const noexcept {
    return spec.TargetTags();
}

} // namespace rocks
