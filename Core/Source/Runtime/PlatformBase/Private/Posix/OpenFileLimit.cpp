#include <Platform/OpenFileLimit.h>

#include "PosixFileError.h"

#include <errno.h>
#include <limits.h>
#include <sys/resource.h>

namespace rocks::platform {

FileStatus RaiseOpenFileLimit(uint64 count) noexcept {
    rlimit limit{};
    if (getrlimit(RLIMIT_NOFILE, &limit) != 0) {
        return detail::PosixFileError(errno);
    }

    if (limit.rlim_cur == RLIM_INFINITY || limit.rlim_cur >= count) {
        return {};
    }

    uint64 most = limit.rlim_max == RLIM_INFINITY ? count : static_cast<uint64>(limit.rlim_max);
#if defined(OPEN_MAX)
    // macOS는 hard limit이 무한이어도 OPEN_MAX보다 큰 값을 받지 않는다.
    most = most < OPEN_MAX ? most : OPEN_MAX;
#endif
    if (most < count) {
        return FileStatus{FileCode::Overflow, 0};
    }

    limit.rlim_cur = static_cast<rlim_t>(count);
    return setrlimit(RLIMIT_NOFILE, &limit) == 0 ? FileStatus{} : detail::PosixFileError(errno);
}

} // namespace rocks::platform
