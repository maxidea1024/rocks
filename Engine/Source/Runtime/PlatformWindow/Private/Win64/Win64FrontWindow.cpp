#include "Win64FrontWindow.h"

#include <Core/Diagnostics/Log.h>
#include <PlatformWindow/Window.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <dwmapi.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// 이보다 작은 창은 보이는 창으로 치지 않는다(화소). 배경 프로그램은 1화소 창을 띄워 두기도 한다.
constexpr LONG SmallestSeenSize = 8;

// 탐색기가 앞 창을 바꾸는 동안 앞에 두는 창의 종류다. 크기가 0이고 곧 다음 창에 자리를 넘긴다.
constexpr wchar_t TransitionClass[] = L"ForegroundStaging";

bool IsWindowSeen(HWND window) noexcept {
    if (!IsWindowVisible(window) || IsIconic(window)) {
        return false;
    }

    // 다른 가상 데스크톱의 창과 멈춰 둔 스토어 앱은 보이는 창으로 답하지만 그려지지 않는다.
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
        cloaked != 0) {
        return false;
    }

    COLORREF key = 0;
    BYTE alpha = 0;
    DWORD flags = 0;
    if ((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) != 0 &&
        GetLayeredWindowAttributes(window, &key, &alpha, &flags) && (flags & LWA_ALPHA) != 0 &&
        alpha == 0) {
        return false;
    }

    RECT bounds{};
    return GetWindowRect(window, &bounds) && bounds.right - bounds.left >= SmallestSeenSize &&
           bounds.bottom - bounds.top >= SmallestSeenSize &&
           MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) != nullptr;
}

struct SeenSearch {
    DWORD process = 0;
    bool found = false;
};

BOOL CALLBACK FindSeenWindow(HWND window, LPARAM parameter) noexcept {
    SeenSearch& search = *reinterpret_cast<SeenSearch*>(parameter);
    DWORD process = 0;
    (void)GetWindowThreadProcessId(window, &process);
    search.found = process == search.process && IsWindowSeen(window);
    return search.found ? FALSE : TRUE;
}

} // namespace

Win64FrontWindow Win64FrontWindow::Current() noexcept {
    Win64FrontWindow front;
    front.window = GetForegroundWindow();
    if (front.window != nullptr) {
        (void)GetWindowThreadProcessId(front.window, &front.process);
    }

    return front;
}

bool Win64FrontWindow::IsTransition() const noexcept {
    wchar_t kind[64] = {};
    return window != nullptr && GetClassNameW(window, kind, 64) > 0 &&
           lstrcmpW(kind, TransitionClass) == 0;
}

bool Win64FrontWindow::IsSeen() const noexcept {
    // 시작 메뉴 같은 셸 창은 EnumWindows에 나오지 않으므로 앞 창부터 본다.
    if (window != nullptr && IsWindowSeen(window)) {
        return true;
    }

    SeenSearch search;
    search.process = process;
    (void)EnumWindows(&FindSeenWindow, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

void Win64FrontWindow::Report(StringView what) const noexcept {
    wchar_t path[MAX_PATH] = {};
    DWORD length = MAX_PATH;
    const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (handle == nullptr || !QueryFullProcessImageNameW(handle, 0, path, &length)) {
        length = 0;
    }

    if (handle != nullptr) {
        CloseHandle(handle);
    }

    const wchar_t* name = path;
    for (DWORD index = 0; index < length; ++index) {
        if (path[index] == L'\\') {
            name = path + index + 1;
        }
    }

    wchar_t kind[256] = {};
    (void)GetClassNameW(window, kind, 256);
    char program[MAX_PATH * 3] = {};
    char className[256 * 3] = {};
    (void)WideCharToMultiByte(CP_UTF8, 0, name, -1, program, static_cast<int>(sizeof(program)),
                              nullptr, nullptr);
    (void)WideCharToMultiByte(CP_UTF8, 0, kind, -1, className, static_cast<int>(sizeof(className)),
                              nullptr, nullptr);
    RECT bounds{};
    (void)GetWindowRect(window, &bounds);
    Log::Info(LogPlatformWindow,
              "{What}: {Program} (process {Process}, window '{Class}' {Width}x{Height}, seen "
              "{Seen})",
              what, StringView(program), static_cast<uint32>(process), StringView(className),
              static_cast<int32>(bounds.right - bounds.left),
              static_cast<int32>(bounds.bottom - bounds.top), IsSeen());
}

} // namespace rocks::platform
