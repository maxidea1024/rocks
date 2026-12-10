#include "ShellSelfTest.h"

#include "ShellCommandSets.h"
#include "ShellExit.h"
#include "ShellLevels.h"
#include "ShellMenus.h"
#include "ShellPixelChecks.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/AtomicFileWrite.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <ToolElements/Menus/MenuBar.h>
#include <ToolElements/Logs/OutputLog.h>
#include <UiCore/ThemeColors.h>
#include <UiWindowHost/Capture/PpmImage.h>

namespace rocks::editor {

namespace {

// 셸을 그리는 프레임 수다(배치·표면 기록이 자리 잡을 만큼).
constexpr uint32 ShellCheckFrames = 3;
// 캡처가 NotReady(아이콘 atlas가 비워졌거나 크기 조절이 아직 반영되지 않음)면 한 프레임 더 그리고
// 다시 찍는 횟수다.
constexpr uint32 MaxCaptureAttempts = 3;
// 배치 오차를 받아 주는 거리(창 픽셀)다.
constexpr float LayoutTolerance = 0.5f;
// 스냅샷 자리다(현재 폴더 기준 — UiDemo Saved/UiDemo와 같은 자리).
constexpr StringView SnapshotDirectory = "Saved/RocksStrata";
constexpr StringView SnapshotFileName = "Shell.ppm";
// Output Log 검사가 남기는 표지 로그다(21.4절).
constexpr StringView OutputLogMarker = "Shell self-test log marker";
// 셸 타입 세션에 있어야 하는 레벨·프리팹 패키지 타입의 도구 이름이다(22.4절 6 — STD42 확인).
constexpr StringView LevelAssetToolName = "LevelAsset";
constexpr StringView PrefabAssetToolName = "PrefabAsset";
// 메뉴 등록부 검사의 시험 소유자·묶음·항목·최상위 메뉴 이름이다(25장 STD83).
constexpr StringView MenuSelfTestOwner = "ShellSelfTest";
constexpr StringView MenuSelfTestSection = "SelfTestSection";
constexpr StringView MenuSelfTestEntry = "SelfTest";
constexpr StringView MenuSelfTestMenuName = "Shell.MainMenu.SelfTest";

// 캡처한 주 창이다.
struct ShellImage {
    explicit ShellImage(Allocator& allocator) noexcept : rgba(allocator) {
    }

    ShellImageView View() const noexcept {
        return {rgba.View(), width, height};
    }

