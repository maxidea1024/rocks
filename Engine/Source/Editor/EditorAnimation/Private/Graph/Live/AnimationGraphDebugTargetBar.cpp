#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphDebugTargetBar.h"

#include "../AnimationGraphEditorRegistration.h"
#include "../AnimationGraphWindow.h"
#include "AnimationGraphLiveControl.h"
#include "AnimationGraphLiveTarget.h"

#include "../../EditorAnimationLog.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/Allocator.h>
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
constexpr TextLiteral TryoutHeadingText =
    Loc("AnimationGraphEditor.DebugTarget.TryoutHeading", "Tryout",
        {.note = "The heading of the characters of the games that run in the editor."});
constexpr TextLiteral WindowsHeadingText =
    Loc("AnimationGraphEditor.DebugTarget.WindowsHeading", "Other Graph Windows",
        {.note = "The heading of the preview characters of other animation graph windows."});
constexpr TextLiteral BusyText =
    Loc("AnimationGraphEditor.DebugTarget.Busy", "The game is busy. Open this menu again.");
constexpr TextLiteral ListFailedText =
    Loc("AnimationGraphEditor.DebugTarget.ListFailed", "The debug targets could not be listed");
constexpr TextLiteral ToolTipText =
    Loc("AnimationGraphEditor.DebugTarget.ToolTip",
        "Chooses the character whose running state is shown on the nodes.");
constexpr ui::VectorImageKey TargetIcon =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/DebugTarget");

// 고른 것의 이름이다.
Text ButtonText(const AnimationGraphLiveTarget& target) noexcept {
    switch (target.kind) {
    case AnimationGraphLiveTargetKind::None:
        return Text(NoneText);
    case AnimationGraphLiveTargetKind::Preview:
        return Text(PreviewText);
    case AnimationGraphLiveTargetKind::Tryout:
    case AnimationGraphLiveTargetKind::Window:
        break;
    }

    return target.Label(target.name.GetAllocator());
}

void AddTarget(ui::MenuBuilder& menu, const SharedPtr<AnimationGraphLiveControl>& control,
               const SharedPtr<AnimationGraphLiveTarget>& target) noexcept {
    const WeakPtr<AnimationGraphLiveControl> weak(control);
    menu.AddEntry(
        target->Label(target->name.GetAllocator()),
        ui::MenuAction{.execute = Delegate<void()>::CreateLambda([weak, target]() noexcept {
                           const SharedPtr<AnimationGraphLiveControl> live = weak.Lock();
                           auto chosen = target->Clone();
                           if (live && chosen) {
                               live->ChooseTarget(Move(chosen.Value()));
                           } else if (!chosen) {
                               Log::Error(LogEditorAnimation,
                                          "A debug target could not be chosen ({Error})",
                                          ErrorCodeName(chosen.Error()));
                           }
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([weak, target]() noexcept {
                           const SharedPtr<AnimationGraphLiveControl> live = weak.Lock();
                           return live && live->Target().IsSame(*target);
                       }),
                       .check = ui::MenuCheckKind::Radio});
}

// 게임과 다른 창의 대상들이다. 지금 대상은 목록에 없어도 보인다.
Result<void> AddTargets(ui::MenuBuilder& menu,
                        const SharedPtr<AnimationGraphLiveControl>& control) noexcept {
    Allocator& allocator = control->Target().name.GetAllocator();
    Array<AnimationGraphLiveTarget> targets(allocator);
    const Result<void> listed = control->ListTargets(targets);
    if (control->NeedsUpdate()) {
        bool isListed = false;
        for (const AnimationGraphLiveTarget& target : targets) {
            isListed = isListed || target.IsSame(control->Target());
        }

        if (!isListed) {
            auto now = control->Target().Clone();
            if (!now) {
                return Result<void>::Failure(now.Error());
            }

            if (auto added = targets.TryPushBack(Move(now.Value())); !added) {
                return added;
            }
        }
    }

    constexpr AnimationGraphLiveTargetKind Kinds[] = {AnimationGraphLiveTargetKind::Tryout,
                                                      AnimationGraphLiveTargetKind::Window};
    for (const AnimationGraphLiveTargetKind kind : Kinds) {
        menu.BeginSection(Text(kind == AnimationGraphLiveTargetKind::Tryout ? TryoutHeadingText
                                                                            : WindowsHeadingText));
        for (AnimationGraphLiveTarget& target : targets) {
            if (target.kind != kind) {
                continue;
            }

            auto shared = SharedPtr<AnimationGraphLiveTarget>::TryMake(allocator, Move(target));
            if (!shared) {
                return Result<void>::Failure(shared.Error());
            }

            AddTarget(menu, control, shared.Value());
        }
    }

    if (!listed && listed.Error() != ErrorCode::NotReady) {
        const bool isBusy = listed.Error() == ErrorCode::Busy;
        if (!isBusy) {
            Log::Warning(LogEditorAnimation, "The debug targets could not be listed ({Error})",
                         ErrorCodeName(listed.Error()));
        }

        menu.BeginSection();
        menu.AddEntry(Text(isBusy ? BusyText : ListFailedText),
                      ui::MenuAction{.canExecute = Delegate<bool()>::CreateLambda(
                                         []() noexcept { return false; })});
    }

    return Result<void>::Success();
}

Result<void> FillSection(ui::ToolBarBuilder& bar, const MenuFillContext& fill,
                         const AnimationGraphEditorRegistration& windows) noexcept {
    const auto* const context = fill.Find<AssetEditorMenuContext>();
    const SharedPtr<AnimationGraphWindow> window =
        windows.FindWindow(context != nullptr ? context->docks : nullptr);
    if (!window || !window->LiveControl() || !window->Commands()) {
        // 내용을 놓은 창이다.
        return Result<void>::Success();
    }

    bar.BeginSection(AnimationGraphEditorDebugTargetSection);
    bar.AddComboButton(ButtonText(window->LiveControl()->Target()), TargetIcon,
                       ui::MenuFill::CreateLambda(
                           [commands = window->Commands(),
                            weak = WeakPtr<AnimationGraphLiveControl>(window->LiveControl())](
                               ui::MenuBuilder& menu) noexcept {
                               menu.BeginSection(Text(HeadingText));
                               menu.AddCommand(AnimationGraphEditorDebugPreviewCommand, *commands,
                                               ui::MenuCheckKind::Radio);
                               menu.AddCommand(AnimationGraphEditorDebugNoneCommand, *commands,
                                               ui::MenuCheckKind::Radio);
                               const SharedPtr<AnimationGraphLiveControl> control = weak.Lock();
                               return control ? AddTargets(menu, control) : Result<void>::Success();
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
