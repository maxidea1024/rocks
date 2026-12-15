#include <PlumeCompiler/PlumeCompiledEmitter.h>

#include "PlumeCompilerAllocator.h"

namespace rocks {

PlumeCompiledEmitter::PlumeCompiledEmitter() noexcept
    : name(detail::PlumeCompilerAllocator()), trimmedAttributes(detail::PlumeCompilerAllocator()),
      spawnInfos(detail::PlumeCompilerAllocator()) {
}

} // namespace rocks