    Array<uint8> rgba;
    uint32 width = 0;
    uint32 height = 0;
};

// 셸을 몇 프레임 그린다. 한 번도 그리지 않았거나 프레임이 실패하면 Error 로그와 거짓이다.
bool DrawShellFrames(ui::UiWindowSet& windows) noexcept {
    bool painted = false;
    for (uint32 frame = 0; frame < ShellCheckFrames; ++frame) {
        auto stepped = windows.Step();
        if (!stepped) {
            Log::Error(LogEditorFramework, "The shell frame failed ({Error})",
                       ErrorCodeName(stepped.Error()));
            return false;
        }

        painted = painted || stepped.Value();
    }

    if (!painted) {
        Log::Error(LogEditorFramework, "The shell drew no frame");
    }

    return painted;
}

// 주 창을 캡처한다. NotReady면 한 프레임 더 그리고 다시 찍는다(MaxCaptureAttempts까지).
bool Capture(ui::UiWindowSet& windows, ui::UiWindow& primary, ShellImage& image) noexcept {
    for (uint32 attempt = 1;; ++attempt) {
        auto captured = windows.CaptureWindow(primary, image.rgba, image.width, image.height);
        if (captured) {
            return true;
        }

        if (captured.Error() != ErrorCode::NotReady || attempt == MaxCaptureAttempts) {
            Log::Error(LogEditorFramework,
                       "The main window could not be captured ({Error}, attempt {Attempt})",
                       ErrorCodeName(captured.Error()), attempt);
            return false;
        }

        if (auto stepped = windows.Step(); !stepped) {
            Log::Error(LogEditorFramework, "The shell frame failed before capture ({Error})",
                       ErrorCodeName(stepped.Error()));
            return false;
        }
    }
}

// 구조 검사다(16.6절): 메뉴 막대, 기본 패널 둘이 열리고 탭 머리가 있음, 독 영역이 상태 표시줄 위에
// 있고 둘 다 크기가 있다, 상태 표시줄 바탕이 스타일에서 왔다. 픽셀 검사를 해도 되면 참이다.
bool CheckStructure(const ShellContent& content, const ui::MenuBar* menu,
                    const auto& expect) noexcept {
    const bool headers = content.area->TabHeader(LogPanelId) != nullptr &&
                         content.area->TabHeader(PartsPanelId) != nullptr;
    expect(menu != nullptr, "the main menu bar is built");
    expect(content.statusBar->GetStyleBrush().HasValue(),
           "the status bar background comes from StrataStyle");
    expect(content.area->IsOpen(LogPanelId) && content.area->IsOpen(PartsPanelId),
           "the default panels are open");
    expect(headers, "the default panels have tab headers");
    auto area = content.area->GetGeometry().WindowBounds();
    auto status = content.statusBar->GetGeometry().WindowBounds();
    const bool areaSized =
        area && area.Value().max.x > area.Value().min.x && area.Value().max.y > area.Value().min.y;
    const bool statusSized = status && status.Value().max.x > status.Value().min.x &&
                             status.Value().max.y > status.Value().min.y;
    expect(areaSized, "the dock area has a size");
    expect(statusSized, "the status bar has a size");
    expect(areaSized && statusSized && area.Value().max.y <= status.Value().min.y + LayoutTolerance,
           "the status bar is below the dock area");
    return areaSized && statusSized && menu != nullptr && headers;
}

// 픽셀 표본 검사다(16.14절): 메뉴 막대·독 영역·상태 표시줄을 그렸고(가운데가 창 바탕이 아님), 메뉴
// 이름·상태 표시줄 글자·두 탭 머리 글자를 그렸다(그 영역의 바탕과 다른 화소가 있음).
void CheckPixels(const ShellImageView& image, Color background, const ShellContent& content,
                 const ui::MenuBar& menu, const auto& expect) noexcept {
    const auto rectOf = [&image](const ui::Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        return bounds ? ToPixelRect(bounds.Value(), image.width, image.height) : PixelRect{};
    };
    const PixelRect menuRect = rectOf(menu);
    const PixelRect areaRect = rectOf(*content.area);
    const PixelRect statusRect = rectOf(*content.statusBar);
    expect(IsPaintedOver(image, menuRect, background), "the menu bar is painted");
    expect(IsPaintedOver(image, areaRect, background), "the dock area is painted");
    expect(IsPaintedOver(image, statusRect, background), "the status bar is painted");
    expect(HasMarksOnOwnBackground(image, menuRect), "the menu names are drawn");
    expect(HasMarksOnOwnBackground(image, statusRect), "the status bar text is drawn");
    expect(HasMarksOnOwnBackground(image, rectOf(*content.area->TabHeader(LogPanelId))),
           "the Output Log tab header is drawn");
    expect(HasMarksOnOwnBackground(image, rectOf(*content.area->TabHeader(PartsPanelId))),
           "the Tool Parts tab header is drawn");
}

// 배치 왕복 검사다(Docs/Design/RocksStrata 20.5절 — 메모리 안): Tool Parts를 닫은 배치를 떠 두고
// Reset Layout이 둘 다 열고, 그 배치를 적용하면 Tool Parts가 닫히고, 다시 Reset하면 둘 다 열린다.
// 패널 열림(Window 메뉴 체크 표시의 원천)이 독 영역을 따른다. 끝나면 기본 배치로 돌아간다.
void CheckLayoutRoundTrip(Allocator& allocator, const ShellContent& content,
                          const PanelRegistry& panels, ShellLayout& layout,
                          const auto& expect) noexcept {
    ui::DockManager& area = *content.area;
    const auto bothOpen = [&]() noexcept {
        return panels.IsOpen(LogPanelId) && panels.IsOpen(PartsPanelId);
    };
    expect(layout.HasDefault() && !layout.IsPersistent(),
           "the default layout is captured and no user layout file is used");
    Array<uint8> saved(allocator);
    const bool closed = area.CloseTab(PartsPanelId).IsOk();
    expect(closed && panels.IsOpen(LogPanelId) && !panels.IsOpen(PartsPanelId),
           "the panel check state follows a closed panel");
    expect(area.SaveLayout(ShellLayoutVersion, saved).IsOk(), "the layout is serialized");
    expect(layout.Reset().IsOk() && bothOpen(), "Reset Layout reopens the default panels");
    expect(area.RestoreLayout(ShellLayoutVersion, saved.View()).IsOk() &&
               panels.IsOpen(LogPanelId) && !panels.IsOpen(PartsPanelId),
           "a saved layout restores the closed panel state");
    expect(layout.Reset().IsOk() && bothOpen(), "Reset Layout returns to the default layout");
}

// Output Log 검사다(21.4절): 호스트가 고리를 줬고, Output Log 패널을 앞으로 하면 그 내용이
// OutputLog이며, 표지 Info 로그를 남기고 Flush·Refresh하면 그 줄이 Info로 보인다(시간 기다림 없음).
void CheckOutputLog(const ShellContent& content, const ShellOutputLog& outputLog, LogSystem* logs,
                    const auto& expect) noexcept {
    expect(outputLog.sink && logs != nullptr, "the host gave the Output Log ring");
    if (!outputLog.sink || logs == nullptr) {
        return;
    }

    expect(content.area->ActivateTab(LogPanelId).IsOk(), "the Output Log panel comes to front");
    const SharedPtr<ui::OutputLog> view = outputLog.view.Lock();
    expect(view.Get() != nullptr, "the Output Log panel content is the OutputLog part");
    if (!view) {
        return;
    }

    Log::Info(LogEditorFramework, "{Marker}", OutputLogMarker);
    expect(logs->Flush(), "the tool log flushed the marker");
    view->Refresh();
    bool shown = false;
    for (usize index = 0; index < view->VisibleLineCount(); ++index) {
        if (view->VisibleLineText(index).Contains(OutputLogMarker) &&
            view->VisibleLineLevel(index) == LogLevel::Info) {
            shown = true;
        }
    }

    expect(shown, "the Output Log panel shows the marker line at Info");
}

// 메뉴 등록부 검사다(25장 STD83). 막대 메뉴가 등록부 `Shell.MainMenu`의 셸 메뉴 넷과 같은
// 순서다. 시험 소유자가 File에 묶음을 Before `Exit`로 더하면 그 항목이 Exit 묶음 앞에 놓이고,
// File을 실제로 열 수 있으며(동적 묶음·동작 항목 채우기), 소유자를 놓으면 빠진다. 최상위 메뉴를
// 더하면 다음 프레임 막대가 하나 늘고 놓으면 돌아온다.
void CheckMenuRegistry(ui::UiWindowSet& windows, ShellMenuBar& menuBar, MenuRegistry& menus,
                       Allocator& allocator, const auto& expect) noexcept {
    const StringView shellBar[] = {ShellFileMenuName, ShellEditMenuName, ShellWindowMenuName,
                                   ShellHelpMenuName};
    Array<MenuBarItem> items(allocator);
    const bool collected = static_cast<bool>(menus.CollectBarMenus(ShellMainMenuName, items));
    bool sameBar = collected && items.Size() == sizeof(shellBar) / sizeof(shellBar[0]);
    for (usize index = 0; sameBar && index < items.Size(); ++index) {
        sameBar = items[index].menu == shellBar[index];
    }

    expect(sameBar, "the registry main menu has File, Edit, Window and Help in order");
    const usize barCount = items.Size();
    ui::MenuBar* bar = menuBar.Current();
    expect(bar != nullptr && bar->MenuCount() == barCount,
           "the menu bar has the registry main menus");
    if (bar == nullptr || !collected) {
        return;
    }

    // File을 열면 등록부에서 채운다(레벨 동적 묶음 + Exit 동작).
    expect(static_cast<bool>(bar->OpenMenu(0, false)) && bar->OpenIndex() == 0,
           "the File menu opens from the registry");
    bar->LeaveMenuMode();
    auto owner = menus.CreateOwner(MenuSelfTestOwner);
    if (!owner) {
        expect(false, "a self-test menu owner can be made");
        return;
    }

    auto added = menus.AddSection(
        owner.Value(), ShellFileMenuName,
        {.name = MenuSelfTestSection,
         .insert = {.position = MenuInsertPosition::Before, .target = ShellExitSection}});
    if (added) {
        added = menus.AddEntry(
            owner.Value(), ShellFileMenuName, MenuSelfTestSection,
            {.kind = MenuEntryKind::Action,
             .name = MenuSelfTestEntry,
             .label = Text::FromValue(MenuSelfTestEntry),
             .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}});
    }

