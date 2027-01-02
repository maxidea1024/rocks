#include "../Common/ProcessEntryInternal.h"

#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

#include <stdlib.h>
#include <wchar.h>

namespace rocks::platform {

namespace {

constinit bool consoleRoutineInstalled = false;

// 콘솔 제어 스레드(OS가 만든다)에서 불린다. 첫 Ctrl-C·Ctrl-Break는 처리했다고 알려 프로세스를
// 살린다. 두 번째 요청과 창 닫기는 여기서 끝낸다. 기본 처리기의 ExitProcess는 다른 스레드를 멈춘 채
// DLL의 정적 소멸을 돌리므로, 아직 쓰던 메모리가 남은 프로그램이 치명 오류로 끝난다.
BOOL WINAPI ConsoleControlRoutine(DWORD type) noexcept {
    const bool isRequest = type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT;
    if (!isRequest && type != CTRL_CLOSE_EVENT) {
        return FALSE;
    }

    if (isRequest &&
        detail::DispatchTerminationRequest() == detail::TerminationRequestOutcome::Handled) {
        return TRUE;
    }

    // 기본 처리기와 같은 종료 코드다.
    ExitProcessWithoutTeardown(static_cast<int>(STATUS_CONTROL_C_EXIT));
}

} // namespace

FileStatus ConvertEntryArgument(const wchar_t* argument, char* buffer, usize capacity,
                                usize& bytes) noexcept {
    bytes = 0;
    if (argument == nullptr || buffer == nullptr) {
        return {FileCode::InvalidArgument, 0};
    }

    const windows::TextConversion converted = windows::ConvertWideToUtf8(
        argument, static_cast<usize>(wcslen(argument)), buffer, capacity, windows::TextFit::Exact);
    if (!converted) {
        bytes = converted.required;
        return converted.status;
    }

    bytes = converted.length;
    return {};
}

FileStatus ConvertEntryArgument(const char* argument, char* buffer, usize capacity,
                                usize& bytes) noexcept {
    bytes = 0;
    if (argument == nullptr || buffer == nullptr) {
        return {FileCode::InvalidArgument, 0};
    }

    // Windows 진입점은 넓은 문자만 받는다(설계 D7).
    if (capacity != 0) {
        buffer[0] = '\0';
    }

    return {FileCode::Unsupported, 0};
}

bool GetWindowedEntryArguments(int& argc, wchar_t**& argv) noexcept {
    // UCRT는 wWinMain 실행 파일의 시작 때 명령줄을 나눠 __argc·__wargv에 둔다(좁은 문자 진입점은
    // __wargv를 채우지 않는다).
    if (__wargv == nullptr || __argc < 1) {
        return false;
    }

    argc = __argc;
    argv = __wargv;
    return true;
}

bool InstallTerminationRequestHandler(TerminationRequestHandler handler) noexcept {
    if (!detail::AcquireTerminationRequestHandler(handler)) {
        return false;
    }

    if (!SetConsoleCtrlHandler(&ConsoleControlRoutine, TRUE)) {
        detail::ReleaseTerminationRequestHandler();
        return false;
    }

    consoleRoutineInstalled = true;
    return true;
}

void RemoveTerminationRequestHandler() noexcept {
    if (!consoleRoutineInstalled) {
        return;
    }

    (void)SetConsoleCtrlHandler(&ConsoleControlRoutine, FALSE);
    consoleRoutineInstalled = false;
    detail::ReleaseTerminationRequestHandler();
}

void ExitProcessWithoutTeardown(int exitCode) noexcept {
    // 현재 프로세스의 TerminateProcess는 돌아오지 않는다. 실패하면(실제로는 없다) _Exit로 끝낸다 —
    // 공유 라이브러리 정적 소멸이 돌 수 있지만 프로세스는 끝난다.
    (void)TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exitCode));
    _Exit(exitCode);
}

} // namespace rocks::platform
