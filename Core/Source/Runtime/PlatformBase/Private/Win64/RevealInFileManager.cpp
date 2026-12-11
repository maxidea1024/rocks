#include <Platform/RevealInFileManager.h>

#include <Platform/Memory.h>
#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <shellapi.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// explorer.exe 인자 앞말이다(`/select,"<경로>"` — 따옴표가 공백 든 경로를 한 인자로 묶는다).
constexpr wchar_t RevealSelectPrefix[] = L"/select,\"";
constexpr usize RevealSelectPrefixUnits = sizeof(RevealSelectPrefix) / sizeof(wchar_t) - 1;

FileStatus RevealShellFailure() noexcept {
    const DWORD error = GetLastError();
    const bool missing = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    return {missing ? FileCode::NotFound : FileCode::SystemError, static_cast<uint32>(error)};
}

} // namespace

FileStatus RevealInFileManager(const char* path, usize bytes) noexcept {
    if (!detail::IsRevealablePath(path, bytes)) {
        return {FileCode::InvalidArgument, 0};
    }

    windows::WideString wide;
    if (const FileStatus converted = wide.AssignUtf8(path, bytes); !converted) {
        return converted;
    }

    // Explorer는 '\'만 경로 구분자로 읽는다(UE ExploreFolder와 같다).
    wchar_t* native = wide.Value();
    for (usize index = 0; index < wide.Units(); ++index) {
        if (native[index] == L'/') {
            native[index] = L'\\';
        }
    }

    const DWORD attributes = GetFileAttributesW(native);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return RevealShellFailure();
    }

    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.nShow = SW_SHOWNORMAL;
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        info.lpVerb = L"explore";
        info.lpFile = native;
        return ShellExecuteExW(&info) ? FileStatus{} : RevealShellFailure();
    }

    // 파일: explorer.exe /select,"<경로>"(앞말 + 경로 + 닫는 따옴표 + NUL).
    const usize units = RevealSelectPrefixUnits + wide.Units() + 1;
    auto* parameters =
        static_cast<wchar_t*>(AlignedAllocate((units + 1) * sizeof(wchar_t), alignof(wchar_t)));
    if (parameters == nullptr) {
        return {FileCode::OutOfMemory, ERROR_NOT_ENOUGH_MEMORY};
    }

    windows::WideString owned;
    owned.Adopt(parameters, units);
    usize written = 0;
    for (usize index = 0; index < RevealSelectPrefixUnits; ++index) {
        parameters[written++] = RevealSelectPrefix[index];
    }

    for (usize index = 0; index < wide.Units(); ++index) {
        parameters[written++] = native[index];
    }

    parameters[written++] = L'"';
    parameters[written] = L'\0';
    info.lpVerb = L"open";
    info.lpFile = L"explorer.exe";
    info.lpParameters = parameters;
    return ShellExecuteExW(&info) ? FileStatus{} : RevealShellFailure();
}

} // namespace rocks::platform
