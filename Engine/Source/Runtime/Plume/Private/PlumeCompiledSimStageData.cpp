#include <Plume/PlumeCompiledSimStageData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledSimStageData::PlumeCompiledSimStageData() noexcept
    : name(detail::PlumeAllocator()), enabledBinding(detail::PlumeAllocator()),
      numIterationsBinding(detail::PlumeAllocator()),
      elementCountBindingX(detail::PlumeAllocator()),
      elementCountBindingY(detail::PlumeAllocator()),
      elementCountBindingZ(detail::PlumeAllocator()), iterationPort(detail::PlumeAllocator()),
      threadUniforms(detail::PlumeAllocator()), setAttributes(detail::PlumeAllocator()) {
}

} // namespace rocks
