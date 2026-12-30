#include <Platform/Environment.h>

#include <stdlib.h>
#include <string.h>

namespace rocks::platform {

FileStatus ReadEnvironmentVariable(const char* name, char* buffer, usize capacity,
                                   usize& bytes) noexcept {
    bytes = 0;
    if (name == nullptr || name[0] == '\0' || (buffer == nullptr && capacity != 0)) {
        return {FileCode::InvalidArgument, 0};
    }

    const char* const value = getenv(name);
    if (value == nullptr) {
        return {FileCode::NotFound, 0};
    }

    bytes = strlen(value);
    if (bytes >= capacity) {
        return {FileCode::Overflow, 0};
    }

    memcpy(buffer, value, bytes + 1);
    return {};
}

} // namespace rocks::platform
