#include <PlumeCompiler/PlumeCompileCacheEntry.h>

#include "PlumeCompilerAllocator.h"

namespace rocks {

PlumeCompileCacheEntry::PlumeCompileCacheEntry() noexcept
    : format(detail::PlumeCompilerAllocator()), messages(detail::PlumeCompilerAllocator()) {
}

} // namespace rocks
