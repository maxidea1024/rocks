#include "../IgnisAllocator.h"

#include <Ignis/LightBakeOutcome.h>

namespace rocks {

LightBakeOutcome::LightBakeOutcome() noexcept
    : diagnostics(detail::IgnisAllocator()), levels(detail::IgnisAllocator()),
      statistics(detail::IgnisAllocator()), staleLevels(detail::IgnisAllocator()) {
}

} // namespace rocks
