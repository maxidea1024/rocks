#include "../LevelEditorLog.h"
#include "LevelViewportPanel.h"
#include "LevelViewportToolbar.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <LevelEditor/LevelEditorIds.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/TextLabel.h>

// 레벨 viewport 패널 셸 self-check다(Docs/Design/RocksStrata 37.12절 10): 툴바 묶음 순서, 보기
// 종류·보기 모드 명령 실행 → 요소 값(되돌림), Realtime 토글(버려도 되는 프로젝트만), Grid 토글·
// 격자 선, 안내 글, 화면 캡처.
namespace rocks::editor {

namespace {

// self-check 화면 캡처 파일 이름이다(셸 self-test 출력 폴더).
constexpr StringView LevelViewportCaptureFileName = "LevelViewport.ppm";
// 툴바 묶음 수다(Left·Right — 37.12절 6).
constexpr usize LevelViewportToolbarSections = 2;
// 툴바 콤보 메뉴 캡처 이름이다(툴바 차례대로 — 좌표계 옵션, Camera, View Modes, Show, 성능, 설정).
constexpr StringView LevelViewportMenuCaptureNames[] = {
    "LevelViewportMenu1.ppm", "LevelViewportMenu2.ppm", "LevelViewportMenu3.ppm",
    "LevelViewportMenu4.ppm", "LevelViewportMenu5.ppm", "LevelViewportMenu6.ppm"};

// root 아래의 콤보 단추를 그리는 차례로 하나씩 열어 찍고 닫는다. 찍은 수를 준다. 열지 못하거나
// 찍지 못하면 passed를 거짓으로 둔다.
usize CaptureToolbarMenus(ui::Element& root, const PanelSelfCheckContext& context, usize captured,
                          bool& passed) noexcept {
    const Span<const StringView> names(LevelViewportMenuCaptureNames);
    if (auto* combo = ui::ElementCast<ui::ToolBarComboButton>(&root); combo != nullptr) {
        if (!combo->IsEnabled() || captured >= names.Size()) {
            return captured;
        }

        const bool shown = combo->Open().IsOk() && context.drawFrames.Execute() &&
                           combo->IsOpen() && context.capture.Execute(names[captured]);
        combo->Close();
        if (!shown || !context.drawFrames.Execute()) {
            Log::Error(LogLevelEditor, "The level viewport menu could not be captured as {File}",
                       names[captured]);
            passed = false;
        }

        return captured + 1;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (ui::Element* child = root.ChildAt(index); child != nullptr) {
            captured = CaptureToolbarMenus(*child, context, captured, passed);
        }
    }

    return captured;
}

} // namespace

bool LevelViewportPanel::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    if (IsEjected()) {
        return CheckTryoutEditing(context);
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {What}", what);
            passed = false;
        }
    };

    // 툴바: 셸 안이면 메뉴 등록부가 있다 — 묶음은 Left, Right 순서다(37.12절 6).
    expect(args_.menus != nullptr, "the level viewport has the shell menu registry");
    if (args_.menus != nullptr) {
        expect(toolBar_ && toolBar_->Current() != nullptr, "the level viewport tool bar is built");
        Array<MenuOutlineItem> outline(allocator_);
        const bool outlined = args_.menus->Outline(LevelViewportToolbarMenuName, outline).IsOk();
        expect(outlined, "the level viewport tool bar menu is registered");
        if (outlined) {
            StringView sections[LevelViewportToolbarSections] = {};
            usize count = 0;
            for (const MenuOutlineItem& item : outline) {
                if (item.kind == MenuOutlineKind::Section && count < LevelViewportToolbarSections) {
                    sections[count] = item.name;
                    ++count;
                }
            }

            expect(count == LevelViewportToolbarSections &&
                       sections[0] == LevelViewportToolbarLeftSection &&
                       sections[1] == LevelViewportToolbarRightSection,
                   "the level viewport tool bar sections are Left then Right");
        }

        // Tryout 툴바의 Settings 메뉴에 묶음을 더하는 모듈이 있다(53.5d절).
        expect(args_.menus->IsRegistered(LevelViewportTryoutToolbarMenuName),
               "the Tryout viewport tool bar menu is registered");
        outline.Clear();
        expect(args_.menus->Outline(ShellTryoutViewportSettingsMenuName, outline).IsOk() &&
                   !outline.IsEmpty(),
               "the Tryout viewport settings menu has sections");
    }

    // 명령: 셋 "EditorViewport"로 지은 목록이 보기 종류·보기 모드를 바꾼다(되돌린다).
    expect(commands_ != nullptr, "the level viewport binds the EditorViewport command set");
    if (commands_) {
        const EditorViewportType type = viewport_->ViewportType();
        for (const EditorViewportTypeCommand& command : EditorViewportTypeCommands) {
            expect(commands_->Execute(command.id) && viewport_->ViewportType() == command.type &&
                       commands_->IsChecked(command.id),
                   "a viewport type command switches the viewport type");
        }

        viewport_->SetViewportType(type);
        const render::RenderViewMode mode = viewport_->ViewMode();
        for (const EditorViewportViewModeCommand& command : EditorViewportViewModeCommands) {
            expect(commands_->Execute(command.id) && viewport_->ViewMode() == command.mode &&
                       commands_->IsChecked(command.id),
                   "a view mode command switches the view mode");
        }

        expect(viewport_->SetViewMode(mode).IsOk(), "the view mode is restored");
        // Realtime·노출·볼륨 표본 토글은 사용자 설정에 쓴다 — 버려도 되는 프로젝트에서만 본다.
        if (context.scratchProject) {
            const bool samples = viewport_->IsVolumeLightmapSamplesVisible();
            expect(commands_->Execute(EditorViewportToggleVolumeLightmapSamplesCommand) &&
                       viewport_->IsVolumeLightmapSamplesVisible() != samples,
                   "the Volumetric Lightmap command toggles the samples");
            expect(commands_->Execute(EditorViewportToggleVolumeLightmapSamplesCommand) &&
                       viewport_->IsVolumeLightmapSamplesVisible() == samples,
                   "the Volumetric Lightmap command toggles the samples back");
            const bool primitives = viewport_->IsVirtualTexturePrimitivesVisible();
            expect(commands_->Execute(EditorViewportToggleVirtualTexturePrimitivesCommand) &&
                       viewport_->IsVirtualTexturePrimitivesVisible() != primitives,
                   "the Virtual Texture Primitives command toggles the primitives");
            expect(commands_->Execute(EditorViewportToggleVirtualTexturePrimitivesCommand) &&
                       viewport_->IsVirtualTexturePrimitivesVisible() == primitives,
                   "the Virtual Texture Primitives command toggles the primitives back");
            const bool realtime = viewport_->IsRealtime();
            expect(commands_->Execute(EditorViewportToggleRealtimeCommand) &&
                       viewport_->IsRealtime() != realtime,
                   "the Realtime command toggles realtime");
            expect(commands_->Execute(EditorViewportToggleRealtimeCommand) &&
                       viewport_->IsRealtime() == realtime,
                   "the Realtime command toggles realtime back");
            const EditorViewportExposure exposure = viewport_->Exposure();
            expect(commands_->Execute(EditorViewportToggleGameExposureCommand) &&
                       viewport_->Exposure().fixed != exposure.fixed &&
                       commands_->IsChecked(EditorViewportToggleGameExposureCommand) ==
                           exposure.fixed,
                   "the exposure command switches between the game settings and a fixed EV100");
            expect(commands_->Execute(EditorViewportToggleGameExposureCommand) &&
                       viewport_->Exposure() == exposure,
                   "the exposure command switches back");
        } else {
            Log::Info(LogLevelEditor,
                      "The level viewport Realtime and exposure checks are skipped (they write "
                      "user settings and this is not a scratch project)");
        }

        // Grid는 저장하지 않으므로 늘 본다(37.14절 5).
        const bool grid = viewport_->IsGridVisible();
        expect(commands_->Execute(EditorViewportToggleGridCommand) &&
                   viewport_->IsGridVisible() != grid,
               "the Grid command toggles the grid");
        expect(commands_->Execute(EditorViewportToggleGridCommand) &&
                   viewport_->IsGridVisible() == grid,
               "the Grid command toggles the grid back");
    }

    // Show > Navigation: 셸 설정 문맥에 navmesh 표시 변수가 있다(37.19절 STD378 — 이름이 바뀌거나
    // Navigation 모듈이 빠지면 항목이 꺼진 채 남는다). 값은 다음 Sync에 바뀌므로 뒤집지 않는다.
    expect(levelCommands_ && levelCommands_->IsEnabled(LevelEditorToggleNavigationCommand) &&
               toolbarTarget_.showCommands == levelCommands_.Get(),
           "the Navigation command finds the navigation display variable");

    // 격자: 보이고 크기가 있으면 장면 프레임에 실을 선이 있다(37.14절 2 — 지금 카메라로 짓는다).
    if (viewport_->IsGridVisible() && viewport_->PixelSize().x > 0 &&
        viewport_->PixelSize().y > 0) {
        SceneViewElements elements(allocator_);
        expect(DrawSceneViewElements(render::ViewDesc{}, elements).IsOk() && !elements.IsEmpty(),
               "the level viewport grid has lines");
    }

    // 안내 글: 레벨이 없거나 장면 연결이 없으면 보인다(37.12절 5).
    const bool hinted =
        !session_.IsOpen() || args_.scenes == nullptr || !args_.scenes->IsSceneConnected();
    expect(hinted == (hintShown_ != nullptr) &&
               hinted == (hint_->GetVisibility() != ui::Visibility::Collapsed),
           "the level viewport hint matches the level and scene connection");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(LevelViewportCaptureFileName),
               "the level viewport is captured");
    }

    // 클릭·사각형 선택: 셸 검사가 레벨을 연 채 이 패널을 다시 부를 때 본다(42.9절 6).
    if (context.scratchProject && context.drawFrames.IsBound() && session_.IsOpen() &&
        args_.assets != nullptr && !hinted) {
        passed = CheckPicking(context) && passed;
        passed = CheckAssetDrop(context) && passed;
        passed = CheckGizmoGuides(context) && passed;
        passed = CheckModes(context) && passed;
        passed = CheckRegisteredModes(context) && passed;
        if (context.capture.IsBound() && toolBar_ && toolBar_->Current() != nullptr) {
            bool captured = true;
            const usize count = CaptureToolbarMenus(*toolBar_->Current(), context, 0, captured);
            expect(captured && count != 0, "the level viewport tool bar menus are captured");
        }
    }

    return passed;
}

} // namespace rocks::editor
