#include <PlumeCompiler/PlumeCompiledSystem.h>

#include "PlumeCompilerAllocator.h"

namespace rocks {

PlumeCompiledSystem::PlumeCompiledSystem() noexcept
    : messages(detail::PlumeCompilerAllocator()), emitters(detail::PlumeCompilerAllocator()),
      liveConstants(detail::PlumeCompilerAllocator()),
      emitterOrder(detail::PlumeCompilerAllocator()),
      staticVariables(detail::PlumeCompilerAllocator()),
      portBindings(detail::PlumeCompilerAllocator()), portSources(detail::PlumeCompilerAllocator()),
      collections(detail::PlumeCompilerAllocator()),
      collectionParameters(detail::PlumeCompilerAllocator()) {
}

} // namespace rocks
