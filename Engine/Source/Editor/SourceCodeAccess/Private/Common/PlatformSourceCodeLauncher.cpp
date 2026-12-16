#include <Core/FileError.h>
#include <Platform/OpenFileWithDefaultApp.h>
#include <Platform/Process.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>

// 플랫폼 공용 실행기 부분이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2). 찾기
// (FindVisualStudioCode)는 플랫폼 폴더(Win64·Unsupported)에 있다.
namespace rocks::source_code {

namespace {

// 레지스트리 열기 명령의 따옴표다.
constexpr char CommandQuote = '"';

} // namespace

Result<void> PlatformSourceCodeLauncher::Launch(StringView executable,
                                                Span<const StringView> arguments) noexcept {
    if (executable.IsEmpty() || arguments.Size() > MaxArguments) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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
    // 부모 job에 묶여도(boundToParentJob) 띄운 것은 성공이다. VS Code는 이미 도는 창이 있으면 그
    // 창에 넘기고 바로 끝나고, 없으면 새 창이 편집기 job 규칙을 따른다.
    platform::DetachedProcess launched;
    if (const platform::FileStatus status = platform::LaunchDetachedProcess(info, launched);
        !status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    return Result<void>::Success();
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

} // namespace detail

} // namespace rocks::source_code