    expect(static_cast<bool>(added), "a self-test entry can be added to File");
    // File 목록에서 Exit 묶음 앞에 시험 항목이 있는지다(목록을 못 얻으면 거짓).
    const auto entryBeforeExit = [&menus, &allocator]() noexcept {
        Array<MenuOutlineItem> outline(allocator);
        if (!menus.Outline(ShellFileMenuName, outline)) {
            return false;
        }

        bool entry = false;
        for (const MenuOutlineItem& item : outline) {
            if (item.kind == MenuOutlineKind::Section && item.name == ShellExitSection) {
                return entry;
            }

            entry =
                entry || (item.kind == MenuOutlineKind::Entry && item.name == MenuSelfTestEntry);
        }

        return false;
    };
    const auto exitSectionPresent = [&menus, &allocator]() noexcept {
        Array<MenuOutlineItem> outline(allocator);
        if (!menus.Outline(ShellFileMenuName, outline)) {
            return false;
        }

        for (const MenuOutlineItem& item : outline) {
            if (item.kind == MenuOutlineKind::Section && item.name == ShellExitSection) {
                return true;
            }
        }

        return false;
    };
    expect(entryBeforeExit(), "the self-test entry is placed before the Exit section");
    expect(static_cast<bool>(bar->OpenMenu(0, false)) && bar->OpenIndex() == 0,
           "the File menu opens with the self-test entry");
    bar->LeaveMenuMode();
    owner.Value().Reset();
    expect(!entryBeforeExit() && exitSectionPresent(),
           "releasing the owner removes the self-test entry");

