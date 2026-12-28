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
constexpr StringView NewProjectCommand = "new-project";
constexpr StringView ProjectFilesCommand = "projectfiles";
constexpr StringView SdkOption = "--sdk";
constexpr StringView ProjectOption = "--project";
constexpr StringView TargetOption = "--target";
constexpr StringView ConfigurationOption = "--configuration";
// `new-project`의 선택지다(ProjectFiles 11절).
constexpr StringView TemplateOption = "--template";
constexpr StringView NameOption = "--name";
constexpr StringView DestinationOption = "--destination";
constexpr StringView ProjectFilesOption = "--projectfiles";
constexpr StringView ProjectFilesOff = "off";
// 러너의 정상 취소 신호다(입력 끝 — Rocks.Build.Cli CancelSignal, 32.122절 M1).
constexpr StringView CancelSignalOption = "--cancel-signal";
constexpr StringView CancelSignalStandardInput = "stdin";
// 구조 출력·은퇴 선택지다(러너 b-D1).
constexpr StringView FormatOption = "--format";
constexpr StringView JsonFormat = "json";
constexpr StringView RetireIdsOption = "--retire-ids";
constexpr char RetireIdSeparator = ',';
// 프로젝트 Editor 타깃 이름의 뒷말이다(STD121).
constexpr StringView EditorTargetSuffix = "Editor";
// 한 번 읽는 byte 수다.
constexpr usize ReadChunkBytes = 4096;
// `game`·`sparks`의 Editor 타깃 이름 인자의 자리다(로그용).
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
    switch (command) {
    case ProjectToolCommand::Sparks:
        return SparksCommand;
    case ProjectToolCommand::NewProject:
        return NewProjectCommand;
    case ProjectToolCommand::ProjectFiles:
        return ProjectFilesCommand;
    default:
        return GameCommand;
    }
}

// 로그 문장의 일 이름이다("The {Work} succeeded").
StringView ProjectToolWorkName(ProjectToolCommand command) noexcept {
    switch (command) {
    case ProjectToolCommand::Sparks:
        return "Sparks compile";
    case ProjectToolCommand::NewProject:
        return "project creation";
    case ProjectToolCommand::ProjectFiles:
        return "project file generation";
    default:
        return "project rebuild";
    }
}

// 명령이 쓰는 칸이 모두 찼는지다. 구조 출력은 Editor 타깃을 만드는 명령만 한다.
bool HasRequiredFields(const ProjectRebuildRequest& request) noexcept {
    if (request.tool.IsEmpty() || request.sdkRoot.IsEmpty() || request.projectName.IsEmpty()) {
        return false;
    }

    switch (request.command) {
    case ProjectToolCommand::NewProject:
        return !request.templateDirectory.IsEmpty() && !request.destination.IsEmpty() &&
               !request.structuredOutput;
    case ProjectToolCommand::ProjectFiles:
        return !request.projectDirectory.IsEmpty() && !request.structuredOutput;
    default:
        return !request.projectDirectory.IsEmpty() && !request.configuration.IsEmpty();
    }
}

