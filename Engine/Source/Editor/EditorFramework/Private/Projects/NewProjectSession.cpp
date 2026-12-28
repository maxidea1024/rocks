#include "NewProjectSession.h"

#include "../Shell/ShellProjectSwitch.h"
#include "CreatedProjectPaths.h"
#include "NewProjectFailureDialog.h"
#include "NewProjectView.h"
#include "RecentProjects.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>
#include <DesktopDialogs/OpenDirectoryDialog.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Projects/EngineDirectory.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/TileView.h>
#include <UiWindowHost/Window/UiWindow.h>

namespace rocks::editor {

namespace {

// 엔진 폴더와 문서 폴더 경로를 받을 칸 크기다.
constexpr usize NewProjectPathBytes = 4096;

constexpr TextLiteral NewProjectBrowseTitleText =
    Loc("Shell.NewProject.BrowseTitle", "Choose a Project Location");
constexpr TextLiteral NewProjectCreatingText =
    Loc("Shell.NewProject.Creating", "Creating project...");
constexpr TextLiteral NewProjectGeneratingText =
    Loc("Shell.NewProject.Generating", "Generating project files...");
constexpr TextLiteral NewProjectBuildingText =
    Loc("Shell.NewProject.Building", "Building {Name}...");
constexpr TextLiteral NewProjectBuildingLineText =
    Loc("Shell.NewProject.BuildingLine", "Building {Name}... {Line}");
constexpr TextLiteral NewProjectCancellingText =
    Loc("Shell.NewProject.Cancelling", "Cancelling...");

// location과 그 위 폴더 가운데 있는 첫 폴더다(없는 폴더로는 폴더 대화상자가 열리지 않는다). 없으면
// 빈 글이고, 대화상자가 처음 자리를 고른다. location을 빌린다.
StringView NearestExistingProjectFolder(StringView location) noexcept {
    StringView folder = location;
    while (!folder.IsEmpty()) {
        bool exists = false;
        if (platform::PhysicalFileSystem().DirectoryExists(folder.Data(), folder.ByteCount(),
                                                           exists) &&
            exists) {
            return folder;
        }

        const auto parent = Path::Parent(folder);
        if (!parent || parent.Value().ByteCount() >= folder.ByteCount()) {
            break;
        }

        folder = parent.Value();
    }

    return {};
}

} // namespace

NewProjectSession::NewProjectSession(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                     RecentProjects& recent, CreatedProjectPaths& created,
                                     ShellProjectSwitch& projects,
                                     ui::VectorImageAtlas& images) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), recent_(recent), created_(created),
      projects_(projects), images_(images), configuration_(allocator), location_(allocator),
      shownLine_(allocator) {
}

NewProjectSession::~NewProjectSession() noexcept {
    // 창이 본체를 조금 더 쥘 수 있다. 본체가 이 객체를 부르지 않게 끊는다.
    if (view_) {
        view_->ClearCallbacks();
    }

    // 돌던 만들기를 끝낸다. 그사이 다 만든 프로젝트를 최근 목록에 넣으므로 다른 멤버보다 먼저다.
    job_.Reset();
}

Result<void> NewProjectSession::Initialize(NewProjectSessionArgs&& args) noexcept {
    if (view_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto kept = configuration_.TryAssign(args.configuration); !kept) {
        return kept;
    }

    ProjectBuildProcess* process = args.tools.process;
    if (process != nullptr) {
        tool_ = args.tools.tool;
        sdkRoot_ = args.tools.sdkRoot;
    } else {
        process = &platformProcess_;
        if (auto found = FindSdkBuildTool(args.executablePath, foundTool_); found) {
            tool_ = foundTool_.Tool();
            sdkRoot_ = foundTool_.SdkRoot();
        } else {
            Log::Info(LogEditorFramework,
                      "Creating a project is off: no SDK build tool was found above '{Path}' "
                      "({Error})",
                      args.executablePath, ErrorCodeName(found.Error()));
        }
    }

    auto job = UniquePtr<NewProjectJob>::TryMake(allocator_, allocator_, *process);
    auto view =
        SharedPtr<NewProjectView>::TryMake(allocator_, allocator_, shaper_, created_, images_);
    if (!job || !view) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    char engine[NewProjectPathBytes];
    char documents[NewProjectPathBytes];
    usize documentsBytes = 0;
    auto engineBytes = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!engineBytes) {
        Log::Warning(LogEditorFramework,
                     "The engine folder was not found ({Error}); no project templates are listed",
                     ErrorCodeName(engineBytes.Error()));
    }

    const platform::FileStatus status = platform::GetStandardDirectory(
        platform::StandardDirectory::Documents, documents, sizeof(documents), documentsBytes);
    if (!status) {
        documentsBytes = 0;
        Log::Warning(LogEditorFramework,
                     "The documents folder was not found ({Error}); the project location may start "
                     "empty",
                     ErrorCodeName(FileErrorCode(status)));
    }

    NewProjectSession* self = this;
    if (auto ready = view.Value()->Initialize(
            {.engineDirectory = StringView(engine, engineBytes ? engineBytes.Value() : 0),
             .documentsDirectory = StringView(documents, documentsBytes),
             .sdkRoot = sdkRoot_,
             .hasBuildTool = !tool_.IsEmpty(),
             .onCreate = Delegate<void()>::CreateLambda([self]() noexcept { self->Create(); }),
             .onCancel = Delegate<void()>::CreateLambda([self]() noexcept {
                 if (self->RequestClose()) {
                     self->onClose_.ExecuteIfBound();
                 }
             }),
             .onBrowse = Delegate<void()>::CreateLambda([self]() noexcept { self->Browse(); })});
        !ready) {
        view.Value()->ClearCallbacks();
        return ready;
    }

    job.Value()->SetOnCreated(Delegate<void(StringView)>::CreateLambda(
        [self](StringView descriptor) noexcept { self->KeepCreated(descriptor); }));
    onClose_ = Move(args.onClose);
    job_ = Move(job.Value());
    view_ = view.Value();
    return Result<void>::Success();
}

