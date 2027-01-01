#include "NewProjectSelfTest.h"

#include "../Projects/CreatedProjectPaths.h"
#include "../Projects/NewProjectSession.h"
#include "../Projects/NewProjectView.h"
#include "../Projects/RecentProjects.h"
#include "ProjectsWindow.h"
#include "ShellCapture.h"
#include "ShellOutputFolder.h"
#include "ShellProjectSwitch.h"
#include "ShellSelfTestProject.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Input/InputEvent.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

constexpr StringView NewProjectWindowFileName = "NewProjectWindow.ppm";
constexpr StringView NewProjectBusyFileName = "NewProjectBusy.ppm";
constexpr StringView NewProjectFailedFileName = "NewProjectFailed.ppm";
// 가짜로 만들 프로젝트의 이름과, 정상 취소로 끝난 도구의 종료 코드다(ROCKS-BUILD-CANCELLED).
constexpr StringView SelfTestNewProjectName = "SelfTestGame";
constexpr uint32 ToolCancelledExitCode = 130;

// 대본대로 끝나는 가짜 도구다.
class ScriptedProjectTool final : public ProjectBuildProcess {
public:
    platform::FileStatus Start(StringView, Span<const StringView> arguments) noexcept override {
        ++starts;
        creates = !arguments.IsEmpty() && arguments[0] == "new-project";
        generates = !arguments.IsEmpty() && arguments[0] == "projectfiles";
        exited = false;
        output = {};
        return {};
    }

    platform::FileTransfer ReadOutput(Span<char> buffer) noexcept override {
        if (output.IsEmpty()) {
            return {.status = {.code = exited ? platform::FileCode::EndOfFile
                                              : platform::FileCode::NoProgress},
                    .bytes = 0};
        }

        const usize bytes = output.ByteCount() < buffer.Size() ? output.ByteCount() : buffer.Size();
        for (usize index = 0; index < bytes; ++index) {
            buffer[index] = output.Data()[index];
        }

        output = output.SliceBytes(bytes, output.ByteCount() - bytes);
        return {.status = {}, .bytes = bytes};
    }

    bool TryGetExit(ProjectBuildExit& exit) noexcept override {
        exit = {.exited = true, .code = code};
        return exited;
    }

    void RequestStop() noexcept override {
        ++stops;
    }

    bool WaitForExit(uint32) noexcept override {
        return exited;
    }

    void Terminate() noexcept override {
        Finish(1);
    }

    void Finish(uint32 value) noexcept {
        exited = true;
        code = value;
    }

    usize starts = 0;
    usize stops = 0;
    // 마지막으로 시작한 명령이 `new-project`인지, `projectfiles`인지다.
    bool creates = false;
    bool generates = false;
    bool exited = false;
    uint32 code = 0;
    StringView output{};
};

// 실패를 세며 로그로 남긴다.
class Checks {
public:
    bool Expect(bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "New Project self-test check failed: {Check}", what);
            passed_ = false;
        }

        return condition;
    }

    bool Passed() const noexcept {
        return passed_;
    }

private:
    bool passed_ = true;
};

void Capture(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow* window,
             StringView fileName, Checks& checks) noexcept {
    ShellImage image(allocator);
    const PixelRect empty{};
    if (!checks.Expect(window != nullptr && DrawShellFrames(windows) &&
                           CaptureShellWindow(windows, *window, image),
                       "the window is captured")) {
        return;
    }

    PixelRect body = empty;
    body.right = image.width;
    body.bottom = image.height;
    checks.Expect(HasMarksOnOwnBackground(image.View(), body), "the window is drawn");
    checks.Expect(WriteShellCapture(allocator, image, fileName), "the capture is written");
}

// 창에 Escape를 보낸다. 처리하면 참이다.
bool PressEscape(ui::UiWindow& window) noexcept {
    const input::InputEvent escape = input::InputEvent::KeyDown(input::Key::Escape);
    auto handled = window.App().RouteKey(0, escape);
    return handled && handled.Value();
}

