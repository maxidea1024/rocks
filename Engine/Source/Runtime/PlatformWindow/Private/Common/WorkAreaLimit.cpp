#include <PlatformWindow/WorkAreaLimit.h>

namespace rocks::platform {

namespace {

IntVec2 workAreaLimit{};

} // namespace

void SetWorkAreaLimit(IntVec2 size) noexcept {
    workAreaLimit = size;
}

IntVec2 WorkAreaLimit() noexcept {
    return workAreaLimit;
}

} // namespace rocks::platform
