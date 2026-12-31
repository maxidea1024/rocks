#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCommands.h"

#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreviewCommands.h"
#include "../Preview/AnimationPreviewKind.h"
#include "../Preview/AnimationPreviewMeshBar.h"
#include "../Preview/AnimationSkeletonCommands.h"
#include "AnimationGraphApplying.h"
#include "AnimationGraphNodeActions.h"
#include "Live/AnimationGraphLiveControl.h"
#include "Preview/AnimationGraphPreview.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphFindResults.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace animation_graph_commands {

constexpr TextLiteral CategoryText =
    Loc("AnimationGraphEditor.Commands.Category", "Animation Graph Editor");
constexpr TextLiteral WiresText = Loc("AnimationGraphEditor.ToolBar.Wires", "Wires");
constexpr TextLiteral WiresToolTipText =
    Loc("AnimationGraphEditor.ToolBar.WiresToolTip", "Choose how wires are drawn");

// 모양으로 상태를 가린다. 색을 쓰지 않아도 구별된다.
constexpr ui::VectorImageKey AppliedIcon =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/CompileApplied");
constexpr ui::VectorImageKey UnappliedIcon =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/CompileUnapplied");
constexpr ui::VectorImageKey WarningsIcon =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/CompileWarnings");
constexpr ui::VectorImageKey ErrorsIcon =
    ui::VectorImageKey::FromPath("AnimationGraphEditor/CompileErrors");

struct CommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
    ui::CommandChords chords{};
};

constexpr CommandRow CommandRows[] = {
    {AnimationGraphEditorCompileCommand,
     Loc("AnimationGraphEditor.Commands.Compile", "Compile"),
     Loc("AnimationGraphEditor.Commands.CompileToolTip",
         "Checks this animation graph and uses its changes in levels and Tryout."),
     {.primary = {.key = input::Key::F7}, .secondary = {}}},
    {AnimationGraphEditorFindCommand,
     Loc("AnimationGraphEditor.Commands.Find", "Find"),
     Loc("AnimationGraphEditor.Commands.FindToolTip",
         "Finds nodes, pins and comments in this animation graph."),
     {.primary = {.key = input::Key::F, .control = true}, .secondary = {}}},
    {AnimationGraphEditorHomeCommand, Loc("AnimationGraphEditor.Commands.Home", "Home"),
     Loc("AnimationGraphEditor.Commands.HomeToolTip", "Goes to the result node of this graph.")},
    {AnimationGraphEditorCurveWiresCommand,
     Loc("AnimationGraphEditor.Commands.CurveWires", "Curve"),
     Loc("AnimationGraphEditor.Commands.CurveWiresToolTip", "Draws wires as curves.")},
    {AnimationGraphEditorLineWiresCommand, Loc("AnimationGraphEditor.Commands.LineWires", "Line"),
     Loc("AnimationGraphEditor.Commands.LineWiresToolTip",
         "Draws wires as straight lines with rounded corners.")},
    {AnimationGraphEditorDebugPreviewCommand,
     Loc("AnimationGraphEditor.Commands.DebugPreview", "Preview"),
     Loc("AnimationGraphEditor.Commands.DebugPreviewToolTip",
         "Shows on the nodes what the character in the viewport of this window is playing.")},
    {AnimationGraphEditorDebugNoneCommand, Loc("AnimationGraphEditor.Commands.DebugNone", "None"),
     Loc("AnimationGraphEditor.Commands.DebugNoneToolTip",
         "Does not show the running state on the nodes.")}};

MenuEntryDesc CommandEntry(StringView name, Guid command, ui::VectorImageKey icon = {},
                           ui::MenuCheckKind check = ui::MenuCheckKind::None) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::Command,
                         .name = name,
                         .action = {.check = check, .icon = icon},
                         .command = command};
}

