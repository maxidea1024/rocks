#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphCommands.h"

#include "../PlantGraphEditorLog.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphFindResults.h>
#include <Localization/Loc.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral CommandCategoryText =
    Loc("PlantGraphEditor.Commands.Category", "Plant Graph Editor");
constexpr TextLiteral WiresText = Loc("PlantGraphEditor.ToolBar.Wires", "Wires");
constexpr TextLiteral WiresToolTipText =
    Loc("PlantGraphEditor.ToolBar.WiresToolTip", "Choose how wires are drawn");

constexpr ui::VectorImageKey RegenerateIcon =
    ui::VectorImageKey::FromPath("PlantGraphEditor/Regenerate");

struct PlantCommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
    ui::CommandChords chords{};
};

constexpr PlantCommandRow PlantCommandRows[] = {
    {PlantGraphEditorRegenerateCommand,
     Loc("PlantGraphEditor.Commands.Regenerate", "Regenerate"),
     Loc("PlantGraphEditor.Commands.RegenerateToolTip",
         "Forgets the computed results and loaded meshes, and computes the plant again."),
     {.primary = {.key = input::Key::F5}, .secondary = {}}},
    {PlantGraphEditorStopCommand,
     Loc("PlantGraphEditor.Commands.Stop", "Stop"),
     Loc("PlantGraphEditor.Commands.StopToolTip",
         "Stops computing. The next change or Regenerate starts it again."),
     {.primary = {.key = input::Key::Escape}, .secondary = {}}},
    {PlantGraphEditorFindCommand,
     Loc("PlantGraphEditor.Commands.Find", "Find"),
     Loc("PlantGraphEditor.Commands.FindToolTip", "Finds nodes and comments in the graph."),
     {.primary = {.key = input::Key::F, .control = true}, .secondary = {}}},
    {PlantGraphEditorHomeCommand, Loc("PlantGraphEditor.Commands.Home", "Home"),
     Loc("PlantGraphEditor.Commands.HomeToolTip", "Goes to the Export node on the canvas.")},
    {PlantGraphEditorCurveWiresCommand, Loc("PlantGraphEditor.Commands.CurveWires", "Curve"),
     Loc("PlantGraphEditor.Commands.CurveWiresToolTip", "Draws wires as curves.")},
    {PlantGraphEditorLineWiresCommand, Loc("PlantGraphEditor.Commands.LineWires", "Line"),
     Loc("PlantGraphEditor.Commands.LineWiresToolTip",
         "Draws wires as straight lines with rounded corners.")}};

struct PlantMenuRow {
    StringView menu;
    StringView section;
    StringView name;
    Guid command;
    ui::VectorImageKey icon{};
    ui::MenuCheckKind check = ui::MenuCheckKind::None;
};

constexpr PlantMenuRow PlantMenuRows[] = {
    {PlantGraphEditorToolBarName, PlantGraphEditorPlantSection, "Regenerate",
     PlantGraphEditorRegenerateCommand, RegenerateIcon},
    {PlantGraphEditorToolBarName, PlantGraphEditorGraphSection, "Find", PlantGraphEditorFindCommand,
     ui::icons::Search},
    {PlantGraphEditorToolBarName, PlantGraphEditorGraphSection, "Home", PlantGraphEditorHomeCommand,
     editor::GraphHomeIcon},
    {PlantGraphEditorToolBarName, PlantGraphEditorGraphSection, "AutoArrange",
     editor::GraphAutoArrangeCommand, editor::GraphAutoArrangeIcon},
    {PlantGraphEditorWiresMenuName,
     PlantGraphEditorWireShapeSection,
     "CurveWires",
     PlantGraphEditorCurveWiresCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorWiresMenuName,
     PlantGraphEditorWireShapeSection,
     "LineWires",
     PlantGraphEditorLineWiresCommand,
     {},
     ui::MenuCheckKind::Radio}};

void OpenFindResults(const PlantGraphCommandArgs& args) noexcept {
    const SharedPtr<ui::DockManager> docks = args.docks.Lock();
    const SharedPtr<editor::GraphFindResults> find = args.find.Lock();
    if (!docks || !find) {
        return;
    }

    if (auto opened = docks->InvokeTab(PlantGraphEditorFindResultsTab); !opened) {
        Log::Error(LogPlantGraphEditor, "The Find Results tab could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return;
    }

    find->FocusSearch();
}

} // namespace

