#include "HomeSelfTest.h"

#include "HomeTiles.h"
#include "HomeView.h"
#include "../Projects/RecentProjects.h"
#include "../Shell/NewProjectSelfTest.h"
#include "../Shell/ProjectsWindow.h"
#include "../Shell/ShellCapture.h"
#include "../Shell/ShellExit.h"
#include "../Shell/ShellPixelChecks.h"
#include "../Shell/ShellProjectSwitch.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/StartupProject.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Input/InputEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 홈 창 캡처 파일 이름이다(ShellSnapshotDirectory 안).
constexpr StringView HomeWindowFileName = "HomeWindow.ppm";
constexpr StringView HomeWindowEmptyFileName = "HomeWindowEmpty.ppm";
constexpr StringView HomeWindowStartupFileName = "HomeWindowStartup.ppm";

// element 가운데를 눌렀다 뗀다(왼쪽 단추). 둘 다 전달되면 참이다.
bool ClickCenter(ui::UiWindow& window, const ui::Element& element) noexcept {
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

// window를 캡처해 view 영역에 그림이 있는지 보고 fileName에 쓴다.
void CaptureHome(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& window,
                 const ui::Element& area, StringView fileName, const auto& expect) noexcept {
    ShellImage image(allocator);
    if (!DrawShellFrames(windows) || !CaptureShellWindow(windows, window, image)) {
        expect(false, "the home window is captured");
        return;
    }

    auto bounds = area.GetGeometry().WindowBounds();
    const PixelRect rect =
        bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
    expect(HasMarksOnOwnBackground(image.View(), rect), "the recent project area is drawn");
    expect(WriteShellCapture(allocator, image, fileName), "the home window capture is written");
}

} // namespace

