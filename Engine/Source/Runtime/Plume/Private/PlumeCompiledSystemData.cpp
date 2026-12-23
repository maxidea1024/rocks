#include <Plume/PlumeCompiledSystemData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledSystemData::PlumeCompiledSystemData() noexcept
    : emitters(detail::PlumeAllocator()), userNames(detail::PlumeAllocator()),
      liveConstants(detail::PlumeAllocator()), emitterOrder(detail::PlumeAllocator()) {
}

} // namespace rocks
