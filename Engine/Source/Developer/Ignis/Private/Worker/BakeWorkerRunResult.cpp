#include "../IgnisAllocator.h"

#include <Ignis/BakeWorkerRunResult.h>

namespace rocks {

BakeWorkerRunResult::BakeWorkerRunResult() noexcept
    : file(detail::IgnisAllocator()), diagnostics(detail::IgnisAllocator()) {
}

} // namespace rocks
