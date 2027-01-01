#include <Platform/OpenFileLimit.h>

namespace rocks::platform {

FileStatus RaiseOpenFileLimit(uint64) noexcept {
    return {};
}

} // namespace rocks::platform
