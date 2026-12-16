#include <Core/FileError.h>
#include <Platform/File.h>
#include <Platform/OpenFileWithDefaultApp.h>
#include <Platform/Process.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>

// 플랫폼 공용 실행기 부분이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2·32.125절
// d2-D1). 찾기(FindVisualStudioCode·FindVisualStudio)와 실행 중 Visual Studio 부르기는 플랫폼
// 폴더(Win64·Unsupported)에 있다.
namespace rocks::source_code {

namespace {

// 레지스트리 열기 명령의 따옴표다.
constexpr char CommandQuote = '"';

// 경로 구분자 둘이다(같게 본다).
constexpr char SourceSlash = '/';
constexpr char SourceBackslash = '\\';

bool IsSourceSeparator(char unit) noexcept {
    return unit == SourceSlash || unit == SourceBackslash;
}

// 줄 끝과 앞뒤 공백이다.
bool IsVswhereSpace(char unit) noexcept {
    return unit == ' ' || unit == '\t' || unit == '\r';
}

char FoldSourceUnit(char unit) noexcept {
    if (unit >= 'A' && unit <= 'Z') {
        return static_cast<char>(unit - 'A' + 'a');
    }

    return unit == SourceBackslash ? SourceSlash : unit;
}

} // namespace

Result<void> PlatformSourceCodeLauncher::CheckSourceFile(StringView path) noexcept {
    if (path.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::FileInfo info;
    if (const platform::FileStatus status =
            platform::PhysicalFileSystem().Stat(path.Data(), path.ByteCount(), info);
        !status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    if (info.type != platform::FileType::File) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<SourceLaunch> PlatformSourceCodeLauncher::Launch(StringView executable,
                                                        Span<const StringView> arguments) noexcept {
    if (executable.IsEmpty() || arguments.Size() > MaxArguments) {
        return Result<SourceLaunch>::Failure(ErrorCode::InvalidArgument);
    }

    platform::ProcessArgument converted[MaxArguments];
    for (usize index = 0; index < arguments.Size(); ++index) {
        converted[index] = {.text = arguments[index].Data(), .bytes = arguments[index].ByteCount()};
    }

    const platform::ProcessStartInfo info{
        .executable = executable.Data(),
        .executableBytes = executable.ByteCount(),
        .arguments = converted,
        .argumentCount = arguments.Size(),
        .workingDirectory = nullptr,
        .workingDirectoryBytes = 0,
        .input = platform::ProcessStreamMode::Null,
        .output = platform::ProcessStreamMode::Null,
        .error = platform::ProcessStreamMode::Null,
        .mergeErrorIntoOutput = false,
        .priority = platform::ProcessPriority::Normal,
    };
    // 부모 job에 묶여도 띄운 것은 성공이다. 묶였는지는 결과로 돌려주고 서비스가 알린다(d1 리뷰
    // S2 — 이 층은 로그를 남기지 않는다).
    platform::DetachedProcess launched;
    if (const platform::FileStatus status = platform::LaunchDetachedProcess(info, launched);
        !status) {
        return Result<SourceLaunch>::Failure(FileErrorCode(status));
    }

    return Result<SourceLaunch>::Success({.boundToParentJob = launched.boundToParentJob});
}

Result<void> PlatformSourceCodeLauncher::OpenWithDefaultApp(StringView path) noexcept {
    if (const platform::FileStatus status =
            platform::OpenFileWithDefaultApp(path.Data(), path.ByteCount());
        !status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    return Result<void>::Success();
}

namespace detail {

bool ReadVisualStudioCodeCommand(StringView command, StringView& executable) noexcept {
    if (command.IsEmpty() || command.Data()[0] != CommandQuote) {
        return false;
    }

    for (usize index = 1; index < command.ByteCount(); ++index) {
        if (command.Data()[index] != CommandQuote) {
            continue;
        }

        if (index == 1) {
            return false;
        }

        executable = StringView(command.Data() + 1, index - 1);
        return true;
    }

    return false;
}

bool ReadVswhereFirstLine(StringView output, StringView& path) noexcept {
    const char* data = output.Data();
    usize end = 0;
    while (end < output.ByteCount() && data[end] != '\n') {
        ++end;
    }

    usize begin = 0;
    while (begin < end && IsVswhereSpace(data[begin])) {
        ++begin;
    }

    while (end > begin && IsVswhereSpace(data[end - 1])) {
        --end;
    }

    if (begin == end) {
        return false;
    }

    path = StringView(data + begin, end - begin);
    return true;
}

bool IsPathInFolder(StringView folder, StringView path) noexcept {
    usize folderBytes = folder.ByteCount();
    while (folderBytes > 0 && IsSourceSeparator(folder.Data()[folderBytes - 1])) {
        --folderBytes;
    }

    if (folderBytes == 0 || path.ByteCount() <= folderBytes + 1) {
        return false;
    }

    for (usize index = 0; index < folderBytes; ++index) {
        if (FoldSourceUnit(folder.Data()[index]) != FoldSourceUnit(path.Data()[index])) {
            return false;
        }
    }

    return IsSourceSeparator(path.Data()[folderBytes]);
}

} // namespace detail

} // namespace rocks::source_code
