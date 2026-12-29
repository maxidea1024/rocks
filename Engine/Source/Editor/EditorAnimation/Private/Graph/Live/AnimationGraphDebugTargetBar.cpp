#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphDebugTargetBar.h"

#include "../AnimationGraphEditorRegistration.h"
#include "../AnimationGraphWindow.h"
#include "AnimationGraphLiveControl.h"
#include "AnimationGraphLiveTarget.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace animation_graph_debug_target_bar {

constexpr TextLiteral HeadingText = Loc("AnimationGraphEditor.DebugTarget.Heading", "Debug Target");
constexpr TextLiteral PreviewText =
    Loc("AnimationGraphEditor.DebugTarget.Preview", "Preview",
        {.note = "The preview character of this window is the debug target. Shown on a toolbar "
                 "button."});
constexpr TextLiteral NoneText = Loc("AnimationGraphEditor.DebugTarget.None", "No Debug Target");
constexpr TextLiteral ToolTipText =
    Loc("AnimationGraphEditor.DebugTarget.ToolTip",
        "Chooses the character whose running state is shown on the nodes.");
constexpr ui::VectorImageKey TargetIcon =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/DebugTarget");

Result<void> FillSection(ui::ToolBarBuilder& bar, const MenuFillContext& fill,
                         const AnimationGraphEditorRegistration& windows) noexcept {
    const auto* const context = fill.Find<AssetEditorMenuContext>();
    const SharedPtr<AnimationGraphWindow> window =
        windows.FindWindow(context != nullptr ? context->docks : nullptr);
    if (!window || !window->LiveControl() || !window->Commands()) {
        // 내용을 놓은 창이다.
        return Result<void>::Success();
    }

    const bool hasTarget =
        window->LiveControl()->TargetKind() != AnimationGraphLiveTargetKind::None;
    bar.BeginSection(AnimationGraphEditorDebugTargetSection);
    bar.AddComboButton(
        Text(hasTarget ? PreviewText : NoneText), TargetIcon,
        ui::MenuFill::CreateLambda([commands = window->Commands()](ui::MenuBuilder& menu) noexcept {
            menu.BeginSection(Text(HeadingText));
            menu.AddCommand(AnimationGraphEditorDebugPreviewCommand, *commands,
                            ui::MenuCheckKind::Radio);
            menu.AddCommand(AnimationGraphEditorDebugNoneCommand, *commands,
                            ui::MenuCheckKind::Radio);
            return Result<void>::Success();
        }),
        Text(ToolTipText));
    return Result<void>::Success();
}

} // namespace animation_graph_debug_target_bar

Result<void>
AddAnimationGraphDebugTargetBar(MenuRegistry& menus, const MenuOwnerToken& owner,
                                const AnimationGraphEditorRegistration& windows) noexcept {
    return menus.AddDynamicSection(
        owner, AnimationGraphEditorToolBarName, {.name = AnimationGraphEditorDebugTargetSection},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [shown = &windows](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                 return animation_graph_debug_target_bar::FillSection(bar, fill, *shown);
             })});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
