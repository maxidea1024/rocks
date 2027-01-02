#include <Plume/PlumeCompiledSimStageLoopData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledSimStageLoopData::PlumeCompiledSimStageLoopData() noexcept
    : numLoopsBinding(detail::PlumeAllocator()) {
}

} // namespace rocks
