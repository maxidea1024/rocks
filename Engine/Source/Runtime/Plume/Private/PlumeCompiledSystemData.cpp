#include <Plume/PlumeCompiledSystemData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledSystemData::PlumeCompiledSystemData() noexcept
    : emitters(detail::PlumeAllocator()), userNames(detail::PlumeAllocator()),
      liveConstants(detail::PlumeAllocator()), emitterOrder(detail::PlumeAllocator()),
      staticVariables(detail::PlumeAllocator()), portSources(detail::PlumeAllocator()) {
}

const PlumeCompiledStaticVariable*
PlumeFindCompiledStaticVariable(const PlumeCompiledSystemData& data, StringView name) noexcept {
    usize low = 0;
    usize high = data.staticVariables.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order = CompareIgnoringAsciiCase(data.staticVariables[middle].name.View(), name);
        if (order == 0) {
            return &data.staticVariables[middle];
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

} // namespace rocks
