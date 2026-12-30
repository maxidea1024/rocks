#include "ShellRelaunch.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <EditorShellApi/EditorShell.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Platform/Process.h>

namespace rocks::editor {

namespace {

// 옵션 인자 머리다(Launch가 프로젝트 인자와 가르는 규칙 — 30.4절 6).
constexpr StringView RelaunchOptionPrefix = "--";

} // namespace

Result<uint32> RelaunchStrata(Allocator& allocator, StringView executablePath,
                              Span<const StringView> arguments) noexcept {
    if (executablePath.IsEmpty()) {
        Log::Error(LogEditorFramework, "Rocks Strata cannot be restarted: no executable path");
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    Array<platform::ProcessArgument> list(allocator);
    if (auto reserved = list.TryReserve(arguments.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    for (const StringView argument : arguments) {
        (void)list.TryPushBack({.text = argument.Data(), .bytes = argument.ByteCount()});
    }

    const platform::ProcessStartInfo info{
        .executable = executablePath.Data(),
        .executableBytes = executablePath.ByteCount(),
        .arguments = list.Data(),
        .argumentCount = list.Size(),
        .workingDirectory = nullptr,
        .workingDirectoryBytes = 0,
        .input = platform::ProcessStreamMode::Null,
        .output = platform::ProcessStreamMode::Null,
        .error = platform::ProcessStreamMode::Null,
        .mergeErrorIntoOutput = false,
        .priority = platform::ProcessPriority::Normal,
    };
    platform::DetachedProcess launched;
    const platform::FileStatus status = platform::LaunchDetachedProcess(info, launched);
    if (!status) {
        const ErrorCode error = FileErrorCode(status);
        Log::Error(LogEditorFramework,
                   "Rocks Strata could not be started from {Path} ({Error}, OS error {Native})",
                   executablePath, ErrorCodeName(error), status.nativeError);
        return Result<uint32>::Failure(error);
    }

    if (launched.boundToParentJob) {
        Log::Warning(LogEditorFramework,
                     "The restarted Rocks Strata (process {Id}) stays in this process's job; it "
                     "ends when the job owner closes it",
                     launched.processId);
    }

    return Result<uint32>::Success(launched.processId);
}

Result<void> BuildProjectSwitchArguments(Span<const StringView> original, StringView descriptorPath,
                                         Array<StringView>& out) noexcept {
    out.Clear();
    if (descriptorPath.IsEmpty() || descriptorPath.StartsWith(RelaunchOptionPrefix)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = out.TryReserve(original.Size() + 1); !reserved) {
        return reserved;
    }

    for (const StringView argument : original) {
        // 시작 레벨은 지금 프로젝트의 경로다 — 다른 프로젝트에 넘기지 않는다(38장 세부 8).
        if (argument.StartsWith(RelaunchOptionPrefix) &&
            !argument.StartsWith(StartupLevelArgument)) {
            (void)out.TryPushBack(argument);
        }
    }

    (void)out.TryPushBack(descriptorPath);
    return Result<void>::Success();
}

Result<void> BuildRestartArguments(Span<const StringView> original, StringView descriptorPath,
                                   Array<StringView>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(original.Size() + 1); !reserved) {
        return reserved;
    }

    bool hasProject = false;
    for (const StringView argument : original) {
        hasProject = hasProject || !argument.StartsWith(RelaunchOptionPrefix);
        (void)out.TryPushBack(argument);
    }

    if (!hasProject && !descriptorPath.IsEmpty()) {
        (void)out.TryPushBack(descriptorPath);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
