#include "LevelViewportToolbar.h"

#include "../LevelEditorLog.h"
#include "LevelViewportGizmo.h"
#include "LevelViewportPanel.h"
#include "LevelViewportToolbarContext.h"
#include "LevelViewportTryoutBar.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportToolbar.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// Transform 묶음 아이콘이다(42.8절 5 — UE
// select·TransformMove·TransformRotate·TransformScale·globe· transform-local 자리, 자체 SVG). 모드
// 순서는 EditorViewportGizmoMode 값 순서다.
constexpr ui::VectorImageKey LevelViewportGizmoModeIcons[] = {
    ui::VectorImageKey::FromPath("Viewport/Select"),
    ui::VectorImageKey::FromPath("Viewport/TransformMove"),
    ui::VectorImageKey::FromPath("Viewport/TransformRotate"),
    ui::VectorImageKey::FromPath("Viewport/TransformScale"),
};
static_assert(sizeof(LevelViewportGizmoModeIcons) / sizeof(LevelViewportGizmoModeIcons[0]) ==
              static_cast<size_t>(EditorViewportGizmoMode::Scale) + 1);

// 좌표계마다 순환 버튼의 아이콘과 툴팁이다(42.8절 9 — UE GetIconFromCoordSystem,
// CoordinateSystemTooltipSingleChord. 단축키는 툴바가 붙인다). 순서는 EditorViewportGizmoSpace 값
// 순서다.
struct LevelViewportGizmoSpaceLook {
    ui::VectorImageKey icon;
    TextLiteral toolTip;
};

constexpr LevelViewportGizmoSpaceLook LevelViewportGizmoSpaceLooks[] = {
    {ui::VectorImageKey::FromPath("Viewport/World"),
     Loc("LevelEditor.ViewportToolbar.WorldSpaceToolTip",
         "World Space. Click to cycle between coordinate systems.")},
    {ui::VectorImageKey::FromPath("Viewport/Local"),
     Loc("LevelEditor.ViewportToolbar.LocalSpaceToolTip",
         "Local Space. Click to cycle between coordinate systems.")},
    {ui::VectorImageKey::FromPath("Viewport/Parent"),
     Loc("LevelEditor.ViewportToolbar.ParentSpaceToolTip",
         "Parent Space. Click to cycle between coordinate systems.")},
};
static_assert(sizeof(LevelViewportGizmoSpaceLooks) / sizeof(LevelViewportGizmoSpaceLooks[0]) ==
              static_cast<size_t>(EditorViewportGizmoSpace::Parent) + 1);

constexpr TextLiteral LevelViewportGizmoSpaceLabel =
    Loc("LevelEditor.ViewportToolbar.CoordinateSystem", "Coordinate System");
constexpr TextLiteral LevelViewportGizmoSpaceToolTip =
    Loc("LevelEditor.ViewportToolbar.CoordinateSystemToolTip", "Select between coordinate systems");

// Tryout 툴바의 Settings다(UE CreatePIESettingsSubmenu).
constexpr TextLiteral LevelViewportTryoutSettingsLabel =
    Loc("LevelEditor.TryoutViewportToolbar.Settings", "Settings");
constexpr TextLiteral LevelViewportTryoutSettingsToolTip =
    Loc("LevelEditor.TryoutViewportToolbar.SettingsToolTip", "Viewport-related settings");

// Tryout 툴바의 묶음이다(view와 Settings).
Result<void> FillTryoutToolbar(ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
    const LevelViewportTryoutBarContext* context = fill.Find<LevelViewportTryoutBarContext>();
    if (context == nullptr || context->bar == nullptr) {
        Log::Warning(
            LogLevelEditor,
            "The Tryout viewport tool bar section has no viewport context; it stays empty");
        return Result<void>::Success();
    }

    LevelViewportTryoutBar* target = context->bar;
    bar.BeginSection(LevelViewportToolbarRightSection);
    if (const ui::CommandList* commands = target->Commands()) {
        AppendEditorViewportDisplayCombos(bar, target->Display(), *commands);
    }

    bar.AddIconComboButton(Text(LevelViewportTryoutSettingsLabel),
                           ui::VectorImageKey::FromPath("Viewport/Settings"),
                           ui::MenuFill::CreateLambda([target](ui::MenuBuilder& menu) noexcept {
                               return target->FillSettings(menu);
                           }),
                           Text(LevelViewportTryoutSettingsToolTip));
    return Result<void>::Success();
}

// 패널 목록의 명령 항목이다(목록이 없으면 빠진다 — 패널이 이미 Warning을 남겼다).
void AddLevelViewportCommand(ui::MenuBuilder& menu, const LevelViewportPanel& panel, Guid id,
                             ui::MenuCheckKind check) noexcept {
    if (const ui::CommandList* commands = panel.Commands()) {
        menu.AddCommand(id, *commands, check);
    }
}

} // namespace

LevelViewportToolbar::LevelViewportToolbar(Allocator& allocator) noexcept : allocator_(allocator) {
}

