#include <Platform/MachineInfo.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

#include <stdio.h>

namespace rocks::platform {

usize ReadOsName(char* buffer, usize capacity) noexcept {
    // GetVersionEx는 manifest에 적은 버전까지만 알려 준다.
    using GetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE module = GetModuleHandleW(L"ntdll.dll");
    const auto get = module != nullptr ? reinterpret_cast<GetVersion>(reinterpret_cast<void*>(
                                             GetProcAddress(module, "RtlGetVersion")))
                                       : nullptr;
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (get == nullptr || get(&info) != 0 || capacity == 0) {
        return 0;
    }

    const int written = snprintf(buffer, capacity, "Windows %lu.%lu.%lu", info.dwMajorVersion,
                                 info.dwMinorVersion, info.dwBuildNumber);
    const usize bytes = written > 0 ? static_cast<usize>(written) : 0;
    return bytes < capacity ? bytes : capacity - 1;
}

} // namespace rocks::platform
