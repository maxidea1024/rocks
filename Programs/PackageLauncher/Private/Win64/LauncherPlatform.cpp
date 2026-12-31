#include "../LauncherPlatform.h"

#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::launcher {

namespace {

using platform::windows::WideString;

// 두 실행이 함께 보는 값이다: 띄운 게임의 프로세스 번호(아직이면 0). 이름 있는 공유 메모리라 이
// 프로세스가 어떻게 끝나도 OS가 치운다.
volatile LONG* sharedGameId = nullptr;

struct WindowSearch {
    DWORD processId = 0;
    HWND window = nullptr;
};

BOOL CALLBACK FindGameWindow(HWND window, LPARAM parameter) noexcept {
    auto& search = *reinterpret_cast<WindowSearch*>(parameter);
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner != search.processId || !IsWindowVisible(window) ||
        GetWindow(window, GW_OWNER) != nullptr) {
        return TRUE;
    }

    search.window = window;
    return FALSE;
}

bool FromUtf8(StringView text, WideString& out) noexcept {
    return static_cast<bool>(out.AssignUtf8(text.Data(), text.ByteCount()));
}

} // namespace

usize WidePathUnits(StringView path) noexcept {
    WideString wide;
    return FromUtf8(path, wide) ? wide.Units() : 0;
}

bool IsAlreadyRunning(StringView executablePath) noexcept {
    WideString path;
    if (!FromUtf8(executablePath, path)) {
        return false;
    }

    const HANDLE file =
        CreateFileW(path.Value(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    BY_HANDLE_FILE_INFORMATION information{};
    const BOOL known = GetFileInformationByHandle(file, &information);
    CloseHandle(file);
    if (!known) {
        return false;
    }

    wchar_t name[64];
    wsprintfW(name, L"Local\\RocksPackageLauncher-%08X-%08X%08X", information.dwVolumeSerialNumber,
              information.nFileIndexHigh, information.nFileIndexLow);

    // handle은 닫지 않는다: 프로세스가 끝날 때까지 이름이 남아 있어야 한다.
    const HANDLE mapping =
        CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(LONG), name);
    const bool exists = mapping != nullptr && GetLastError() == ERROR_ALREADY_EXISTS;
    if (mapping != nullptr) {
        sharedGameId = static_cast<volatile LONG*>(
            MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(LONG)));
    }

    return exists;
}

void AnnounceGame(uint32 processId) noexcept {
    // 권한이 없으면 실패하고, 그때는 게임 창이 뒤에 뜰 수 있을 뿐이다.
    AllowSetForegroundWindow(processId);
    if (sharedGameId != nullptr) {
        InterlockedExchange(sharedGameId, static_cast<LONG>(processId));
    }
}

bool ShowRunningGame() noexcept {
    if (sharedGameId == nullptr) {
        return false;
    }

    WindowSearch search;
    search.processId = static_cast<DWORD>(InterlockedCompareExchange(sharedGameId, 0, 0));
    if (search.processId == 0) {
        return false;
    }

    EnumWindows(&FindGameWindow, reinterpret_cast<LPARAM>(&search));
    if (search.window == nullptr) {
        return false;
    }

    if (IsIconic(search.window)) {
        // 멈춘 게임을 기다리지 않게 보내기만 한다.
        ShowWindowAsync(search.window, SW_RESTORE);
    }

    SetForegroundWindow(search.window);
    return true;
}

bool RedirectOutput(StringView path, StringView previousPath) noexcept {
    WideString log;
    WideString previous;
    if (!FromUtf8(path, log) || !FromUtf8(previousPath, previous)) {
        return false;
    }

    // 실패하면(다른 프로그램이 잡고 있음, 앞 로그가 없음) 그대로 이어 쓴다.
    MoveFileExW(log.Value(), previous.Value(), MOVEFILE_REPLACE_EXISTING);
    const HANDLE file =
        CreateFileW(log.Value(), FILE_APPEND_DATA | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    if (!SetStdHandle(STD_OUTPUT_HANDLE, file)) {
        CloseHandle(file);
        return false;
    }

    return true;
}

void ShowNotice(StringView title, StringView text) noexcept {
    WideString wideTitle;
    WideString wideText;
    if (FromUtf8(title, wideTitle) && FromUtf8(text, wideText)) {
        MessageBoxW(nullptr, wideText.Value(), wideTitle.Value(),
                    MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
    }
}

} // namespace rocks::launcher
