#include "ShellSelfTestHome.h"

#include "../Home/HomeTile.h"
#include "../Home/HomeTiles.h"
#include "../Home/HomeView.h"
#include "../Projects/ProjectPicture.h"
#include "../Projects/RecentProjects.h"
#include "ShellCapture.h"
#include "ShellContent.h"
#include "ShellLevels.h"
#include "ShellMajorTabs.h"
#include "ShellMenuBar.h"
#include "ShellPixelChecks.h"
#include "ShellProjectScreenshot.h"
#include "ShellOutputFolder.h"
#include "ShellProjectSwitch.h"
#include "ShellSelfTestProject.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Input/InputEvent.h>
#include <ToolElements/Menus/MenuBar.h>
#include <UiFramework/Application/Application.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

namespace rocks::editor {

namespace {

constexpr StringView HomeTabFileName = "HomeTab.ppm";
constexpr StringView HomeTabLevelFileName = "HomeTabLevel.ppm";
constexpr StringView HomeTabPictureFileName = "HomeTabPicture.ppm";
// Home 탭 막대의 메뉴 수다: File·Edit·Help(43.4.4절 5).
constexpr usize HomeTabMenuCount = 3;

// 실패를 세며 로그로 남긴다.
class HomeTabChecks {
public:
    bool Expect(bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Home tab self-test check failed: {Check}", what);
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

// 탭 머리 가운데를 눌렀다 뗀다.
bool ClickTabHeader(ui::UiWindow& window, const ui::Element* header) noexcept {
    if (header == nullptr) {
        return false;
    }

    auto bounds = header->GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    const Vec2 point{(bounds.Value().min.x + bounds.Value().max.x) * 0.5f,
                     (bounds.Value().min.y + bounds.Value().max.y) * 0.5f};
    auto down = window.App().RoutePointer({.type = ui::PointerEventType::Down, .position = point});
    auto up = window.App().RoutePointer({.type = ui::PointerEventType::Up, .position = point});
    return down && up;
}

// 주 창에 Ctrl+N(New Level)을 보내고, 대화상자가 떴는지 돌려준다. 떴으면 Escape로 닫는다.
bool NewLevelShortcutOpens(ui::UiWindowSet& windows, ui::UiWindow& primary,
                           const ShellLevels& levels) noexcept {
    ui::Application& app = primary.App();
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl));
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::N));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::N));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl));
    (void)DrawShellFrames(windows);
    const bool opened = levels.IsChoosingNewLevel();
    if (ui::UiWindow* modal = windows.ActiveModalWindow(); opened && modal != nullptr) {
        (void)modal->App().RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
        (void)DrawShellFrames(windows);
    }

    return opened;
}

// 앞 검사가 포인터를 창 안에 두고 끝나면, 느린 컴퓨터에서는 그 자리의 툴팁이 찍히기 전에 나타나
// 그림을 덮는다. 포인터를 창 밖으로 옮기고 떠 있는 툴팁을 닫는다.
void MovePointerAway(ui::UiWindow& window) noexcept {
    (void)window.App().RoutePointer(
        {.type = ui::PointerEventType::Move, .position = Vec2{-1.0f, -1.0f}});
    window.App().CloseToolTip(0);
}

void CaptureTab(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                const ui::Element& area, StringView fileName, HomeTabChecks& checks) noexcept {
    MovePointerAway(primary);
    ShellImage image(allocator);
    if (!checks.Expect(DrawShellFrames(windows) && CaptureShellWindow(windows, primary, image),
                       "the main window is captured")) {
        return;
    }

    auto bounds = area.GetGeometry().WindowBounds();
    const PixelRect rect =
        bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
    checks.Expect(HasMarksOnOwnBackground(image.View(), rect), "the front tab content is drawn");
    checks.Expect(WriteShellCapture(allocator, image, fileName), "the capture is written");
}

