#include <PlumeCompiler/PlumeCompiledSystem.h>

#include "PlumeCompilerAllocator.h"

namespace rocks {

PlumeCompiledSystem::PlumeCompiledSystem() noexcept
    : messages(detail::PlumeCompilerAllocator()), emitters(detail::PlumeCompilerAllocator()),
      liveConstants(detail::PlumeCompilerAllocator()) {
}

} // namespace rocks
