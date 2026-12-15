#include <Base/InitializerList.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/ProjectBuildLog.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>

namespace rocks::editor {
namespace {

// 빌드 도구 하위 명령과 선택지 이름이다(Rocks.Build.Cli `game` — Docs/Design/RocksStrata 30.4절 7,
// `sparks` — ScriptRuntime 33장 e2-D9).
constexpr StringView GameCommand = "game";
constexpr StringView SparksCommand = "sparks";
constexpr StringView SdkOption = "--sdk";
constexpr StringView ProjectOption = "--project";
constexpr StringView TargetOption = "--target";
constexpr StringView ConfigurationOption = "--configuration";
// 프로젝트 Editor 타깃 이름의 뒷말이다(STD121).
constexpr StringView EditorTargetSuffix = "Editor";
// 한 번 읽는 byte 수다.
constexpr usize ReadChunkBytes = 4096;
// Editor 타깃 이름 인자의 자리다(로그용).
constexpr usize TargetArgumentIndex = 6;

// text 안의 잘못된 UTF-8 byte를 '?'로 바꾼다(빌드 도구 자손이 OS 코드 페이지로 쓴 출력).
void ReplaceInvalidUtf8(char* text, usize bytes) noexcept {
    usize offset = 0;
    while (offset < bytes) {
        const usize invalid = StringView(text + offset, bytes - offset).FindInvalidUtf8();
        if (invalid == IndexNone) {
            return;
        }

        text[offset + invalid] = '?';
        offset += invalid + 1;
    }
}

// 명령의 하위 명령 이름이다.
StringView ProjectToolCommandName(ProjectToolCommand command) noexcept {
    return command == ProjectToolCommand::Sparks ? SparksCommand : GameCommand;
}

// 로그 문장의 일 이름이다("The {Work} succeeded").
StringView ProjectToolWorkName(ProjectToolCommand command) noexcept {
    return command == ProjectToolCommand::Sparks ? StringView("Sparks compile")
                                                 : StringView("project rebuild");
}

} // namespace

ProjectRebuild::ProjectRebuild(ProjectBuildProcess& process) noexcept
    : process_(process), log_(&LogProjectBuild) {
}

StringView ProjectRebuild::Argument(usize index) const noexcept {
    if (index >= argumentCount_) {
        return {};
    }

    return StringView(argumentText_ + argumentStarts_[index], argumentBytes_[index]);
}

StringView ProjectRebuild::LastLine(usize index) const noexcept {
    if (index >= lastLineCount_) {
        return {};
    }

    const usize slot = (lastLineStart_ + index) % LastLineCapacity;
    return StringView(lastLines_[slot], lastLineBytes_[slot]);
}

Result<void> ProjectRebuild::Start(const ProjectRebuildRequest& request) noexcept {
    if (state_ == ProjectRebuildState::Running) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (request.tool.IsEmpty() || request.sdkRoot.IsEmpty() || request.projectDirectory.IsEmpty() ||
        request.projectName.IsEmpty() || request.configuration.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 인자를 저장소에 잇는다. Editor 타깃 이름은 두 조각(이름 + Editor)을 한 인자로 잇는다.
    struct Piece {
        StringView first;
        StringView second;
    };

    const Piece pieces[CommandArgumentCount] = {
        {.first = ProjectToolCommandName(request.command), .second = {}},
        {.first = SdkOption, .second = {}},
        {.first = request.sdkRoot, .second = {}},
        {.first = ProjectOption, .second = {}},
        {.first = request.projectDirectory, .second = {}},
        {.first = TargetOption, .second = {}},
        {.first = request.projectName, .second = EditorTargetSuffix},
        {.first = ConfigurationOption, .second = {}},
        {.first = request.configuration, .second = {}},
    };

    usize used = 0;
    for (const Piece& piece : pieces) {
        if (piece.first.ByteCount() + piece.second.ByteCount() > sizeof(argumentText_) - used) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        used += piece.first.ByteCount() + piece.second.ByteCount();
    }

    used = 0;
    for (usize index = 0; index < CommandArgumentCount; ++index) {
        argumentStarts_[index] = used;
        for (const StringView part : {pieces[index].first, pieces[index].second}) {
            for (usize offset = 0; offset < part.ByteCount(); ++offset) {
                argumentText_[used++] = part.Data()[offset];
            }
        }

        argumentBytes_[index] = used - argumentStarts_[index];
    }

    argumentCount_ = CommandArgumentCount;
    command_ = request.command;
    log_ = request.log != nullptr ? request.log : &LogProjectBuild;

    cancelRequested_ = false;
    readFailed_ = false;
    exit_ = {};
    exitCode_ = 0;
    lineBytes_ = 0;
    lineTruncated_ = false;
    pendingCarriageReturn_ = false;
    lastLineStart_ = 0;
    lastLineCount_ = 0;
    failureBytes_ = 0;

    StringView arguments[ArgumentCapacity];
    for (usize index = 0; index < argumentCount_; ++index) {
        arguments[index] = Argument(index);
    }

    if (command_ == ProjectToolCommand::Sparks) {
        Log::Info(*log_, "Compiling the Sparks scripts of {Target} ({Configuration}) with {Tool}",
                  Argument(TargetArgumentIndex), request.configuration, request.tool);
    } else {
        Log::Info(*log_, "Rebuilding {Target} ({Configuration}) with {Tool}",
                  Argument(TargetArgumentIndex), request.configuration, request.tool);
    }

    const platform::FileStatus status =
        process_.Start(request.tool, Span<const StringView>(arguments, argumentCount_));
    if (!status) {
        char text[FailureTextBytes];
        FixedStringBuilder builder{Span<char>(text)};
        (void)builder.TryAppendFormat("Could not start the build tool '{}' ({}, OS error {})",
                                      request.tool, ErrorCodeName(FileErrorCode(status)),
                                      status.nativeError);
        SetFailure(builder.View());
        state_ = ProjectRebuildState::Failed;
        Log::Error(*log_, "{Reason}", FailureText());
        return Result<void>::Failure(FileErrorCode(status));
    }

    state_ = ProjectRebuildState::Running;
    return Result<void>::Success();
}

void ProjectRebuild::Pump(ProjectRebuildListener& listener) noexcept {
    if (state_ != ProjectRebuildState::Running) {
        return;
    }

    // 끝남을 읽기 전에 본다. 그러면 이 호출이 읽는 출력이 자식의 마지막 출력까지 담는다.
    const bool exited = process_.TryGetExit(exit_);
    const bool drained = ReadAvailable(listener);
    if (exited && drained) {
        Finish(listener);
    }
}

void ProjectRebuild::Cancel() noexcept {
    if (state_ != ProjectRebuildState::Running || cancelRequested_) {
        return;
    }

    cancelRequested_ = true;
    Log::Info(*log_, "Cancelling the {Work}", ProjectToolWorkName(command_));
    process_.Terminate();
}

bool ProjectRebuild::ReadAvailable(ProjectRebuildListener& listener) noexcept {
    char chunk[ReadChunkBytes];
    usize total = 0;
    while (total < MaxReadBytesPerPump) {
        const platform::FileTransfer read = process_.ReadOutput(Span<char>(chunk, ReadChunkBytes));
        for (usize index = 0; index < read.bytes; ++index) {
            AppendByte(listener, chunk[index]);
        }

        total += read.bytes;
        if (read.status.code == platform::FileCode::Success) {
            continue;
        }

        if (read.status.code == platform::FileCode::NoProgress ||
            read.status.code == platform::FileCode::EndOfFile) {
            return true;
        }

        // 읽기 실패는 다시 해도 나아지지 않는다. 도구를 끝내고 끝남을 기다린다.
        if (!readFailed_) {
            readFailed_ = true;
            char text[FailureTextBytes];
            FixedStringBuilder builder{Span<char>(text)};
            (void)builder.TryAppendFormat("Could not read the build tool output ({}, OS error {})",
                                          ErrorCodeName(FileErrorCode(read.status)),
                                          read.status.nativeError);
            SetFailure(builder.View());
            Log::Error(*log_, "{Reason}", FailureText());
            process_.Terminate();
        }

        return true;
    }

    return false;
}

void ProjectRebuild::AppendByte(ProjectRebuildListener& listener, char value) noexcept {
    if (value == '\n') {
        // 줄 끝 CR(CRLF)은 줄에 넣지 않는다. 칸 밖에서 본 CR은 pendingCarriageReturn_이다.
        if (!pendingCarriageReturn_ && lineBytes_ > 0 && line_[lineBytes_ - 1] == '\r' &&
            !lineTruncated_) {
            --lineBytes_;
        }

        EmitLine(listener);
        return;
    }

    if (pendingCarriageReturn_) {
        // 칸 밖 CR 뒤에 내용이 더 왔다. CR은 줄 끝이 아니라 잘린 내용이다.
        pendingCarriageReturn_ = false;
        lineTruncated_ = true;
    }

    if (lineBytes_ < MaxLineBytes) {
        line_[lineBytes_++] = value;
    } else if (value == '\r' && !lineTruncated_) {
        pendingCarriageReturn_ = true;
    } else {
        lineTruncated_ = true;
    }
}

void ProjectRebuild::EmitLine(ProjectRebuildListener& listener) noexcept {
    ReplaceInvalidUtf8(line_, lineBytes_);
    const StringView line(line_, lineBytes_);
    const bool truncated = lineTruncated_;

    const usize slot = (lastLineStart_ + lastLineCount_) % LastLineCapacity;
    for (usize index = 0; index < lineBytes_; ++index) {
        lastLines_[slot][index] = line_[index];
    }

    lastLineBytes_[slot] = lineBytes_;
    if (lastLineCount_ < LastLineCapacity) {
        ++lastLineCount_;
    } else {
        lastLineStart_ = (lastLineStart_ + 1) % LastLineCapacity;
    }

    if (truncated) {
        Log::Info(*log_, "{Line} [truncated]", line);
    } else {
        Log::Info(*log_, "{Line}", line);
    }

    listener.OnOutputLine(line, truncated);
    lineBytes_ = 0;
    lineTruncated_ = false;
    pendingCarriageReturn_ = false;
}

void ProjectRebuild::Finish(ProjectRebuildListener& listener) noexcept {
    if (lineBytes_ > 0 || lineTruncated_ || pendingCarriageReturn_) {
        EmitLine(listener);
    }

    char text[FailureTextBytes];
    FixedStringBuilder builder{Span<char>(text)};
    if (readFailed_) {
        state_ = ProjectRebuildState::Failed;
    } else if (cancelRequested_) {
        state_ = ProjectRebuildState::Cancelled;
        Log::Info(*log_, "The {Work} was cancelled", ProjectToolWorkName(command_));
    } else if (exit_.exited && exit_.code == 0) {
        state_ = ProjectRebuildState::Succeeded;
        Log::Info(*log_, "The {Work} succeeded", ProjectToolWorkName(command_));
    } else if (exit_.exited) {
        exitCode_ = exit_.code;
        (void)builder.TryAppendFormat("The build tool exited with code {}", exit_.code);
        SetFailure(builder.View());
        state_ = ProjectRebuildState::Failed;
        Log::Error(*log_, "{Reason}", FailureText());
    } else {
        (void)builder.TryAppendFormat("The build tool ended abnormally (code {})", exit_.code);
        SetFailure(builder.View());
        state_ = ProjectRebuildState::Failed;
        Log::Error(*log_, "{Reason}", FailureText());
    }

    listener.OnFinished(*this);
}

void ProjectRebuild::SetFailure(StringView text) noexcept {
    const StringView fitted = text.LeftBytesAtCodePoint(FailureTextBytes);
    for (usize index = 0; index < fitted.ByteCount(); ++index) {
        failure_[index] = fitted.Data()[index];
    }

    failureBytes_ = fitted.ByteCount();
}

} // namespace rocks::editor