ui::VectorImageKey IconOf(AnimationGraphApplyStatus status) noexcept {
    switch (status) {
    case AnimationGraphApplyStatus::Applied:
        break;
    case AnimationGraphApplyStatus::Unapplied:
    case AnimationGraphApplyStatus::Unknown:
        return UnappliedIcon;
    case AnimationGraphApplyStatus::Warnings:
        return WarningsIcon;
    case AnimationGraphApplyStatus::Errors:
        return ErrorsIcon;
    }

    return AppliedIcon;
}

ui::CommandAction CompileAction(const WeakPtr<AnimationGraphApplying>& weak) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                if (const SharedPtr<AnimationGraphApplying> applying = weak.Lock()) {
                    applying->Compile();
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<AnimationGraphApplying> applying = weak.Lock();
                return applying && applying->CanCompile();
            }),
            .describe = Delegate<Text()>::CreateLambda([weak]() noexcept {
                const SharedPtr<AnimationGraphApplying> applying = weak.Lock();
                return applying ? applying->StatusToolTip() : Text();
            }),
            .icon = Delegate<ui::VectorImageKey()>::CreateLambda([weak]() noexcept {
                const SharedPtr<AnimationGraphApplying> applying = weak.Lock();
                return applying ? IconOf(applying->Status()) : AppliedIcon;
            })};
}

// Home 명령이 쥐는 것이다. 목록은 셋을 참조로만 쥐므로 여기서 셋을 살려 둔다.
struct Home {
    Home(Allocator& allocator, SharedPtr<ui::CommandSet> commandSet,
         SharedPtr<GraphActiveCanvas> activeCanvas) noexcept
        : set(Move(commandSet)), active(Move(activeCanvas)), types(allocator) {
    }

    SharedPtr<ui::CommandSet> set;
    SharedPtr<GraphActiveCanvas> active;
    Array<Name> types;
};

Result<ui::CommandAction> HomeAction(Allocator& allocator,
                                     const AnimationGraphCommandArgs& args) noexcept {
    using Made = Result<ui::CommandAction>;
    auto home = SharedPtr<Home>::TryMake(allocator, allocator, args.set, args.active);
    if (!home) {
        return Made::Failure(home.Error());
    }

    const SharedPtr<Home> target = Move(home.Value());
    if (auto copied = target->types.TryAppend(args.homeTypes); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success({.execute = Delegate<void()>::CreateLambda([target]() noexcept {
                              if (const SharedPtr<GraphCanvas> canvas =
                                      LockOpenGraphCanvas(target->active->canvas)) {
                                  (void)GoToGraphHome(*canvas, target->types.View());
                              }
                          }),
                          .canExecute = Delegate<bool()>::CreateLambda([target]() noexcept {
                              return static_cast<bool>(LockOpenGraphCanvas(target->active->canvas));
                          })});
}

ui::CommandAction FindAction(const AnimationGraphCommandArgs& args) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weakDocks = args.docks,
                                                       weakFind = args.find]() noexcept {
                const SharedPtr<ui::DockManager> docks = weakDocks.Lock();
                const SharedPtr<GraphFindResults> find = weakFind.Lock();
                if (!docks || !find) {
                    return;
                }

                if (auto opened = docks->InvokeTab(AnimationGraphEditorFindResultsTab); !opened) {
                    Log::Error(LogEditorAnimation,
                               "The Find Results tab could not be opened ({Error})",
                               ErrorCodeName(opened.Error()));
                    return;
                }

                find->FocusSearch();
            }),
            .canExecute = Delegate<bool()>::CreateLambda([active = args.active]() noexcept {
                return static_cast<bool>(LockOpenGraphCanvas(active->canvas));
            })};
}

ui::CommandAction NodeAction(const WeakPtr<AnimationGraphNodeActions>& weak,
                             AnimationGraphNodeAction action) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak, action]() noexcept {
                if (const SharedPtr<AnimationGraphNodeActions> actions = weak.Lock()) {
                    actions->Run(action);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak, action]() noexcept {
                const SharedPtr<AnimationGraphNodeActions> actions = weak.Lock();
                return actions && actions->CanRun(action);
            })};
}

