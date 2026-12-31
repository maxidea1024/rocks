#include <Plume/PlumeCompiledGpuKernelData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledGpuKernelData::PlumeCompiledGpuKernelData() noexcept
    : source(detail::PlumeAllocator()), spawnThreadUniforms(detail::PlumeAllocator()),
      updateThreadUniforms(detail::PlumeAllocator()) {
}

} // namespace rocks
