#include <Platform/OpenFileWithDefaultApp.h>

#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <shellapi.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

FileStatus DefaultAppShellFailure() noexcept {
    const DWORD error = GetLastError();
    const bool missing = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ||
                         error == ERROR_NO_ASSOCIATION;
    return {missing ? FileCode::NotFound : FileCode::SystemError, static_cast<uint32>(error)};
}

} // namespace

FileStatus OpenFileWithDefaultApp(const char* path, usize bytes) noexcept {
    if (!detail::IsDefaultAppPath(path, bytes)) {
        return {FileCode::InvalidArgument, 0};
    }

    windows::WideString wide;
    if (const FileStatus converted = wide.AssignUtf8(path, bytes); !converted) {
        return converted;
    }

    wchar_t* native = wide.Value();
    for (usize index = 0; index < wide.Units(); ++index) {
        if (native[index] == L'/') {
            native[index] = L'\\';
        }
    }

    // 셸은 없는 파일을 열지 못한다고 대화상자를 띄울 수 있다 — 먼저 보고 NotFound로 돌려준다.
    const DWORD attributes = GetFileAttributesW(native);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return DefaultAppShellFailure();
    }

    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return {FileCode::WrongType, 0};
    }

    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.nShow = SW_SHOWNORMAL;
    info.lpVerb = L"open";
    info.lpFile = native;
    return ShellExecuteExW(&info) ? FileStatus{} : DefaultAppShellFailure();
}

} // namespace rocks::platform
