#include <Platform/LaunchUrl.h>

#include <Platform/Memory.h>
#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// 브라우저 명령 첫 질의 버퍼(UTF-16 단위)다(UE와 같이 MAX_PATH에서 시작해 한 번 키운다).
constexpr DWORD BrowserCommandUnits = MAX_PATH;
// 브라우저 명령 질의 횟수 상한이다(처음 + 키운 버퍼 한 번).
constexpr int BrowserCommandAttempts = 2;

// UTF-16 units개(+ NUL) 버퍼를 할당한다. 실패하면 null이다.
wchar_t* AllocateUrlWide(usize units) noexcept {
    if (units >= MaxSize / sizeof(wchar_t) - 1) {
        return nullptr;
    }

    return static_cast<wchar_t*>(AlignedAllocate((units + 1) * sizeof(wchar_t), alignof(wchar_t)));
}

bool UrlStartsWithIgnoringCase(const char* text, usize bytes, const char* prefix) noexcept {
    usize i = 0;
    for (; prefix[i] != '\0'; ++i) {
        if (i >= bytes) {
            return false;
        }

        char c = text[i];
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }

        if (c != prefix[i]) {
            return false;
        }
    }

    return true;
}

// 스킴이 http·https인지다(대소문자 무시).
bool IsWebUrl(const char* url, usize bytes) noexcept {
    return UrlStartsWithIgnoringCase(url, bytes, "http://") ||
           UrlStartsWithIgnoringCase(url, bytes, "https://");
}

// 기본 브라우저의 열기 명령이다(UE LaunchWebURL — ASSOCSTR_COMMAND). 실패하면 HRESULT다.
HRESULT QueryBrowserCommand(windows::WideString& command) noexcept {
    DWORD units = BrowserCommandUnits;
    for (int attempt = 0; attempt < BrowserCommandAttempts; ++attempt) {
        wchar_t* buffer = AllocateUrlWide(units);
        if (!buffer) {
            return E_OUTOFMEMORY;
        }

        DWORD size = units + 1;
        const HRESULT result = AssocQueryStringW(ASSOCF_NOTRUNCATE | ASSOCF_IS_PROTOCOL,
                                                 ASSOCSTR_COMMAND, L"http", L"open", buffer, &size);
        if (result == S_OK) {
            buffer[units] = L'\0';
            command.Adopt(buffer, windows::WideLength(buffer, units + 1));
            return S_OK;
        }

        AlignedFree(buffer);
        // 버퍼가 모자라면 알려 준 크기로 한 번 다시 묻는다.
        const bool small = result == E_POINTER || result == S_FALSE ||
                           result == HRESULT_FROM_WIN32(ERROR_MORE_DATA);
        if (!small || size <= units + 1) {
            return result;
        }

        units = size;
    }

    return HRESULT_FROM_WIN32(ERROR_MORE_DATA);
}

// 셸로 연다(UE LaunchDefaultHandlerForURL).
FileStatus OpenWithShell(const windows::WideString& url) noexcept {
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"open";
    info.lpFile = url.Value();
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) {
        return {};
    }

    const DWORD error = GetLastError();
    const bool missing = error == ERROR_NO_ASSOCIATION || error == ERROR_FILE_NOT_FOUND;
    return {missing ? FileCode::NotFound : FileCode::SystemError, static_cast<uint32>(error)};
}

// 명령에서 %1이 나오는 횟수다.
usize CountUrlPlaceholders(const wchar_t* text, usize units) noexcept {
    usize count = 0;
    for (usize i = 0; i + 1 < units; ++i) {
        if (text[i] == L'%' && text[i + 1] == L'1') {
            ++count;
            ++i;
        }
    }

    return count;
}