// 창 캡처에서 tile의 그림 칸이 picture(썸네일 파일의 RGBA8)인지다.
bool TileShowsPicture(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                      const HomeTile& tile, const raster::RasterImage& picture) noexcept {
    ShellImage image(allocator);
    if (!CaptureShellWindow(windows, primary, image)) {
        return false;
    }

    const Box2<float> place = HomeTile::PictureRect();
    auto bounds =
        tile.GetGeometry()
            .MakeChild(place.max - place.min, {1, 0, 0, 1, place.min.x, place.min.y}, {}, {})
            .WindowBounds();
    return bounds &&
           ShowsScaledPicture(image.View(), ToPixelRect(bounds.Value(), image.width, image.height),
                              {picture.pixels.View(), picture.width, picture.height});
}

} // namespace

bool RunHomeTabSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                        const ShellContent& content, PanelRegistry& panels, ShellLevels& levels,
                        const ShellHomeParts& home) noexcept {
    HomeTabChecks checks;
    ui::DockManager& tabs = *content.majorTabs;
    checks.Expect(!home.majorTabs.IsHomeShown() && home.majorTabs.Home() == nullptr,
                  "the main window starts on the level tab without building Home");
    checks.Expect(home.levelBar.Current() != nullptr && home.homeBar.Current() == nullptr,
                  "the level tab shows the main menu bar");
    checks.Expect(NewLevelShortcutOpens(windows, primary, levels),
                  "Ctrl+N opens the New Level dialog on the level tab");

    checks.Expect(ClickTabHeader(primary, tabs.TabHeader(ShellHomeTabId)) &&
                      DrawShellFrames(windows) && home.majorTabs.IsHomeShown(),
                  "a click on the Home tab brings it forward");
    const HomeView* const view = home.majorTabs.Home();
    if (!checks.Expect(view != nullptr, "the Home tab builds the Home screen")) {
        home.majorTabs.ShowLevel();
        (void)DrawShellFrames(windows);
        return false;
    }

    checks.Expect(view->IsInputPathActive(tabs, false) &&
                      !content.level->IsInputPathActive(tabs, false),
                  "only the Home screen takes input while its tab is in front");
    checks.Expect(home.levelBar.Current() == nullptr && home.homeBar.Current() != nullptr &&
                      home.homeBar.Current()->MenuCount() == HomeTabMenuCount,
                  "the Home tab shows its own menu bar");
    const SharedPtr<ui::Element> focus = primary.App().GetFocus(0);
    checks.Expect(focus && focus->IsWithin(*view), "the key focus moves into the Home screen");
    checks.Expect(!NewLevelShortcutOpens(windows, primary, levels),
                  "level shortcuts do nothing on the Home tab");
    CaptureTab(allocator, windows, primary, *view, HomeTabFileName, checks);

    // 레벨 탭 안의 패널을 열면 그 탭이 앞으로 온다.
    checks.Expect(panels.Open(ShellOutputLogPanelId).IsOk() && DrawShellFrames(windows) &&
                      !home.majorTabs.IsHomeShown() &&
                      content.level->IsInputPathActive(tabs, false),
                  "opening the Output Log returns to the level tab");
    checks.Expect(panels.Close(ShellOutputLogPanelId).IsOk() && DrawShellFrames(windows),
                  "the Output Log closes again");
    checks.Expect(home.levelBar.Current() != nullptr && home.homeBar.Current() == nullptr,
                  "the main menu bar returns with the level tab");
    CaptureTab(allocator, windows, primary, *content.area, HomeTabLevelFileName, checks);

    home.majorTabs.ShowHome();
    checks.Expect(DrawShellFrames(windows) && home.majorTabs.Home() == view,
                  "the Home screen is kept between visits");
    checks.Expect(ClickTabHeader(primary, tabs.TabHeader(ShellLevelTabId)) &&
                      DrawShellFrames(windows) && !home.majorTabs.IsHomeShown(),
                  "a click on the level tab brings it forward");
    checks.Expect(NewLevelShortcutOpens(windows, primary, levels),
                  "level shortcuts work again on the level tab");
    return checks.Passed();
}