    // 최상위 메뉴는 다음 프레임에 막대를 다시 짓는다(STD80).
    auto topOwner = menus.CreateOwner(MenuSelfTestOwner);
    Result<void> topAdded =
        topOwner ? Result<void>::Success() : Result<void>::Failure(topOwner.Error());
    if (topAdded) {
        topAdded = menus.AddEntry(topOwner.Value(), ShellMainMenuName, {},
                                  {.kind = MenuEntryKind::SubMenu,
                                   .name = MenuSelfTestEntry,
                                   .label = Text::FromValue(MenuSelfTestEntry),
                                   .subMenu = MenuSelfTestMenuName});
    }

    expect(static_cast<bool>(topAdded) && menuBar.IsRebuildPending(),
           "adding a top-level menu schedules a menu bar rebuild");
    const bool drawn = DrawShellFrames(windows);
    bar = menuBar.Current();
    expect(drawn && !menuBar.IsRebuildPending() && bar != nullptr &&
               bar->MenuCount() == barCount + 1,
           "the rebuilt menu bar has the added top-level menu");
    if (topOwner) {
        topOwner.Value().Reset();
    }

    const bool redrawn = DrawShellFrames(windows);
    bar = menuBar.Current();
    expect(redrawn && bar != nullptr && bar->MenuCount() == barCount,
           "releasing the owner removes the top-level menu");
}

// 명령 검사다(26장 STD91 중 ST5d1 몫). 셸 셋 둘만 등록됐고(패널 모듈은 Generic을 쓴다), 사람
// 없는 실행은 사용자 단축키 파일을 켜지 않으며(STD87), 막대 채우기 문맥이 창 명령 목록 둘로 Save·
// Undo를 찾고, File의 Save Current Level이 명령 항목이며 그 단축키가 바인딩(기본 Ctrl+S)이다.
void CheckCommands(EditorCommands& commands, const ShellMenuBar& menuBar, MenuRegistry& menus,
                   const ShellLevels& levels, Allocator& allocator, const auto& expect) noexcept {
    const ui::CommandSet* generic = commands.FindSet(GenericCommandSetName);
    const ui::CommandSet* mainFrame = commands.FindSet(MainFrameCommandSetName);
    expect(commands.SetCount() == ShellCommandSetCount && generic != nullptr &&
               mainFrame != nullptr,
           "the command registry has the Generic and MainFrame sets only");
    expect(!commands.IsFileEnabled(), "a headless run does not use the key bindings file");
    const MenuFillContext& fill = menuBar.FillContext();
    expect(levels.MainFrameCommands() != nullptr &&
               fill.FindCommands(MainFrameSaveLevelCommand) == levels.MainFrameCommands(),
           "the menu bar finds Save Current Level in the MainFrame window commands");
    expect(levels.GenericCommands() != nullptr &&
               fill.FindCommands(GenericUndoCommand) == levels.GenericCommands(),
           "the menu bar finds Undo in the Generic window commands");

    Array<MenuOutlineItem> outline(allocator);
    bool saveEntry = false;
    if (menus.Outline(ShellFileMenuName, outline)) {
        for (const MenuOutlineItem& item : outline) {
            saveEntry = saveEntry ||
                        (item.kind == MenuOutlineKind::Entry && item.name == ShellSaveLevelEntry &&
                         item.entry == MenuEntryKind::Command);
        }
    }

    expect(saveEntry, "the File menu has Save Current Level as a command entry");
    const ui::CommandInfo* save =
        mainFrame != nullptr ? mainFrame->Find(MainFrameSaveLevelCommand) : nullptr;
    expect(save != nullptr && commands.Bindings().Chords(*save).primary == SaveLevelChord,
           "Save Current Level is bound to its default chord");
    const auto match = mainFrame != nullptr
                           ? commands.Bindings().FindByChord(SaveLevelChord, *mainFrame)
                           : Optional<ui::CommandChordMatch>();
    expect(match.HasValue() && match.Value().command == MainFrameSaveLevelCommand,
           "the Save Current Level chord finds that command");
}

// 에셋 검사다(22.4절 6·8): 세션이 프로젝트로 열렸고 /Engine도 마운트됐으며 색인을 게시했고
// (revision 0 아님), 셸 타입 세션에 레벨·프리팹 패키지 타입이 있고, 확장 패널(Asset Browser) 검사가
// 통과한다. 엔진 콘텐츠는 바꾸지 않는다(self-test 프로젝트의 /Game만 확장 검사가 바꾼다 — STD58).
void CheckAssets(const ShellContent& content, ShellExtensions& extensions, ShellAssets& assets,
                 bool scratchProject, const auto& expect) noexcept {
    EditorAssetSession& session = assets.Session();
    expect(session.IsOpen() && !session.IsEngineOnly(), "the asset session is open with a project");
    expect(session.IsOpen() && !session.Layout().ContentDirectory(AssetMount::Engine).IsEmpty(),
           "the /Engine content is mounted");
    expect(session.Revision() != 0, "the asset index has been published");
    const auto hasType = [&assets](StringView name) noexcept {
        return assets.Types()
            .AcquireByToolName(Span<const char>(name.Data(), name.ByteCount()))
            .IsOk();
    };
    expect(hasType(LevelAssetToolName), "the shell type session has the level asset type");
    expect(hasType(PrefabAssetToolName), "the shell type session has the prefab asset type");
    expect(extensions.PanelCount() != 0, "a feature module registered a panel extension");
    expect(extensions.RunSelfChecks(*content.area, {.scratchProject = scratchProject}),
           "the panel extension checks pass");
}

} // namespace

