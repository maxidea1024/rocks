#include <Plume/PlumeCompiledEmitterData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledEmitterData::PlumeCompiledEmitterData() noexcept
    : name(detail::PlumeAllocator()), spawnInfos(detail::PlumeAllocator()) {
}

} // namespace rocks