// 은퇴 항목 모양을 본다(32.119절 c1-D1·32.120절 N3): `<kind>:<키>`이고 kind가 넷 중 하나이며
// 키가 비지 않고 쉼표가 없어야 한다.
bool IsRetireIdShape(StringView entry) noexcept {
    const usize colon = entry.Find(":", StringComparison::CaseSensitive);
    if (colon == StringView::NotFound || colon + 1 == entry.ByteCount()) {
        return false;
    }

    const StringView kind = entry.SliceBytes(0, colon);
    if (kind != "type" && kind != "field" && kind != "subobject" && kind != "enumCase") {
        return false;
    }

    for (usize index = 0; index < entry.ByteCount(); ++index) {
        if (entry.Data()[index] == RetireIdSeparator) {
            return false;
        }
    }

    return true;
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

    if (!HasRequiredFields(request)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (request.retireIds.Size() > MaxRetireIdsPerCompile) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    usize retireBytes = 0;
    for (const StringView entry : request.retireIds) {
        if (request.command != ProjectToolCommand::Sparks || !IsRetireIdShape(entry)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (entry.ByteCount() > MaxRetireIdBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        retireBytes += entry.ByteCount() + 1;
    }

    // 인자를 저장소에 잇는다. Editor 타깃 이름은 두 조각(이름 + Editor)을 한 인자로 잇는다. 은퇴
    // 목록은 마지막 인자 하나로 따로 잇는다.
    struct Piece {
        StringView first;
        StringView second;
    };

    Piece pieces[ArgumentCapacity]{};
    usize count = 0;
    const auto add = [&pieces, &count](StringView first, StringView second = {}) noexcept {
        pieces[count++] = {.first = first, .second = second};
    };
    add(ProjectToolCommandName(request.command));
    add(SdkOption);
    add(request.sdkRoot);
    if (request.command == ProjectToolCommand::NewProject) {
        add(TemplateOption);
        add(request.templateDirectory);
        add(NameOption);
        add(request.projectName);
        add(DestinationOption);
        add(request.destination);
        add(ProjectFilesOption);
        add(ProjectFilesOff);
    } else {
        add(ProjectOption);
        add(request.projectDirectory);
        if (request.command != ProjectToolCommand::ProjectFiles) {
            add(TargetOption);
            add(request.projectName, EditorTargetSuffix);
            add(ConfigurationOption);
            add(request.configuration);
        }
    }

    add(CancelSignalOption);
    add(CancelSignalStandardInput);
    if (request.structuredOutput) {
        add(FormatOption);
        add(JsonFormat);
    }

    const bool retires = !request.retireIds.IsEmpty();
    if (retires) {
        add(RetireIdsOption);
    }

    usize used = retireBytes;
    for (usize index = 0; index < count; ++index) {
        const Piece& piece = pieces[index];
        if (piece.first.ByteCount() + piece.second.ByteCount() > sizeof(argumentText_) - used) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        used += piece.first.ByteCount() + piece.second.ByteCount();
    }

    used = 0;
    for (usize index = 0; index < count; ++index) {
        argumentStarts_[index] = used;
        for (const StringView part : {pieces[index].first, pieces[index].second}) {
            for (usize offset = 0; offset < part.ByteCount(); ++offset) {
                argumentText_[used++] = part.Data()[offset];
            }
        }

        argumentBytes_[index] = used - argumentStarts_[index];
    }

    if (retires) {
        // `<항목>,<항목>…` 한 인자다(앞에서 크기를 셌다).
        argumentStarts_[count] = used;
        for (usize entry = 0; entry < request.retireIds.Size(); ++entry) {
            if (entry > 0) {
                argumentText_[used++] = RetireIdSeparator;
            }

            const StringView text = request.retireIds[entry];
            for (usize offset = 0; offset < text.ByteCount(); ++offset) {
                argumentText_[used++] = text.Data()[offset];
            }
        }

        argumentBytes_[count] = used - argumentStarts_[count];
        ++count;
    }

    argumentCount_ = count;
    command_ = request.command;
    structured_ = request.structuredOutput;
    lineLimit_ = structured_ ? MaxStructuredLineBytes : MaxLineBytes;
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

    if (command_ == ProjectToolCommand::NewProject) {
        Log::Info(*log_, "Creating the project {Name} in {Directory} with {Tool}",
                  request.projectName, request.destination, request.tool);
    } else if (command_ == ProjectToolCommand::ProjectFiles) {
        Log::Info(*log_, "Generating the project files of {Name} in {Directory} with {Tool}",
                  request.projectName, request.projectDirectory, request.tool);
    } else if (command_ == ProjectToolCommand::Sparks) {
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
    process_.RequestStop();
}

void ProjectRebuild::WaitToFinish(ProjectRebuildListener& listener,
                                  uint32 maxMilliseconds) noexcept {
    const uint32 slices = maxMilliseconds / WaitSliceMilliseconds;
    for (uint32 slice = 0; slice < slices && state_ == ProjectRebuildState::Running; ++slice) {
        Pump(listener);
        if (state_ != ProjectRebuildState::Running) {
            return;
        }

        (void)process_.WaitForExit(WaitSliceMilliseconds);
    }

    // 마지막 기다림 뒤의 끝과 남은 출력을 거둔다.
    if (state_ == ProjectRebuildState::Running) {
        Pump(listener);
    }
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

    if (lineBytes_ < lineLimit_) {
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

    // 고리는 앞 MaxLineBytes만 담는다(구조 출력의 긴 줄 — code point 경계에서 자름).
    const StringView kept = line.LeftBytesAtCodePoint(MaxLineBytes);
    const usize slot = (lastLineStart_ + lastLineCount_) % LastLineCapacity;
    for (usize index = 0; index < kept.ByteCount(); ++index) {
        lastLines_[slot][index] = kept.Data()[index];
    }

    lastLineBytes_[slot] = kept.ByteCount();
    if (lastLineCount_ < LastLineCapacity) {
        ++lastLineCount_;
    } else {
        lastLineStart_ = (lastLineStart_ + 1) % LastLineCapacity;
    }

    // 구조 출력의 줄은 listener가 해석해 남긴다(32.119절 c1-D2).
    if (!structured_ && truncated) {
        Log::Info(*log_, "{Line} [truncated]", line);
    } else if (!structured_) {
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
    // 완료가 늦은 취소를 이긴다(32.123절 N1 — 러너가 일을 마친 뒤 신호를 보면 0으로 끝난다).
    if (readFailed_) {
        state_ = ProjectRebuildState::Failed;
    } else if (exit_.exited && exit_.code == 0) {
        state_ = ProjectRebuildState::Succeeded;
        Log::Info(*log_, "The {Work} succeeded", ProjectToolWorkName(command_));
    } else if (cancelRequested_) {
        state_ = ProjectRebuildState::Cancelled;
        Log::Info(*log_, "The {Work} was cancelled", ProjectToolWorkName(command_));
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
