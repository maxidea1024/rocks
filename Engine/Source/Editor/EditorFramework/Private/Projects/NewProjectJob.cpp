#include "NewProjectJob.h"

#include "../Shell/ShellProjectSwitch.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/Path.h>

namespace rocks::editor {

namespace {

// 출력이 상한을 이만큼 넘으면 앞을 버린다(줄마다 옮기지 않게).
constexpr usize OutputSlackBytes = 16 * 1024;

// 프로젝트 파일을 만드는 단계가 있는지다(`projectfiles`는 Windows에서만 돈다 —
// ProjectFiles 10.4절).
constexpr bool GeneratesProjectFiles = ROCKS_PLATFORM_WINDOWS;

} // namespace

NewProjectJob::NewProjectJob(Allocator& allocator, ProjectBuildProcess& process) noexcept
    : rebuild_(process), tool_(allocator), sdkRoot_(allocator), configuration_(allocator),
      name_(allocator), projectDirectory_(allocator), descriptor_(allocator), output_(allocator),
      failure_(allocator) {
}

NewProjectJob::~NewProjectJob() noexcept {
    if (!IsRunning()) {
        return;
    }

    // 도구가 제 뒤를 치울 시간을 준다(만들던 폴더를 지운다). 취소보다 빨리 만들었으면 onCreated가
    // 그 프로젝트를 남긴다. 그래도 돌면 process 소멸이 끝낸다.
    Log::Warning(LogEditorFramework,
                 "Creating the project {Name} is stopped because its window "
                 "closes",
                 name_.View());
    Cancel();
    rebuild_.WaitToFinish(*this, ShutdownWaitMilliseconds);
    if (rebuild_.State() == ProjectRebuildState::Running) {
        Log::Warning(LogEditorFramework,
                     "The project tool did not stop in {Milliseconds} ms and is ended; the folder "
                     "{Path} may be incomplete",
                     ShutdownWaitMilliseconds, projectDirectory_.View());
    }
}

void NewProjectJob::SetOnCreated(Delegate<void(StringView)>&& callback) noexcept {
    onCreated_ = Move(callback);
}

Result<void> NewProjectJob::Start(const NewProjectJobRequest& request) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    output_.Clear();
    failure_.Clear();
    state_ = NewProjectJobState::Idle;
    cancelRequested_ = false;
    created_ = false;
    stepDone_ = false;
    if (request.tool.IsEmpty() || request.sdkRoot.IsEmpty() ||
        request.templateDirectory.IsEmpty() || request.name.IsEmpty() ||
        request.location.IsEmpty() || request.configuration.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> kept = tool_.TryAssign(request.tool);
    if (kept) {
        kept = sdkRoot_.TryAssign(request.sdkRoot);
    }

    if (kept) {
        kept = configuration_.TryAssign(request.configuration);
    }

    if (kept) {
        kept = name_.TryAssign(request.name);
    }

    if (kept) {
        kept = projectDirectory_.TryAssign(request.location);
    }

    if (kept && !request.location.EndsWith("/")) {
        kept = projectDirectory_.TryAppend("/");
    }

    if (kept) {
        kept = projectDirectory_.TryAppend(request.name);
    }

    if (kept) {
        kept = ShellProjectSwitch::MakeDescriptorPath(
            name_.GetAllocator(), projectDirectory_.View(), name_.View(), descriptor_);
    }

    if (!kept) {
        return kept;
    }

    const ProjectRebuildRequest create{.tool = tool_.View(),
                                       .sdkRoot = sdkRoot_.View(),
                                       .projectName = name_.View(),
                                       .command = ProjectToolCommand::NewProject,
                                       .templateDirectory = request.templateDirectory,
                                       .destination = request.location};
    if (auto started = rebuild_.Start(create); !started) {
        Fail(rebuild_.FailureText().IsEmpty() ? ErrorCodeName(started.Error())
                                              : rebuild_.FailureText());
        return started;
    }

    state_ = NewProjectJobState::Creating;
    return Result<void>::Success();
}

void NewProjectJob::Tick() noexcept {
    if (!IsRunning()) {
        return;
    }

    rebuild_.Pump(*this);
    // 끝을 알리는 콜백 안에서는 다음 도구를 시작할 수 없어 여기서 한다.
    if (!stepDone_) {
        return;
    }

    stepDone_ = false;
    // 도구가 취소를 보기 전에 일을 마쳤다. 사용자가 그만두라고 했으므로 이어 가지 않는다.
    if (cancelRequested_) {
        state_ = NewProjectJobState::Cancelled;
    } else if (GeneratesProjectFiles && state_ == NewProjectJobState::Creating) {
        StartStep(ProjectToolCommand::ProjectFiles, NewProjectJobState::GeneratingFiles);
    } else if (state_ != NewProjectJobState::Building) {
        StartStep(ProjectToolCommand::Game, NewProjectJobState::Building);
    } else {
        state_ = NewProjectJobState::Succeeded;
    }
}

void NewProjectJob::Cancel() noexcept {
    if (!IsRunning() || cancelRequested_) {
        return;
    }

    cancelRequested_ = true;
    rebuild_.Cancel();
}

void NewProjectJob::StartStep(ProjectToolCommand command, NewProjectJobState state) noexcept {
    const ProjectRebuildRequest step{.tool = tool_.View(),
                                     .sdkRoot = sdkRoot_.View(),
                                     .projectDirectory = projectDirectory_.View(),
                                     .projectName = name_.View(),
                                     .configuration = configuration_.View(),
                                     .command = command};
    if (auto started = rebuild_.Start(step); !started) {
        Fail(rebuild_.FailureText().IsEmpty() ? ErrorCodeName(started.Error())
                                              : rebuild_.FailureText());
        return;
    }

    state_ = state;
}

void NewProjectJob::Fail(StringView reason) noexcept {
    state_ = NewProjectJobState::Failed;
    if (auto kept = failure_.TryAssign(reason); !kept) {
        Log::Warning(LogEditorFramework,
                     "The reason of the failed project could not be kept: "
                     "{Reason}",
                     reason);
    }
}

void NewProjectJob::OnOutputLine(StringView line, bool) noexcept {
    Result<void> kept = output_.TryAppend(line);
    if (kept) {
        kept = output_.TryAppend("\n");
    }

    if (!kept) {
        Log::Warning(LogEditorFramework, "A line of the project tool output could not be kept");
        return;
    }

    if (output_.ByteCount() <= MaxOutputBytes + OutputSlackBytes) {
        return;
    }

    // 줄 처음에서 자른다.
    String tail(output_.GetAllocator());
    if (tail.TryAssign(Output())) {
        output_ = Move(tail);
    }
}

void NewProjectJob::OnFinished(const ProjectRebuild& rebuild) noexcept {
    if (rebuild.State() == ProjectRebuildState::Succeeded) {
        stepDone_ = true;
        if (state_ == NewProjectJobState::Creating) {
            created_ = true;
            Log::Info(LogEditorFramework, "The project {Path} was created", descriptor_.View());
            onCreated_.ExecuteIfBound(descriptor_.View());
        }
    } else if (rebuild.State() == ProjectRebuildState::Cancelled) {
        state_ = NewProjectJobState::Cancelled;
    } else {
        Fail(rebuild.FailureText());
    }
}

StringView NewProjectJob::Output() const noexcept {
    const StringView all = output_.View();
    if (all.ByteCount() <= MaxOutputBytes) {
        return all;
    }

    const StringView last = all.SliceBytes(all.ByteCount() - MaxOutputBytes, MaxOutputBytes);
    const usize end = last.Find("\n", StringComparison::CaseSensitive);
    return end == StringView::NotFound ? last
                                       : last.SliceBytes(end + 1, last.ByteCount() - end - 1);
}

StringView NewProjectJob::LastLine() const noexcept {
    StringView all = output_.View();
    if (all.IsEmpty()) {
        return {};
    }

    all = all.SliceBytes(0, all.ByteCount() - 1);
    const usize start =
        all.Find("\n", StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
    return start == StringView::NotFound ? all
                                         : all.SliceBytes(start + 1, all.ByteCount() - start - 1);
}

} // namespace rocks::editor