Result<void> LevelViewportToolbar::Register(MenuRegistry& registry,
                                            const MenuOwnerToken& owner) noexcept {
    Result<void> added =
        registry.RegisterMenu(owner, LevelViewportToolbarMenuName, {.kind = MenuKind::ToolBar});
    LevelViewportToolbar* self = this;
    if (added) {
        added = registry.AddDynamicSection(
            owner, LevelViewportToolbarMenuName, {.name = LevelViewportToolbarLeftSection},
            {.toolBar = ToolBarDynamicFill::CreateLambda(
                 [self](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                     return self->FillLeft(bar, fill);
                 })});
    }

    if (added) {
        added = registry.AddDynamicSection(
            owner, LevelViewportToolbarMenuName, {.name = LevelViewportToolbarRightSection},
            {.toolBar = ToolBarDynamicFill::CreateLambda(
                 [self](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                     return self->FillRight(bar, fill);
                 })});
    }

    return added ? RegisterTryout(registry, owner) : Move(added);
}

Result<void> LevelViewportToolbar::RegisterTryout(MenuRegistry& registry,
                                                  const MenuOwnerToken& owner) noexcept {
    Result<void> added = registry.RegisterMenu(owner, LevelViewportTryoutToolbarMenuName,
                                               {.kind = MenuKind::ToolBar});
    if (added) {
        added = registry.AddDynamicSection(
            owner, LevelViewportTryoutToolbarMenuName, {.name = LevelViewportToolbarRightSection},
            {.toolBar = ToolBarDynamicFill::CreateLambda(
                 [](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                     return FillTryoutToolbar(bar, fill);
                 })});
    }

    // 묶음은 기능 모듈이 더한다(음량, Advanced Settings).
    return added ? registry.RegisterMenu(owner, ShellTryoutViewportSettingsMenuName) : Move(added);
}

Result<void> LevelViewportToolbar::FillLeft(ui::ToolBarBuilder& bar,
                                            const MenuFillContext& fill) noexcept {
    const LevelViewportToolbarContext* context = fill.Find<LevelViewportToolbarContext>();
    if (context == nullptr || context->panel == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The level viewport tool bar section has no viewport context; it stays empty");
        return Result<void>::Success();
    }

    // 명령 목록이 없으면 빠진다(패널이 이미 Warning을 남겼다).
    LevelViewportPanel& panel = *context->panel;
    const ui::CommandList* commands = panel.Commands();
    const LevelViewportGizmo* gizmo = panel.Gizmo();
    if (commands == nullptr || gizmo == nullptr) {
        return Result<void>::Success();
    }

    // Transform 묶음이다(UE 새 viewport 툴바 왼쪽 — 모드 버튼은 아이콘만, 고른 것이 눌린 모양,
    // 좌표계 버튼 아이콘은 지금 좌표계다 — 바뀌면 패널이 다시 짓기를 요청한다). 묶음마다 세로
    // 구분선이 선다: 모드 | 좌표계 | 카메라·보기 모드 | 표시·성능·설정(44장 STD298).
    bar.BeginSection(LevelViewportToolbarLeftSection);
    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        bar.AddIconCommand(command.id, *commands, ui::MenuCheckKind::Radio,
                           LevelViewportGizmoModeIcons[static_cast<usize>(command.mode)]);
    }

    auto spaces = MakeFill(panel, &LevelViewportToolbar::FillGizmoSpaces);
    if (!spaces) {
        return Result<void>::Failure(spaces.Error());
    }

    bar.AddSeparator();
    const LevelViewportGizmoSpaceLook& look =
        LevelViewportGizmoSpaceLooks[static_cast<usize>(gizmo->Space())];
    bar.AddIconCommand(EditorViewportCycleCoordinateSystemCommand, *commands,
                       ui::MenuCheckKind::None, look.icon, Text(look.toolTip));
    bar.AddSettingsComboButton(Text(LevelViewportGizmoSpaceLabel), Move(spaces.Value()),
                               Text(LevelViewportGizmoSpaceToolTip));
    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillGizmoSpaces(ui::MenuBuilder& menu,
                                                   LevelViewportPanel& panel) noexcept {
    for (const EditorViewportGizmoSpaceCommand& command : EditorViewportGizmoSpaceCommands) {
        AddLevelViewportCommand(menu, panel, command.id, ui::MenuCheckKind::Radio);
    }

    return Result<void>::Success();
}

Result<void> LevelViewportToolbar::FillRight(ui::ToolBarBuilder& bar,
                                             const MenuFillContext& fill) noexcept {
    const LevelViewportToolbarContext* context = fill.Find<LevelViewportToolbarContext>();
    if (context == nullptr || context->panel == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The level viewport tool bar section has no viewport context; it stays empty");
        return Result<void>::Success();
    }

    // 콤보 다섯은 에셋 미리보기 툴바와 같다(48.4절 4).
    bar.BeginSection(LevelViewportToolbarRightSection);
    return AppendEditorViewportToolbar(bar, allocator_, context->panel->ToolbarTarget());
}

Result<ui::MenuFill> LevelViewportToolbar::MakeFill(
    LevelViewportPanel& panel,
    Result<void> (LevelViewportToolbar::*fill)(ui::MenuBuilder&,
                                               LevelViewportPanel&) noexcept) noexcept {
    LevelViewportToolbar* self = this;
    LevelViewportPanel* target = &panel;
    // 객체·패널·멤버 함수 포인터(8 + 8 + 최대 16 byte)는 inline 한도(48) 안이다.
    return Result<ui::MenuFill>::Success(
        ui::MenuFill::CreateLambda([self, target, fill](ui::MenuBuilder& menu) noexcept {
            return (self->*fill)(menu, *target);
        }));
}

} // namespace rocks::editor
