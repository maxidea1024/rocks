#include "../IgnisAllocator.h"

#include <Ignis/BakeExtractResult.h>

namespace rocks {

BakeExtractResult::BakeExtractResult() noexcept
    : scene(detail::IgnisAllocator()), diagnostics(detail::IgnisAllocator()),
      instanceLevels(detail::IgnisAllocator()), lightLevels(detail::IgnisAllocator()),
      volumeLevels(detail::IgnisAllocator()) {
}

} // namespace rocks