bool RunLevelTabTitleSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellLevels& levels,
                              const ShellMajorTabs& majorTabs) noexcept {
    HomeTabChecks checks;
    EditorLevelSession& session = levels.Session();
    WorldDocument* const document = session.Document();
    String name(allocator);
    if (!checks.Expect(document != nullptr && levels.LevelName(name).IsOk(),
                       "a level is open for the tab name check")) {
        return false;
    }

    (void)DrawShellFrames(windows);
    checks.Expect(!session.IsDirty() && majorTabs.LevelTitle() == name.View(),
                  "the level tab shows the level name");

    SpawnParams params;
    params.level = session.Level();
    const CommandResult spawned = session.StructureCommands().SpawnActor(
        {.document = document->Id(), .expectedRevision = document->Revision()},
        ObjectTypeIdOf<Actor>(), params);
    const bool marked = name.TryAppend("*").IsOk();
    checks.Expect(spawned.status == CommandStatus::Success && marked && DrawShellFrames(windows) &&
                      session.IsDirty() && majorTabs.LevelTitle() == name.View(),
                  "the level tab marks unsaved edits");
    if (spawned.status == CommandStatus::Success) {
        checks.Expect(
            session.Commands()
                .Undo({.document = document->Id(), .expectedRevision = document->Revision()})
                .IsSuccess(),
            "the added actor is undone");
        (void)DrawShellFrames(windows);
        checks.Expect(majorTabs.LevelTitle().EndsWith("*") == session.IsDirty(),
                      "the level tab follows the saved state after the undo");
    }

    return checks.Passed();
}

bool RunProjectPictureSelfTest(Allocator& allocator, ui::UiWindowSet& windows,
                               ui::UiWindow& primary, const ShellLevels& levels,
                               const ShellExtensions& extensions, ShellSceneRendering& scenes,
                               RecentProjects& recent, ShellMajorTabs& majorTabs) noexcept {
    HomeTabChecks checks;
    platform::FileSystem& files = platform::PhysicalFileSystem();
    String descriptor(allocator);
    if (!checks.Expect(ShellProjectSwitch::MakeDescriptorPath(allocator, SelfTestProjectFolder(),
                                                              SelfTestProjectName, descriptor)
                           .IsOk(),
                       "the self-test project path is built")) {
        return false;
    }

    auto saved = SaveProjectScreenshot(allocator, descriptor.View(),
                                       {.files = files,
                                        .levels = levels,
                                        .extensions = extensions,
                                        .scenes = scenes,
                                        .renderer = windows.Renderer()});
    ProjectPictureFile file(allocator);
    raster::RasterImage picture(allocator);
    checks.Expect(saved && saved.Value() &&
                      FindProjectPicture(files, allocator, descriptor.View(), file).IsOk() &&
                      ReadProjectPicture(files, allocator, file.path.View(), picture).IsOk() &&
                      picture.width == picture.height && picture.width != 0,
                  "the level viewport is saved as the project thumbnail");

    checks.Expect(recent.Add(descriptor.View(), DateTime::UtcNow()).IsOk(),
                  "the self-test project is a recent project");
    majorTabs.ShowHome();
    const bool drawn = DrawShellFrames(windows);
    const HomeView* const view = majorTabs.Home();
    const HomeTiles* const tiles = view != nullptr ? view->Tiles() : nullptr;
    const HomeTile* tile = nullptr;
    for (usize index = 0; drawn && tiles != nullptr && index < tiles->Count(); ++index) {
        if (tiles->PathOf(index) == descriptor.View()) {
            tile = tiles->ShownTile(index);
        }
    }

    if (checks.Expect(tile != nullptr && tile->Image() != ui::NoUiTexture,
                      "the tile of the project has a thumbnail")) {
        CaptureTab(allocator, windows, primary, *view, HomeTabPictureFileName, checks);
        checks.Expect(TileShowsPicture(allocator, windows, primary, *tile, picture),
                      "the tile draws the pixels of the thumbnail file");
    }

    majorTabs.ShowLevel();
    checks.Expect(DrawShellFrames(windows), "the level tab returns after the thumbnail check");
    return checks.Passed();
}

} // namespace rocks::editor