Result<void> DefinePlantGraphCommands(ui::CommandSet& set) noexcept {
    for (const PlantCommandRow& row : PlantCommandRows) {
        if (auto added = set.Add(row.id, Text(row.label), Text(row.toolTip), row.chords,
                                 Text(CommandCategoryText));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RegisterPlantGraphToolBar(editor::MenuRegistry& menus,
                                       const editor::MenuOwnerToken& owner) noexcept {
    constexpr StringView Sections[] = {PlantGraphEditorPlantSection, PlantGraphEditorGraphSection};
    for (const StringView section : Sections) {
        if (auto added = menus.AddSection(owner, PlantGraphEditorToolBarName, {.name = section});
            !added) {
            return added;
        }
    }

    if (auto added = menus.RegisterMenu(owner, PlantGraphEditorWiresMenuName); !added) {
        return added;
    }

    for (const PlantMenuRow& row : PlantMenuRows) {
        if (auto added = menus.AddEntry(owner, row.menu, row.section,
                                        {.kind = editor::MenuEntryKind::Command,
                                         .name = row.name,
                                         .action = {.check = row.check, .icon = row.icon},
                                         .command = row.command});
            !added) {
            return added;
        }
    }

    return menus.AddEntry(
        owner, PlantGraphEditorToolBarName, PlantGraphEditorGraphSection,
        {.kind = editor::MenuEntryKind::SubMenu,
         .name = "Wires",
         .label = Text(WiresText),
         .action = {.icon = editor::GraphWireStyleIcon, .toolTip = Text(WiresToolTipText)},
         .subMenu = PlantGraphEditorWiresMenuName});
}

Result<SharedPtr<ui::CommandList>>
MakePlantGraphCommandList(Allocator& allocator, PlantGraphCommandArgs&& args) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!args.set || args.bindings == nullptr || !args.regenerate.IsBound() ||
        !args.stop.IsBound() || !args.canStop.IsBound()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 목록은 셋을 참조로만 쥐므로 명령이 재료를 통째로 살려 둔다.
    const ui::BindingManager& bindings = *args.bindings;
    auto shared = SharedPtr<PlantGraphCommandArgs>::TryMake(allocator, Move(args));
    if (!shared) {
        return Made::Failure(shared.Error());
    }

    const SharedPtr<PlantGraphCommandArgs> kept = shared.Value();
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *kept->set, bindings);
    if (!list) {
        return Made::Failure(list.Error());
    }

    const auto isOpen = [kept]() noexcept {
        return static_cast<bool>(editor::LockOpenGraphCanvas(kept->canvas));
    };
    ui::CommandList& commands = *list.Value();
    Result<void> mapped = commands.Map(PlantGraphEditorRegenerateCommand,
                                       {.execute = Delegate<void()>::CreateLambda(
                                            [kept]() noexcept { kept->regenerate.Execute(); }),
                                        .canExecute = Delegate<bool()>::CreateLambda(isOpen)});
    if (mapped) {
        mapped = commands.Map(
            PlantGraphEditorStopCommand,
            {.execute = Delegate<void()>::CreateLambda([kept]() noexcept { kept->stop.Execute(); }),
             .canExecute = Delegate<bool()>::CreateLambda([kept]() noexcept {
                 return editor::LockOpenGraphCanvas(kept->canvas) && kept->canStop.Execute();
             })});
    }

    if (mapped) {
        mapped = commands.Map(PlantGraphEditorFindCommand,
                              {.execute = Delegate<void()>::CreateLambda(
                                   [kept]() noexcept { OpenFindResults(*kept); }),
                               .canExecute = Delegate<bool()>::CreateLambda(isOpen)});
    }

    if (mapped) {
        mapped = commands.Map(
            PlantGraphEditorHomeCommand,
            {.execute = Delegate<void()>::CreateLambda([kept]() noexcept {
                 if (const auto canvas = editor::LockOpenGraphCanvas(kept->canvas)) {
                     (void)editor::GoToGraphHome(*canvas, Span<const Name>(&kept->exportType, 1));
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda(isOpen)});
    }

    if (mapped) {
        mapped =
            commands.Map(PlantGraphEditorCurveWiresCommand,
                         editor::GraphWireShapeAction(kept->canvas, editor::GraphWireShape::Curve));
    }

    if (mapped) {
        mapped =
            commands.Map(PlantGraphEditorLineWiresCommand,
                         editor::GraphWireShapeAction(kept->canvas, editor::GraphWireShape::Line));
    }

    return mapped ? Made::Success(Move(list.Value())) : Made::Failure(mapped.Error());
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