int32 RunShellSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       const ShellContent& content, const PanelRegistry& panels,
                       ShellLayout& layout, const ShellOutputLog& outputLog, LogSystem* logs,
                       ShellMenuBar& menuBar, MenuRegistry& menus, ShellExtensions& extensions,
                       ShellAssets& assets, ShellLevels& levels, EditorCommands& commands,
                       bool scratchProject) noexcept {
    if (!DrawShellFrames(windows)) {
        return ExitCode(ShellExit::LoopFailed);
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell self-test check failed: {Check}", what);
            passed = false;
        }
    };
    const ui::MenuBar* menu = menuBar.Current();
    if (!CheckStructure(content, menu, expect)) {
        return ExitCode(ShellExit::SelfTestFailed);
    }

    ShellImage image(allocator);
    if (!Capture(windows, primary, image)) {
        return ExitCode(ShellExit::SelfTestFailed);
    }

    // 캡처 타깃은 sRGB라 테마 바탕(선형)을 sRGB로 바꿔 비교한다.
    const Color background = primary.App().Theme().Get(ui::ThemeSlot::Background).ToSRGB();
    CheckPixels(image.View(), background, content, *menu, expect);
    CheckLayoutRoundTrip(allocator, content, panels, layout, expect);
    CheckOutputLog(content, outputLog, logs, expect);
    CheckAssets(content, extensions, assets, scratchProject, expect);
    CheckMenuRegistry(windows, menuBar, menus, allocator, expect);
    CheckCommands(commands, menuBar, menus, levels, allocator, expect);
    // 레벨 없는 셸이다(24.5절 세부 9): 레벨 명령은 꺼져 있고 창 제목은 제품 이름만이다. 레벨 열기·
    // 물음 흐름은 ST9a5 self-test가 본다.
    expect(!levels.Session().IsOpen(), "no level is open at start");
    expect(!levels.CanSave() && !levels.CanUndo() && !levels.CanRedo(),
           "the level commands are disabled without a level");
    expect(levels.AppliedTitle() == ShellProductTitle, "the window title is the product name");
    if (!passed) {
        return ExitCode(ShellExit::SelfTestFailed);
    }

    Log::Info(LogEditorFramework, "Shell self-test passed");
    return ExitCode(ShellExit::Success);
}

