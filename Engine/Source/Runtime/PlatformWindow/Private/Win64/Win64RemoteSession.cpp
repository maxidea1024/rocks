#include <PlatformWindow/RemoteSession.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

bool IsRemoteSession() noexcept {
    return GetSystemMetrics(SM_REMOTESESSION) != 0;
}

} // namespace rocks::platform