int32 RunHomeSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& home,
                      HomeView& view, ProjectsWindow& projectsWindow, RecentProjects& recent,
                      const ShellProjectSwitch& projects, StartupProject& startup) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Home self-test check failed: {Check}", what);
            passed = false;
        }
    };

    if (!DrawShellFrames(windows)) {
        return ExitCode(ShellExit::SelfTestFailed);
    }

    // 창 하나(홈 창 — 주 창 재료 없음)와 제목이다.
    Array<ui::UiWindow*> list(allocator);
    expect(windows.CollectWindows(list).IsOk() && list.Size() == 1 && list[0] == &home &&
               home.IsPrimary() && home.Content().Get() == &view,
           "the home window is the only window and holds the home view");
    expect(!home.Title().IsEmpty(), "the home window has its title");
    HomeTiles* tiles = view.Tiles();
    if (tiles == nullptr || tiles->Tiles() == nullptr) {
        expect(false, "the home view has its recent project tiles");
        return ExitCode(ShellExit::SelfTestFailed);
    }

    // 타일 둘: 첫째 있음·"Current"·처음 고름, 둘째 없음.
    expect(tiles->Count() == 2 && !tiles->IsMissing(0) && tiles->IsCurrentEngine(0) &&
               tiles->IsMissing(1) && !tiles->IsCurrentEngine(1) && !tiles->IsEmptyTextShown(),
           "the home tiles list the self-test project and the missing project");
    expect(tiles->Count() == 2 && tiles->TileContent(1).version.SourcePattern() == "?",
           "the missing project tile shows the unknown version label");
    expect(tiles->SelectedIndex() == 0 && tiles->CanOpenSelected(),
           "the first tile is selected and can be opened");
    expect(tiles->Select(1).IsOk() && !tiles->CanOpenSelected() &&
               !tiles->CanShowSelectedInFileManager(),
           "a missing project tile cannot be opened or shown in the file manager");
    expect(tiles->Select(0).IsOk(), "the first tile is selected again");
    expect(tiles->MakeToolTip(0).IsOk() && tiles->MakeToolTip(1).IsOk(),
           "the home tiles make their tooltips");
    expect(view.NewProjectButton() != nullptr && view.NewProjectButton()->IsEnabled() &&
               view.MyProjectsButton() != nullptr && view.MyProjectsButton()->IsEnabled() &&
               view.SeeAllProjectsButton() != nullptr,
           "New Project and My Projects are on");

    // 열기는 바꾸기가 꺼져 있어(실행 파일 경로 없음) 아무것도 띄우지 않는다.
    expect(!projects.CanSwitch(), "the home self-test cannot start another process");
    tiles->OpenSelected();
    expect(windows.CollectWindows(list).IsOk() && list.Size() == 1,
           "opening a tile in the self-test leaves the home window alone");

    // 문맥 메뉴가 프로젝트 이름 머리와 두 항목으로 열린다.
    const bool menuOpened = tiles->OpenContextMenu(Vec2{}, 0).IsOk();
    expect(menuOpened && tiles->ContextMenu() != nullptr && tiles->ContextMenu()->IsOpen(),
           "the recent project menu opens");
    if (menuOpened && tiles->ContextMenu() != nullptr) {
        tiles->ContextMenu()->Close();
    }

    CaptureHome(allocator, windows, home, *tiles, HomeWindowFileName, expect);

    // "Load on Startup"은 Home Panel로 시작하고 고르면 바로 바뀐다(목록은 콤보 위로 펼친다).
    ui::TextComboBox* startupCombo = view.StartupCombo();
    expect(startupCombo != nullptr && startupCombo->OptionCount() == 2 &&
               startupCombo->SelectedIndex() == 0 && startupCombo->Combo()->IsEnabled(),
           "Load on Startup shows the home panel choice");
    if (startupCombo != nullptr) {
        expect(ClickCenter(home, *startupCombo) && startupCombo->Combo()->IsOpen(),
               "Load on Startup opens its menu");
        CaptureHome(allocator, windows, home, *tiles, HomeWindowStartupFileName, expect);
        startupCombo->Combo()->Close();
        expect(startupCombo->Select(1, ui::SelectionCause::Pointer).IsOk() &&
                   startup.Mode() == StartupProjectMode::MostRecentProject,
               "choosing Most Recent Project changes the startup setting");
        expect(startupCombo->Select(0, ui::SelectionCause::Pointer).IsOk() &&
                   startup.Mode() == StartupProjectMode::HomePanel,
               "choosing Home Panel changes the startup setting back");
        (void)DrawShellFrames(windows);
    }

    // My Projects는 Project Browser 창(owner 홈 창)을 열고 Escape가 닫는다.
    expect(view.MyProjectsButton() != nullptr && ClickCenter(home, *view.MyProjectsButton()) &&
               projectsWindow.IsOpen() && projectsWindow.Window() != nullptr,
           "My Projects opens the Project Browser");
    if (projectsWindow.Window() != nullptr && DrawShellFrames(windows)) {
        expect(windows.CollectWindows(list).IsOk() && list.Size() == 2,
               "the Project Browser is a second window");
        const input::InputEvent escape = input::InputEvent::KeyDown(input::Key::Escape);
        auto escaped = projectsWindow.Window()->App().RouteKey(0, escape);
        expect(escaped && escaped.Value() && !projectsWindow.IsOpen(),
               "Escape closes the Project Browser");
        (void)DrawShellFrames(windows);
    }

    // New Project는 만들기 모드의 창을 연다. 만들기 자체는 셸 self-test가 가짜 도구로 본다.
    expect(view.NewProjectButton() != nullptr && ClickCenter(home, *view.NewProjectButton()) &&
               projectsWindow.IsOpen() && projectsWindow.Mode() == ProjectsWindowMode::NewProject,
           "New Project opens the New Project window");
    expect(CheckNewProjectWindow(allocator, windows, projectsWindow),
           "the New Project window checks pass");

    // Remove from List 뒤 타일 하나, 다 빼면 빈 목록 문구다.
    expect(tiles->Select(1).IsOk(), "the missing tile is selected");
    tiles->RemoveSelected();
    expect(tiles->Count() == 1 && recent.Count() == 1 && !tiles->IsMissing(0),
           "Remove from List drops the missing project");
    tiles->RemoveSelected();
    expect(tiles->Count() == 0 && tiles->IsEmptyTextShown() && !tiles->CanOpenSelected(),
           "an empty recent list shows the empty text");
    CaptureHome(allocator, windows, home, *tiles, HomeWindowEmptyFileName, expect);
    return passed ? ExitCode(ShellExit::Success) : ExitCode(ShellExit::SelfTestFailed);
}

} // namespace rocks::editor