int32 WriteShellSnapshot(Allocator& allocator, ui::UiWindowSet& windows,
                         ui::UiWindow& primary) noexcept {
    ShellImage image(allocator);
    if (!DrawShellFrames(windows) || !Capture(windows, primary, image)) {
        return ExitCode(ShellExit::SnapshotFailed);
    }

    Array<uint8> ppm(allocator);
    if (auto encoded = ui::EncodePpm(image.rgba.View(), image.width, image.height, ppm); !encoded) {
        Log::Error(LogEditorFramework, "The shell snapshot could not be encoded ({Error})",
                   ErrorCodeName(encoded.Error()));
        return ExitCode(ShellExit::SnapshotFailed);
    }

    // 원자 교체로 쓴다(실패해도 이전 스냅샷이 반쯤 잘린 채 남지 않는다).
    auto written = WriteFileAtomically(platform::PhysicalFileSystem(), allocator, SnapshotDirectory,
                                       SnapshotFileName, ppm.View());
    if (!written) {
        Log::Error(LogEditorFramework,
                   "The shell snapshot could not be written to {Directory}/{File} ({Error})",
                   SnapshotDirectory, SnapshotFileName, ErrorCodeName(written.Error()));
        return ExitCode(ShellExit::SnapshotFailed);
    }

    if (written.Value().notDurable) {
        Log::Warning(LogEditorFramework,
                     "The shell snapshot was written but the directory sync was not confirmed");
    }

    Log::Info(LogEditorFramework, "Shell snapshot written to {Directory}/{File} ({Width}x{Height})",
              SnapshotDirectory, SnapshotFileName, image.width, image.height);
    return ExitCode(ShellExit::Success);
}

} // namespace rocks::editor
