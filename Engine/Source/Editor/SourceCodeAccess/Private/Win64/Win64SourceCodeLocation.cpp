#include <Core/Containers/Array.h>
#include <Core/FileError.h>
#include <Platform/Process.h>
#include <Platform/Win64/WideString.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <Windows.h>
#include <KnownFolders.h>
#include <ShlObj.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows의 편집기 찾기다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 f4-D9 정정·32.125절
// d2-D1). VS Code는 UE VisualStudioCodeSourceCodeAccessor.cpp RefreshAvailability와 같은 레지스트리
// 키다(사용자 설치는 HKCU, 모든 사용자 설치는 HKLM에 열기 명령 `"<경로>" "%1"`을 남긴다). Visual
// Studio는 설치기와 함께 오는 vswhere로 찾는다(UE VisualStudioSourceCodeAccessor와 같은 도구).
namespace rocks::source_code {

namespace {

// VS Code가 등록하는 열기 명령 키다(기본 값을 읽는다).
constexpr const wchar_t* VisualStudioCodeCommandKey =
    L"SOFTWARE\\Classes\\Applications\\Code.exe\\shell\\open\\command";

// 열기 명령 값으로 받는 형식이다(REG_EXPAND_SZ는 RegGetValueW가 펼친다 — d1 리뷰 N4).
constexpr DWORD VisualStudioCodeCommandTypes = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
// Program Files (x86) 아래 vswhere의 자리다(설치기가 고정해 둔다).
constexpr const char* VswhereRelativePath = "\\Microsoft Visual Studio\\Installer\\vswhere.exe";
// vswhere 인자다(최신 설치 하나의 devenv 경로, UTF-8 출력).
constexpr const char* VswhereLatestOption = "-latest";
constexpr const char* VswherePropertyOption = "-property";
constexpr const char* VswhereProductPath = "productPath";
constexpr const char* VswhereUtf8Option = "-utf8";
// vswhere를 기다리는 상한이다(32.125절 d2-D1).
constexpr uint32 VswhereTimeoutMilliseconds = 10'000;
// vswhere 출력을 받는 버퍼다(경로 한 줄이면 충분하다 — 넘는 나머지는 버린다).
constexpr usize VswhereOutputBytes = 4096;

// 레지스트리 기본 값 하나를 UTF-8로 읽는다. 키나 값이 없으면 NotFound다.
Result<void> ReadCodeCommandValue(Allocator& allocator, HKEY root, String& command) noexcept {
    DWORD bytes = 0;
    LSTATUS status = RegGetValueW(root, VisualStudioCodeCommandKey, nullptr,
                                  VisualStudioCodeCommandTypes, nullptr, nullptr, &bytes);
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

    status = RegGetValueW(root, VisualStudioCodeCommandKey, nullptr, VisualStudioCodeCommandTypes,
                          nullptr, wide.Data(), &bytes);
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

// Program Files (x86) 아래 vswhere의 전체 경로를 만든다. 폴더를 모르면 NotFound다.
Result<void> MakeVswherePath(String& vswhere) noexcept {
    PWSTR folder = nullptr;
    const HRESULT found = SHGetKnownFolderPath(FOLDERID_ProgramFilesX86, 0, nullptr, &folder);
    if (FAILED(found)) {
        CoTaskMemFree(folder);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    platform::windows::Utf8String converted;
    const platform::FileStatus made = converted.AssignWide(folder, wcslen(folder));
    CoTaskMemFree(folder);
    if (!made) {
        return Result<void>::Failure(FileErrorCode(made));
    }

    if (auto assigned = vswhere.TryAssign(StringView(converted.Value(), converted.Bytes()));
        !assigned) {
        return assigned;
    }

    return vswhere.TryAppend(VswhereRelativePath);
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

Result<void> PlatformSourceCodeLauncher::FindVisualStudio(String& devenv) noexcept {
    String vswhere(*allocator_);
    if (auto made = MakeVswherePath(vswhere); !made) {
        return made;
    }

    if (!IsExistingCodeFile(vswhere.View())) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const StringView vswhereOptions[] = {VswhereLatestOption, VswherePropertyOption,
                                         VswhereProductPath, VswhereUtf8Option};
    platform::ProcessArgument arguments[sizeof(vswhereOptions) / sizeof(vswhereOptions[0])];
    for (usize index = 0; index < sizeof(vswhereOptions) / sizeof(vswhereOptions[0]); ++index) {
        arguments[index] = {.text = vswhereOptions[index].Data(),
                            .bytes = vswhereOptions[index].ByteCount()};
    }

    const platform::ProcessStartInfo info{
        .executable = vswhere.View().Data(),
        .executableBytes = vswhere.View().ByteCount(),
        .arguments = arguments,
        .argumentCount = sizeof(arguments) / sizeof(arguments[0]),
        .workingDirectory = nullptr,
        .workingDirectoryBytes = 0,
        .input = platform::ProcessStreamMode::Null,
        .output = platform::ProcessStreamMode::Pipe,
        .error = platform::ProcessStreamMode::Null,
        .mergeErrorIntoOutput = false,
        .priority = platform::ProcessPriority::Normal,
    };
    char output[VswhereOutputBytes];
    platform::ProcessRunOptions runOptions{};
    runOptions.output = output;
    runOptions.outputCapacity = sizeof(output);
    runOptions.timeoutMilliseconds = VswhereTimeoutMilliseconds;
    const platform::ProcessRunResult run = platform::RunProcess(info, runOptions);
    if (!run.status) {
        return Result<void>::Failure(FileErrorCode(run.status));
    }

    // 시간 초과는 설치 문제가 아니라 컴퓨터가 바쁜 것이다. 실패 종료와 나눠 알린다.
    if (run.timedOut) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    StringView path;
    if (!detail::ReadVswhereFirstLine(StringView(output, run.outputBytes), path) ||
        !IsExistingCodeFile(path)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return devenv.TryAssign(path);
}

} // namespace rocks::source_code
