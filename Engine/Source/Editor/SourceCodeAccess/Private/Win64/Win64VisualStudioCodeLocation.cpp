#include <Core/Containers/Array.h>
#include <Core/FileError.h>
#include <Platform/Win64/WideString.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows의 VS Code 찾기다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 f4-D9 정정 — UE
// VisualStudioCodeSourceCodeAccessor.cpp RefreshAvailability와 같은 레지스트리 키). 사용자 설치는
// HKCU, 모든 사용자 설치는 HKLM에 열기 명령 `"<경로>" "%1"`을 남긴다.
namespace rocks::source_code {

namespace {

// VS Code가 등록하는 열기 명령 키다(기본 값을 읽는다).
constexpr const wchar_t* VisualStudioCodeCommandKey =
    L"SOFTWARE\\Classes\\Applications\\Code.exe\\shell\\open\\command";

// 레지스트리 기본 값 하나를 UTF-8로 읽는다. 키나 값이 없으면 NotFound다.
Result<void> ReadCodeCommandValue(Allocator& allocator, HKEY root, String& command) noexcept {
    DWORD bytes = 0;
    LSTATUS status = RegGetValueW(root, VisualStudioCodeCommandKey, nullptr, RRF_RT_REG_SZ, nullptr,
                                  nullptr, &bytes);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (status != ERROR_SUCCESS || bytes < sizeof(wchar_t)) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    Array<wchar_t> wide(allocator);
    if (auto sized = wide.TryResize(bytes / sizeof(wchar_t)); !sized) {
        return sized;
    }

    status = RegGetValueW(root, VisualStudioCodeCommandKey, nullptr, RRF_RT_REG_SZ, nullptr,
                          wide.Data(), &bytes);
    if (status != ERROR_SUCCESS || bytes < sizeof(wchar_t)) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // bytes는 끝 NUL을 포함한다.
    platform::windows::Utf8String converted;
    if (const platform::FileStatus made =
            converted.AssignWide(wide.Data(), bytes / sizeof(wchar_t) - 1);
        !made) {
        return Result<void>::Failure(FileErrorCode(made));
    }

    return command.TryAssign(StringView(converted.Value(), converted.Bytes()));
}

// path가 있는 파일(폴더가 아님)인지다.
bool IsExistingCodeFile(StringView path) noexcept {
    platform::windows::WideString wide;
    if (!wide.AssignUtf8(path.Data(), path.ByteCount())) {
        return false;
    }

    const DWORD attributes = GetFileAttributesW(wide.Value());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

} // namespace

Result<void> PlatformSourceCodeLauncher::FindVisualStudioCode(String& executable) noexcept {
    String command(*allocator_);
    auto read = ReadCodeCommandValue(*allocator_, HKEY_CURRENT_USER, command);
    if (!read && read.Error() == ErrorCode::NotFound) {
        read = ReadCodeCommandValue(*allocator_, HKEY_LOCAL_MACHINE, command);
    }

    if (!read) {
        return read;
    }

    StringView path;
    if (!detail::ReadVisualStudioCodeCommand(command.View(), path) || !IsExistingCodeFile(path)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return executable.TryAssign(path);
}

} // namespace rocks::source_code
