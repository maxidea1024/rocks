#include "ChromiumPlatform.h"

namespace rocks::web {

const ChromiumLayout& PlatformChromiumLayout() noexcept {
    static constexpr ChromiumLayout Layout{.library = "libcef.dll",
                                           .helper = "RocksWebHelper.exe",
                                           .framework = {},
                                           .resources = {},
                                           .locales = "locales"};
    return Layout;
}

cef_main_args_t PlatformMainArgs() noexcept {
    cef_main_args_t arguments{};
    arguments.instance = ::GetModuleHandleW(nullptr);
    return arguments;
}

void PlatformPrepareProcess() noexcept {
}

Span<const StringView> PlatformSwitches() noexcept {
    return {};
}

void RunOnChromiumThread(void (*function)(void* context) noexcept, void* context) noexcept {
    function(context);
}

int32 PlatformNativeKeyCode(input::Key, int32 windowsKeyCode) noexcept {
    // WM_KEYDOWN lParam의 스캔 코드 칸(16-23 bit)이다. 확장 키는 MapVirtualKey가 0xE0을 위에
    // 붙인다.
    const UINT scan = ::MapVirtualKeyW(static_cast<UINT>(windowsKeyCode), MAPVK_VK_TO_VSC_EX);
    const bool extended = (scan & 0xFF00u) != 0;
    return static_cast<int32>(((scan & 0xFFu) << 16) | (extended ? 1u << 24 : 0u) | 1u);
}

char16_t PlatformKeyCharacter(input::Key, int32, bool) noexcept {
    return 0;
}

bool PlatformNeedsEditCommands() noexcept {
    return false;
}

} // namespace rocks::web