Result<void> NewProjectSession::AttachWindow(ui::UiWindow& window) noexcept {
    if (!view_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    NewProjectSession* self = this;
    auto timer = window.App().StartTimer(
        view_, NewProjectValidateInterval,
        Delegate<void()>::CreateLambda([self]() noexcept { self->view_->Validate(); }));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    validateTimer_ = timer.Value();
    window_ = &window;
    // 키보드만으로 고를 수 있게 템플릿 목록에 초점을 둔다(UE SetFocus — 템플릿 타일).
    if (auto focused = window.App().SetFocus(0, *view_->Templates()); !focused) {
        Log::Info(LogEditorFramework, "The project template list could not take focus ({Error})",
                  ErrorCodeName(focused.Error()));
    }

    return Result<void>::Success();
}

void NewProjectSession::Create() noexcept {
    const ProjectTemplate* selected = view_->SelectedTemplate();
    if (!view_->CanCreate() || selected == nullptr || window_ == nullptr || IsRunning()) {
        return;
    }

    // 기술자 경로 규칙('/' 구분, '.'·'..' 없음)으로 바꾼다.
    auto location = Path::Normalize(allocator_, view_->Location());
    if (!location) {
        Log::Warning(LogEditorFramework, "The project location '{Path}' is not usable ({Error})",
                     view_->Location(), ErrorCodeName(location.Error()));
        return;
    }

    location_ = Move(location.Value());
    // 도구가 도는 동안 입력이 없어도 창이 돌게 한다(출력과 끝은 Tick이 읽는다).
    auto timer = window_->App().StartTimer(view_, NewProjectPollInterval,
                                           Delegate<void()>::CreateLambda([]() noexcept {}));
    if (!timer) {
        Log::Error(LogEditorFramework, "The project could not be created ({Error})",
                   ErrorCodeName(timer.Error()));
        return;
    }

    pollTimer_ = timer.Value();
    shownState_ = NewProjectJobState::Idle;
    shownLine_.Clear();
    Log::Info(LogEditorFramework,
              "Creating the project {Name} in {Path} from the template {Template}", view_->Name(),
              location_.View(), selected->templateName.View());
    auto started = job_->Start({.tool = tool_,
                                .sdkRoot = sdkRoot_,
                                .templateDirectory = selected->directory.View(),
                                .name = view_->Name(),
                                .location = location_.View(),
                                .configuration = configuration_.View()});
    if (!started) {
        Log::Error(LogEditorFramework, "The project tool could not be started ({Error})",
                   ErrorCodeName(started.Error()));
        Fail(ErrorCodeName(started.Error()));
        return;
    }

    view_->SetBusy(true);
    ShowProgress();
}

void NewProjectSession::Tick() noexcept {
    // 끝난 만들기는 한 번만 처리한다(pollTimer_가 도는 동안의 표시다).
    if (!pollTimer_) {
        return;
    }

    job_->Tick();
    if (job_->IsRunning()) {
        ShowProgress();
        return;
    }

    pollTimer_.Reset();
    Finish();
}

void NewProjectSession::ShowProgress() noexcept {
    const NewProjectJobState state = job_->State();
    if (job_->IsCancelRequested()) {
        view_->SetStatus(NewProjectCancellingText);
        return;
    }

    if (state != NewProjectJobState::Building) {
        if (shownState_ != state) {
            view_->SetStatus(state == NewProjectJobState::Creating ? NewProjectCreatingText
                                                                   : NewProjectGeneratingText);
        }

        shownState_ = state;
        return;
    }

    const StringView line = job_->LastLine();
    if (shownState_ == state && line == shownLine_.View()) {
        return;
    }

    // 단계가 바뀐 바로 뒤의 마지막 줄은 앞 단계의 것이라 보이지 않는다.
    const bool showsLine = shownState_ == state && !line.IsEmpty();
    shownState_ = state;
    if (auto kept = shownLine_.TryAssign(line); !kept) {
        shownLine_.Clear();
    }

    const Text name = Text::FromValue(job_->Name());
    view_->SetStatus(showsLine ? NewProjectBuildingLineText.Format(
                                     {{"Name", name}, {"Line", Text::FromValue(line)}})
                               : NewProjectBuildingText.Format({{"Name", name}}));
}

void NewProjectSession::KeepCreated(StringView descriptor) noexcept {
    recent_.Remember(descriptor);
    auto kept = created_.Add(location_.View());
    if (kept) {
        kept = created_.Save();
    }

    if (!kept) {
        Log::Warning(LogEditorFramework,
                     "The project location {Path} could not be remembered ({Error})",
                     location_.View(), ErrorCodeName(kept.Error()));
    }
}

void NewProjectSession::Finish() noexcept {
    switch (job_->State()) {
    case NewProjectJobState::Succeeded:
        // 창을 먼저 닫는다. 바꾸기는 저장 물음을 열 수 있고, 취소해도 프로젝트는 최근 목록에 있다.
        Log::Info(LogEditorFramework, "The project {Path} is ready", job_->DescriptorPath());
        onClose_.ExecuteIfBound();
        projects_.SwitchTo(job_->DescriptorPath());
        return;
    case NewProjectJobState::Cancelled:
        Log::Info(LogEditorFramework, "Creating the project {Name} was cancelled", job_->Name());
        onClose_.ExecuteIfBound();
        return;
    default:
        Fail({});
        return;
    }
}

void NewProjectSession::Fail(StringView fallbackReason) noexcept {
    pollTimer_.Reset();
    view_->SetBusy(false);
    const StringView reason = job_->FailureText().IsEmpty() ? fallbackReason : job_->FailureText();
    auto shown = OpenNewProjectFailure(allocator_, shaper_, *view_, reason, job_->Output());
    if (!shown) {
        Log::Error(LogEditorFramework,
                   "Creating the project {Name} failed ({Reason}), and the reason could not be "
                   "shown ({Error})",
                   job_->Name(), reason, ErrorCodeName(shown.Error()));
        return;
    }

    failureDialog_ = shown.Value();
}

bool NewProjectSession::RequestClose() noexcept {
    if (!IsRunning()) {
        return true;
    }

    job_->Cancel();
    ShowProgress();
    return false;
}

void NewProjectSession::Browse() noexcept {
    // OS 대화상자는 창 호스트가 이번 프레임을 낸 뒤 연다(23장 STD59).
    const ui::UiHostServices* host = view_->FindUiHostServices();
    ui::SystemModalService* service = host != nullptr ? host->SystemModal().Get() : nullptr;
    const auto self = SharedFromThis();
    Result<void> posted = service == nullptr ? Result<void>::Failure(ErrorCode::Unsupported)
                                             : service->Post(ui::SystemModalTask::CreateWeak(
                                                   self, &NewProjectSession::ShowBrowseDialog));
    if (!posted) {
        Log::Warning(LogEditorFramework, "The folder dialog could not be opened ({Error})",
                     ErrorCodeName(posted.Error()));
    }
}

void NewProjectSession::ShowBrowseDialog(const ui::SystemModalOwner& owner) noexcept {
    String title(allocator_);
    String directory(allocator_);
    Result<void> picked = projects_.ResolveDialogText(NewProjectBrowseTitleText, title);
    if (picked) {
        auto chosen = desktop_dialogs::ShowOpenDirectoryDialog(
            allocator_,
            {.parent = {.window = owner.window, .instance = owner.instance},
             .title = title.View(),
             .initialDirectory = NearestExistingProjectFolder(view_->Location())},
            directory);
        if (chosen && !chosen.Value()) {
            return;
        }

        picked = chosen ? Result<void>::Success() : Result<void>::Failure(chosen.Error());
    }

    if (picked) {
        auto normalized = Path::NormalizeFilename(allocator_, directory.View());
        picked = normalized ? view_->SetLocation(normalized.Value().View())
                            : Result<void>::Failure(normalized.Error());
    }

    if (!picked) {
        Log::Warning(LogEditorFramework, "A project location could not be chosen ({Error})",
                     ErrorCodeName(picked.Error()));
    }
}

} // namespace rocks::editor