// element 가운데를 눌렀다 뗀다.
bool ClickMiddle(ui::UiWindow& window, const ui::Element& element) noexcept {
    auto bounds = element.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    const Vec2 point{(bounds.Value().min.x + bounds.Value().max.x) * 0.5f,
                     (bounds.Value().min.y + bounds.Value().max.y) * 0.5f};
    auto down = window.App().RoutePointer({.type = ui::PointerEventType::Down, .position = point});
    auto up = window.App().RoutePointer({.type = ui::PointerEventType::Up, .position = point});
    return down && up;
}

bool IsShown(const ui::Element* element) noexcept {
    return element != nullptr && element->GetVisibility() == ui::Visibility::Visible;
}

NewProjectView* CurrentView(const ProjectsWindow& projects) noexcept {
    return projects.NewProject() != nullptr ? projects.NewProject()->View().Get() : nullptr;
}

} // namespace

bool CheckNewProjectWindow(Allocator& allocator, ui::UiWindowSet& windows,
                           ProjectsWindow& projects) noexcept {
    Checks checks;
    auto loaded = projects.Args().created.Load(SelfTestRecentFolder());
    checks.Expect(loaded.IsOk(), "the self-test project locations are read");
    const bool opened = projects.Open(ProjectsWindowMode::NewProject).IsOk();
    NewProjectView* view = CurrentView(projects);
    if (!checks.Expect(opened && view != nullptr && projects.Window() != nullptr &&
                           DrawShellFrames(windows),
                       "the New Project window opens")) {
        projects.Close();
        (void)DrawShellFrames(windows);
        return false;
    }

    checks.Expect(view->CategoryCount() >= 1 && view->TemplateCount() >= 1 &&
                      view->SelectedTemplate() != nullptr,
                  "the New Project window lists a template and selects the first one");
    checks.Expect(!view->Name().IsEmpty() && !view->Location().IsEmpty() &&
                      view->Problem() == NewProjectProblem::None && !IsShown(view->PlaceError()),
                  "the New Project window starts with a usable name and location");
    // 사람 없는 실행에는 도구가 없다.
    checks.Expect(IsShown(view->GlobalError()) && !view->CanCreate() &&
                      !view->CreateButton()->IsEnabled(),
                  "without a build tool Create is off and the window says why");
    String name(allocator);
    checks.Expect(name.TryAssign(view->Name()) && view->SetName("My Game") &&
                      view->Problem() == NewProjectProblem::NameHasSpace &&
                      IsShown(view->PlaceError()),
                  "a project name with a space is refused");
    Capture(allocator, windows, projects.Window(), NewProjectWindowFileName, checks);
    checks.Expect(view->SetName(name.View()) && view->Problem() == NewProjectProblem::None &&
                      !IsShown(view->PlaceError()),
                  "a good project name clears the error");

    // 다른 모드로 열면 창을 바꾼다(STD388). 닫힌 다음 Step에 새 창이 뜬다.
    checks.Expect(projects.Open(ProjectsWindowMode::OpenProject) && DrawShellFrames(windows) &&
                      projects.IsOpen() && projects.Mode() == ProjectsWindowMode::OpenProject &&
                      projects.View() != nullptr && projects.NewProject() == nullptr,
                  "Open Project replaces the New Project window");
    checks.Expect(projects.Open(ProjectsWindowMode::NewProject) && DrawShellFrames(windows) &&
                      projects.IsOpen() && projects.Mode() == ProjectsWindowMode::NewProject &&
                      projects.View() == nullptr && projects.NewProject() != nullptr,
                  "New Project replaces the Open Project window");
    checks.Expect(projects.Window() != nullptr && PressEscape(*projects.Window()) &&
                      !projects.IsOpen() && DrawShellFrames(windows) &&
                      projects.Window() == nullptr,
                  "Escape closes the New Project window");
    return checks.Passed();
}

