#include <Core/Diagnostics/Log.h>
#include <EditorBackend/ProjectBuild/PlatformProjectBuildProcess.h>
#include <EditorBackend/ProjectBuild/ProjectBuildLog.h>

namespace rocks::editor {

platform::FileStatus PlatformProjectBuildProcess::Start(StringView tool,
                                                        Span<const StringView> arguments) noexcept {
    if (process_.IsStarted()) {
        // 돌던 자식이 끝났으면 닫고 다시 시작한다. 아직 돌면 거부한다.
        if (process_.Wait(0) != platform::WaitResult::Signaled) {
            return {.code = platform::FileCode::AlreadyOpen, .nativeError = 0};
        }

        process_.Close();
    }

    if (arguments.Size() > MaxArguments) {
        return {.code = platform::FileCode::InvalidArgument, .nativeError = 0};
    }

    platform::ProcessArgument converted[MaxArguments];
    for (usize index = 0; index < arguments.Size(); ++index) {
        converted[index] = {.text = arguments[index].Data(), .bytes = arguments[index].ByteCount()};
    }

    const platform::ProcessStartInfo info{
        .executable = tool.Data(),
        .executableBytes = tool.ByteCount(),
        .arguments = converted,
        .argumentCount = arguments.Size(),
        .workingDirectory = nullptr,
        .workingDirectoryBytes = 0,
        .input = platform::ProcessStreamMode::Pipe,
        .output = platform::ProcessStreamMode::Pipe,
        .error = platform::ProcessStreamMode::Pipe,
        .mergeErrorIntoOutput = true,
        .priority = platform::ProcessPriority::Normal,
    };
    return process_.Start(info);
}

platform::FileTransfer PlatformProjectBuildProcess::ReadOutput(Span<char> buffer) noexcept {
    return process_.Read(platform::ProcessStream::Output, buffer.Data(), buffer.Size(), 0);
}

bool PlatformProjectBuildProcess::TryGetExit(ProjectBuildExit& exit) noexcept {
    if (!process_.IsStarted() || process_.Wait(0) != platform::WaitResult::Signaled) {
        return false;
    }

    platform::ProcessExit observed;
    if (!process_.GetExit(observed)) {
        return false;
    }

    exit = {.exited = observed.kind == platform::ProcessExitKind::Exited, .code = observed.code};
    return true;
}

void PlatformProjectBuildProcess::RequestStop() noexcept {
    if (!process_.IsStarted()) {
        return;
    }

    // 이미 닫았으면 NotOpen이다(두 번째 요청 — 할 일이 없다).
    if (const platform::FileStatus status = process_.CloseInput();
        !status && status.code != platform::FileCode::NotOpen) {
        Log::Warning(
            LogProjectBuild,
            "Could not signal the build tool to stop (file code {Code}, OS error {Native})",
            static_cast<uint32>(status.code), status.nativeError);
    }
}

bool PlatformProjectBuildProcess::WaitForExit(uint32 milliseconds) noexcept {
    return process_.IsStarted() && process_.Wait(milliseconds) == platform::WaitResult::Signaled;
}

void PlatformProjectBuildProcess::Terminate() noexcept {
    if (process_.IsStarted()) {
        if (const platform::FileStatus status = process_.Terminate(); !status) {
            Log::Warning(LogProjectBuild,
                         "Could not terminate the build tool (file code {Code}, OS error {Native})",
                         static_cast<uint32>(status.code), status.nativeError);
        }
    }
}

} // namespace rocks::editor
