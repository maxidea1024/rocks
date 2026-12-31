#include <PlumeCompiler/PlumeCompiledEmitter.h>

#include "PlumeCompilerAllocator.h"

namespace rocks {

PlumeCompiledEmitter::PlumeCompiledEmitter() noexcept
    : name(detail::PlumeCompilerAllocator()), trimmedAttributes(detail::PlumeCompilerAllocator()),
      spawnInfos(detail::PlumeCompilerAllocator()),
      eventHandlerScripts(detail::PlumeCompilerAllocator()),
      eventHandlers(detail::PlumeCompilerAllocator()),
      eventGenerators(detail::PlumeCompilerAllocator()),
      simStageScripts(detail::PlumeCompilerAllocator()),
      simStageInfos(detail::PlumeCompilerAllocator()),
      simStageLoops(detail::PlumeCompilerAllocator()),
      gpuSpawnThreads(detail::PlumeCompilerAllocator()),
      gpuUpdateThreads(detail::PlumeCompilerAllocator()),
      gpuStageThreads(detail::PlumeCompilerAllocator()),
      gpuPorts(detail::PlumeCompilerAllocator()) {
}

} // namespace rocks
