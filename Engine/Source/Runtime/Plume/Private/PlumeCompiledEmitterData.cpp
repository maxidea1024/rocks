#include <Plume/PlumeCompiledEmitterData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledEmitterData::PlumeCompiledEmitterData() noexcept
    : name(detail::PlumeAllocator()), spawnInfos(detail::PlumeAllocator()),
      eventHandlerScripts(detail::PlumeAllocator()), eventGenerators(detail::PlumeAllocator()),
      eventHandlers(detail::PlumeAllocator()), simStageScripts(detail::PlumeAllocator()) {
}

} // namespace rocks