// 브라우저 명령을 실행 파일과 인자로 나누고 %1을 URL로 바꿔 실행한다(UE LaunchWebURL). 실패하면
// 멈춘 단계와 원인을 report에 남기고 거짓이다.
bool LaunchBrowser(const windows::WideString& url, const windows::WideString& command,
                   UrlLaunchReport& report) noexcept {
    const wchar_t* text = command.Value();
    const usize units = command.Units();
    usize first = units;
    usize second = units;
    for (usize i = 0; i < units; ++i) {
        if (text[i] != L'"') {
            continue;
        }

        if (first == units) {
            first = i;
        } else {
            second = i;
            break;
        }
    }

    if (second == units || second == first + 1) {
        report.browserStep = UrlLaunchReport::BrowserStep::CommandShape;
        return false;
    }

    // 명령줄: "실행 파일" + 인자(%1을 모두 URL로, 없으면 끝에 "URL").
    const wchar_t* arguments = text + second + 1;
    const usize argumentUnits = units - second - 1;
    const usize placeholders = CountUrlPlaceholders(arguments, argumentUnits);
    const usize executableUnits = second - first - 1;
    const usize urlUnits = url.Units();
    const usize lineUnits = (second - first + 1) + argumentUnits - placeholders * 2 +
                            (placeholders == 0 ? urlUnits + 3 : placeholders * urlUnits);
    wchar_t* executable = AllocateUrlWide(executableUnits);
    wchar_t* line = AllocateUrlWide(lineUnits);
    windows::WideString ownedExecutable;
    windows::WideString ownedLine;
    if (executable) {
        ownedExecutable.Adopt(executable, executableUnits);
    }

    if (line) {
        ownedLine.Adopt(line, lineUnits);
    }

    if (!executable || !line) {
        report.browserStep = UrlLaunchReport::BrowserStep::BuildCommandLine;
        report.browserError = ERROR_NOT_ENOUGH_MEMORY;
        return false;
    }

    for (usize i = 0; i < executableUnits; ++i) {
        executable[i] = text[first + 1 + i];
    }

    executable[executableUnits] = L'\0';
    usize written = 0;
    for (usize i = first; i <= second; ++i) {
        line[written++] = text[i];
    }

    for (usize i = 0; i < argumentUnits; ++i) {
        if (i + 1 < argumentUnits && arguments[i] == L'%' && arguments[i + 1] == L'1') {
            for (usize u = 0; u < urlUnits; ++u) {
                line[written++] = url.Value()[u];
            }

            ++i;
            continue;
        }

        line[written++] = arguments[i];
    }

    if (placeholders == 0) {
        line[written++] = L' ';
        line[written++] = L'"';
        for (usize u = 0; u < urlUnits; ++u) {
            line[written++] = url.Value()[u];
        }

        line[written++] = L'"';
    }

    line[written] = L'\0';
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // 핸들을 물려주지 않고 기다리지 않는다(UE CreateProc detached).
    if (!CreateProcessW(executable, line, nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr,
                        nullptr, &startup, &process)) {
        report.browserStep = UrlLaunchReport::BrowserStep::StartProcess;
        report.browserError = GetLastError();
        return false;
    }

    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

} // namespace

FileStatus LaunchUrl(const char* url, usize bytes, UrlLaunchReport& report) noexcept {
    report = {};
    if (!url || bytes == 0) {
        return {FileCode::InvalidArgument, 0};
    }

    for (usize i = 0; i < bytes; ++i) {
        if (url[i] == '\0' || url[i] == '"') {
            return {FileCode::InvalidArgument, 0};
        }
    }

    windows::WideString wide;
    if (const FileStatus converted = wide.AssignUtf8(url, bytes); !converted) {
        return converted;
    }

    if (IsWebUrl(url, bytes)) {
        // 기본 브라우저를 직접 실행하고(ShellExecute를 피한다), 안 되면 원인을 남기고 셸로
        // 연다(UE의 마지막 대체 경로).
        windows::WideString command;
        const HRESULT queried = QueryBrowserCommand(command);
        if (queried != S_OK) {
            report.browserStep = UrlLaunchReport::BrowserStep::QueryCommand;
            report.browserError = static_cast<uint32>(queried);
        } else if (LaunchBrowser(wide, command, report)) {
            report.route = UrlLaunchReport::Route::DefaultBrowser;
            return {};
        }
    }

    const FileStatus opened = OpenWithShell(wide);
    if (opened) {
        report.route = report.browserStep == UrlLaunchReport::BrowserStep::None
                           ? UrlLaunchReport::Route::Shell
                           : UrlLaunchReport::Route::ShellAfterBrowserFailure;
    }

    return opened;
}

} // namespace rocks::platform
