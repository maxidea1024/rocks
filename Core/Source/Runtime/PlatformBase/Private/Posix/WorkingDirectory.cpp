#include "PosixFileError.h"

#include "../Common/FileInternal.h"

#include <Platform/Path.h>

#include <unistd.h>

// POSIX 공용(macOS·iOS·Android)이다.
namespace rocks::platform {

FileStatus SetWorkingDirectory(const char* path) noexcept {
    if (path == nullptr) {
        return {FileCode::InvalidArgument, 0};
    }
    usize bytes = 0;
    while (path[bytes] != '\0') {
        ++bytes;
    }
    if (bytes == 0 || !detail::ValidFilePath(path, bytes)) {
        return {FileCode::InvalidArgument, 0};
    }
    if (chdir(path) != 0) {
        return detail::PosixFileError(errno);
    }
    return {};
}

} // namespace rocks::platform
