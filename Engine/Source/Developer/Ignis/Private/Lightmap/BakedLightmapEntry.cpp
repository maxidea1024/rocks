#include "../IgnisAllocator.h"

#include <Ignis/BakedLightmapEntry.h>

namespace rocks {

BakedLightmapEntry::BakedLightmapEntry() noexcept
    : relevantStaticLights(detail::IgnisAllocator()), irrelevantLights(detail::IgnisAllocator()) {
}

} // namespace rocks