ui::CommandAction TargetAction(const WeakPtr<AnimationGraphLiveControl>& weak,
                               AnimationGraphLiveTargetKind target) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([weak, target]() noexcept {
                if (const SharedPtr<AnimationGraphLiveControl> live = weak.Lock()) {
                    live->ChooseTarget(target);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                const SharedPtr<AnimationGraphLiveControl> live = weak.Lock();
                return live && live->IsStarted();
            }),
            .isChecked = Delegate<bool()>::CreateLambda([weak, target]() noexcept {
                const SharedPtr<AnimationGraphLiveControl> live = weak.Lock();
                return live && live->TargetKind() == target;
            })};
}

} // namespace animation_graph_commands

Result<void> DefineAnimationGraphCommands(ui::CommandSet& set, Allocator& allocator) noexcept {
    using namespace animation_graph_commands;
    for (const CommandRow& row : CommandRows) {
        if (auto added =
                set.Add(row.id, Text(row.label), Text(row.toolTip), row.chords, Text(CategoryText));
            !added) {
            return added;
        }
    }

    for (usize index = 0; index < static_cast<usize>(AnimationGraphNodeAction::Count); ++index) {
        const AnimationGraphNodeActionInfo& info =
            AnimationGraphNodeActionInfoOf(static_cast<AnimationGraphNodeAction>(index));
        if (auto added =
                set.Add(info.command, Text(info.label), Text(info.toolTip), {}, Text(CategoryText));
            !added) {
            return added;
        }
    }

    if (auto added = DefineAnimationPreviewMeshCommand(
            set, AnimationGraphEditorApplyPreviewMeshCommand, Text(CategoryText));
        !added) {
        return added;
    }

    if (auto added = DefineAnimationSkeletonCommands(set, AnimationGraphEditorCommandDomain,
                                                     Text(CategoryText));
        !added) {
        return added;
    }

    return DefineAnimationPreviewCommands(set, AnimationGraphEditorCommandDomain,
                                          AnimationPreviewKind::Live, Text(CategoryText),
                                          allocator);
}

Result<void> AddAnimationGraphToolBar(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    using namespace animation_graph_commands;
    constexpr StringView ToolBar = AnimationGraphEditorToolBarName;
    constexpr StringView WiresMenu = AnimationGraphEditorWiresMenuName;
    Result<void> added =
        menus.AddSection(owner, ToolBar, {.name = AnimationGraphEditorToolsSection});
    if (added) {
        added = menus.AddSection(owner, ToolBar, {.name = AnimationGraphEditorGraphSection});
    }

    if (added) {
        added = menus.AddEntry(
            owner, ToolBar, AnimationGraphEditorToolsSection,
            CommandEntry("Compile", AnimationGraphEditorCompileCommand, AppliedIcon));
    }

    if (added) {
        added = menus.AddEntry(
            owner, ToolBar, AnimationGraphEditorToolsSection,
            CommandEntry("Find", AnimationGraphEditorFindCommand, ui::icons::Search));
    }

    if (added) {
        added =
            menus.AddEntry(owner, ToolBar, AnimationGraphEditorToolsSection,
                           CommandEntry("Home", AnimationGraphEditorHomeCommand, GraphHomeIcon));
    }

    if (added) {
        added = menus.AddEntry(
            owner, ToolBar, AnimationGraphEditorGraphSection,
            CommandEntry("AutoArrange", GraphAutoArrangeCommand, GraphAutoArrangeIcon));
    }

    if (added) {
        added = menus.AddEntry(
            owner, ToolBar, AnimationGraphEditorGraphSection,
            {.kind = MenuEntryKind::SubMenu,
             .name = "Wires",
             .label = Text(WiresText),
             .action = {.icon = GraphWireStyleIcon, .toolTip = Text(WiresToolTipText)},
             .subMenu = WiresMenu});
    }

    if (added) {
        added = menus.RegisterMenu(owner, WiresMenu);
    }

    if (added) {
        added = menus.AddEntry(owner, WiresMenu, AnimationGraphEditorWireShapeSection,
                               CommandEntry("CurveWires", AnimationGraphEditorCurveWiresCommand, {},
                                            ui::MenuCheckKind::Radio));
    }

    if (added) {
        added = menus.AddEntry(owner, WiresMenu, AnimationGraphEditorWireShapeSection,
                               CommandEntry("LineWires", AnimationGraphEditorLineWiresCommand, {},
                                            ui::MenuCheckKind::Radio));
    }

    return added;
}

