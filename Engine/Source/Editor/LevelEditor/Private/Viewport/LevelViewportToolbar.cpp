#include "LevelViewportToolbar.h"

#include "../LevelEditorLog.h"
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
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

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
    bar.BeginSection(LevelViewportToolbarRightSection, false);
    bar.AddStretch();
    if (const ui::CommandList* commands = target->Commands()) {
        AppendEditorViewportDisplayCombos(bar, target->Display(), *commands);
    }

    bar.SetBlockResize({.priority = EditorViewportMenuPriority});
    bar.AddIconComboButton(Text(LevelViewportTryoutSettingsLabel),
                           ui::VectorImageKey::FromPath("Viewport/Settings"),
                           ui::MenuFill::CreateLambda([target](ui::MenuBuilder& menu) noexcept {
                               return target->FillSettings(menu);
                           }),
                           Text(LevelViewportTryoutSettingsToolTip));
    return Result<void>::Success();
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

    if (added) {
        added = registry.RegisterMenu(owner, LevelViewportViewModesMenuName);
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
    const EditorViewportToolbarTarget& target = context->panel->ToolbarTarget();
    if (target.commands == nullptr) {
        return Result<void>::Success();
    }

    bar.BeginSection(LevelViewportToolbarLeftSection, false);
    AppendEditorViewportTransform(bar, allocator_, target);
    AppendEditorViewportSnapping(bar, allocator_, target);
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
    bar.BeginSection(LevelViewportToolbarRightSection, false);
    bar.AddStretch();
    return AppendEditorViewportToolbar(bar, allocator_, context->panel->ToolbarTarget());
}

} // namespace rocks::editor