bool CheckNewProjectCreate(Allocator& allocator, ui::UiWindowSet& windows,
                           ProjectsWindow& projects) noexcept {
    Checks checks;
    ScriptedProjectTool tool;
    projects.SetNewProjectTools({.tool = "SelfTest/Tool", .sdkRoot = "SelfTest", .process = &tool});
    ROCKS_ON_SCOPE_EXIT {
        // 가짜 도구를 쥔 창을 남기지 않는다.
        if (projects.Window() != nullptr) {
            tool.Finish(ToolCancelledExitCode);
            projects.Close();
            (void)DrawShellFrames(windows);
        }

        projects.SetNewProjectTools({});
    };

    // 만들 자리는 self-test 프로젝트 폴더다(가짜 도구라 아무것도 생기지 않는다).
    String descriptor(allocator);
    const bool made = ShellProjectSwitch::MakeDescriptorPath(allocator, SelfTestProjectFolder(),
                                                             SelfTestNewProjectName, descriptor)
                          .IsOk();
    auto directory = Path::Directory(descriptor.View());
    const StringView location = directory ? directory.Value() : StringView();
    const bool opened = made && projects.Open(ProjectsWindowMode::NewProject).IsOk();
    NewProjectView* view = CurrentView(projects);
    if (!checks.Expect(opened && view != nullptr && projects.Window() != nullptr &&
                           view->SetLocation(location) && view->SetName(SelfTestNewProjectName) &&
                           DrawShellFrames(windows),
                       "the New Project window opens with a tool")) {
        return false;
    }

    ui::UiWindow& window = *projects.Window();
    checks.Expect(view->CanCreate() && !IsShown(view->GlobalError()) &&
                      ClickMiddle(window, *view->CreateButton()) && tool.starts == 1 &&
                      tool.creates && view->IsBusy(),
                  "Create starts the new project command");
    tool.Finish(0);
    bool drawn = DrawShellFrames(windows);
    const bool generated = tool.generates;
    if (generated) {
        // 프로젝트 파일을 만드는 단계는 Windows에만 있다.
        tool.Finish(0);
        drawn = DrawShellFrames(windows) && drawn;
    }

    checks.Expect(drawn && tool.starts == (generated ? 3u : 2u) && !tool.creates &&
                      !tool.generates && projects.NewProject()->IsRunning(),
                  "the created project gets its project files and is built next");
    const RecentProjects& recent = projects.Args().recent;
    const CreatedProjectPaths& created = projects.Args().created;
    checks.Expect(recent.Count() >= 1 &&
                      RecentProjects::NameOf(recent.At(0).path.View()) == SelfTestNewProjectName &&
                      created.Count() == 1 && created.At(0) == location,
                  "the created project and its location are remembered");
    tool.output = "  Compiling SelfTestGame.cpp\n";
    Capture(allocator, windows, &window, NewProjectBusyFileName, checks);
    checks.Expect(!view->CanCreate() && !view->LocationBox()->IsEnabled() &&
                      projects.Open(ProjectsWindowMode::OpenProject) && projects.IsOpen() &&
                      projects.Mode() == ProjectsWindowMode::NewProject,
                  "a running project keeps its window and turns off the inputs");

    tool.output = "SelfTestGame.cpp(12): error C2065: 'Speed': undeclared identifier\n";
    tool.Finish(1);
    checks.Expect(DrawShellFrames(windows) && !projects.NewProject()->IsRunning() &&
                      !view->IsBusy() && projects.NewProject()->FailureDialog() != nullptr &&
                      projects.NewProject()->FailureDialog()->IsOpen(),
                  "a failed build shows the Create Project window");
    Capture(allocator, windows, windows.ActiveModalWindow(), NewProjectFailedFileName, checks);
    if (ui::CustomDialog* dialog = projects.NewProject()->FailureDialog(); dialog != nullptr) {
        checks.Expect(dialog->PressButton(0) && DrawShellFrames(windows) &&
                          windows.ActiveModalWindow() == nullptr,
                      "OK closes the Create Project window");
    }

    // 도는 동안의 Escape는 취소이고, 도구가 끝난 뒤 창이 닫힌다.
    const usize startsBefore = tool.starts;
    checks.Expect(ClickMiddle(window, *view->CreateButton()) && tool.starts == startsBefore + 1 &&
                      PressEscape(window) && tool.stops == 1 && DrawShellFrames(windows) &&
                      projects.Window() == &window && projects.IsOpen(),
                  "Escape cancels the running command and keeps the window until it ends");
    tool.Finish(ToolCancelledExitCode);
    checks.Expect(DrawShellFrames(windows) && projects.Window() == nullptr,
                  "the New Project window closes after the cancelled command ends");
    return checks.Passed();
}

} // namespace rocks::editor
