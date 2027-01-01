#include <Platform/MachineInfo.h>

#include <stdio.h>
#include <sys/utsname.h>

namespace rocks::platform {

usize ReadOsName(char* buffer, usize capacity) noexcept {
    utsname info{};
    if (uname(&info) < 0 || capacity == 0) {
        return 0;
    }

    const int written = snprintf(buffer, capacity, "%s %s", info.sysname, info.release);
    const usize bytes = written > 0 ? static_cast<usize>(written) : 0;
    return bytes < capacity ? bytes : capacity - 1;
}

} // namespace rocks::platform