Result<SharedPtr<ui::CommandList>>
MakeAnimationGraphCommandList(Allocator& allocator,
                              const AnimationGraphCommandArgs& args) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    using namespace animation_graph_commands;
    if (!args.set || !args.active || args.bindings == nullptr || args.homeTypes.IsEmpty()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto list =
        SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *args.set, *args.bindings);
    if (!list) {
        return Made::Failure(list.Error());
    }

    auto home = HomeAction(allocator, args);
    Result<void> mapped =
        home ? list.Value()->Map(AnimationGraphEditorHomeCommand, Move(home.Value()))
             : Result<void>::Failure(home.Error());
    if (mapped) {
        mapped =
            list.Value()->Map(AnimationGraphEditorCompileCommand, CompileAction(args.applying));
    }

    if (mapped) {
        mapped = list.Value()->Map(AnimationGraphEditorFindCommand, FindAction(args));
    }

    if (mapped) {
        mapped = list.Value()->Map(AnimationGraphEditorCurveWiresCommand,
                                   GraphWireShapeAction(args.active, GraphWireShape::Curve));
    }

    if (mapped) {
        mapped = list.Value()->Map(AnimationGraphEditorLineWiresCommand,
                                   GraphWireShapeAction(args.active, GraphWireShape::Line));
    }

    if (mapped) {
        mapped = list.Value()->Map(AnimationGraphEditorDebugPreviewCommand,
                                   TargetAction(args.live, AnimationGraphLiveTargetKind::Preview));
    }

    if (mapped) {
        mapped = list.Value()->Map(AnimationGraphEditorDebugNoneCommand,
                                   TargetAction(args.live, AnimationGraphLiveTargetKind::None));
    }

    for (usize index = 0; mapped && index < static_cast<usize>(AnimationGraphNodeAction::Count);
         ++index) {
        const auto action = static_cast<AnimationGraphNodeAction>(index);
        mapped = list.Value()->Map(AnimationGraphNodeActionInfoOf(action).command,
                                   NodeAction(args.actions, action));
    }

    if (mapped) {
        const SharedPtr<AnimationGraphPreview> preview = args.preview.Lock();
        mapped = MapAnimationPreviewMeshCommand(
            *list.Value(), AnimationGraphEditorApplyPreviewMeshCommand,
            preview ? WeakPtr<AnimationPreviewPanel>(preview->Panel())
                    : WeakPtr<AnimationPreviewPanel>());
    }

    if (mapped) {
        mapped = MapAnimationPreviewCommands(
            *list.Value(), AnimationGraphEditorCommandDomain, AnimationPreviewKind::Live,
            WeakPtr<AnimationPreviewControl>(
                SharedPtr<AnimationPreviewControl>(args.preview.Lock())));
    }

    if (mapped) {
        const SharedPtr<AnimationGraphPreview> preview = args.preview.Lock();
        mapped =
            MapAnimationSkeletonCommands(*list.Value(), AnimationGraphEditorCommandDomain,
                                         preview ? WeakPtr<AnimationPreviewPanel>(preview->Panel())
                                                 : WeakPtr<AnimationPreviewPanel>(),
                                         allocator);
    }

    return mapped ? Made::Success(Move(list.Value())) : Made::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
