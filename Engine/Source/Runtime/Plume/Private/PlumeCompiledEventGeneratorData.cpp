#include <Plume/PlumeCompiledEventGeneratorData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledEventGeneratorData::PlumeCompiledEventGeneratorData() noexcept
    : name(detail::PlumeAllocator()) {
}

} // namespace rocks
