#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphCommands.h"

#include "../Preview/PlantPreview.h"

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
constexpr TextLiteral ShowText = Loc("PlantGraphEditor.ToolBar.Show", "Show");
constexpr TextLiteral ShowToolTipText =
    Loc("PlantGraphEditor.ToolBar.ShowToolTip", "Choose what the preview shows");
constexpr TextLiteral ColorText = Loc("PlantGraphEditor.ToolBar.Color", "Color Skeleton By");
constexpr TextLiteral ColorToolTipText =
    Loc("PlantGraphEditor.ToolBar.ColorToolTip", "Choose the value that colors the skeleton");
constexpr TextLiteral DirectionText = Loc("PlantGraphEditor.ToolBar.Direction", "Directions");
constexpr TextLiteral DirectionToolTipText =
    Loc("PlantGraphEditor.ToolBar.DirectionToolTip", "Choose the bud direction to draw");
constexpr TextLiteral WiresText = Loc("PlantGraphEditor.ToolBar.Wires", "Wires");
constexpr TextLiteral WiresToolTipText =
    Loc("PlantGraphEditor.ToolBar.WiresToolTip", "Choose how wires are drawn");

constexpr ui::VectorImageKey RegenerateIcon =
    ui::VectorImageKey::FromPath("PlantGraphEditor/Regenerate");
constexpr ui::VectorImageKey ExportIcon = ui::VectorImageKey::FromPath("PlantGraphEditor/Export");

constexpr ui::VectorImageKey GraphIcon =
    ui::VectorImageKey::FromPath("PlantGraphEditor/PlantGraph");

// 뷰포트의 Show 메뉴와 같은 그림이다.
constexpr ui::VectorImageKey ShowIcon = ui::VectorImageKey::FromPath("Viewport/Show");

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
    {PlantGraphEditorExportCommand,
     Loc("PlantGraphEditor.Commands.Export", "Export..."),
     Loc("PlantGraphEditor.Commands.ExportToolTip",
         "Writes the meshes of the Export nodes to assets, after showing what would change."),
     {.primary = {.key = input::Key::E, .control = true}, .secondary = {}}},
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
         "Draws wires as straight lines with rounded corners.")},
    {PlantGraphEditorLockPreviewCommand,
     Loc("PlantGraphEditor.Commands.LockPreview", "Lock Preview"),
     Loc("PlantGraphEditor.Commands.LockPreviewToolTip",
         "Keeps showing this node while you select and edit other nodes."),
     {.primary = {.key = input::Key::L, .control = true}, .secondary = {}}},
    {PlantGraphEditorShowTrunkCommand, Loc("PlantGraphEditor.Commands.ShowTrunk", "Trunk"),
     Loc("PlantGraphEditor.Commands.ShowTrunkToolTip", "Shows the trunk and the branches.")},
    {PlantGraphEditorShowLeavesCommand, Loc("PlantGraphEditor.Commands.ShowLeaves", "Leaves"),
     Loc("PlantGraphEditor.Commands.ShowLeavesToolTip", "Shows the placed foliage meshes.")},
    {PlantGraphEditorShowSkeletonCommand,
     Loc("PlantGraphEditor.Commands.ShowSkeleton", "Skeleton Points"),
     Loc("PlantGraphEditor.Commands.ShowSkeletonToolTip",
         "Draws the points of every branch and the lines between them.")},
    {PlantGraphEditorShowBonesCommand, Loc("PlantGraphEditor.Commands.ShowBones", "Bones"),
     Loc("PlantGraphEditor.Commands.ShowBonesToolTip", "Draws the bones of the plant.")},
    {PlantGraphEditorShowBoundsCommand, Loc("PlantGraphEditor.Commands.ShowBounds", "Bounds"),
     Loc("PlantGraphEditor.Commands.ShowBoundsToolTip", "Draws the box around the plant.")},
    {PlantGraphEditorViewFinalCommand, Loc("PlantGraphEditor.Commands.ViewFinal", "Final"),
     Loc("PlantGraphEditor.Commands.ViewFinalToolTip", "Shows the trunk and the leaves.")},
    {PlantGraphEditorViewTrunkOnlyCommand,
     Loc("PlantGraphEditor.Commands.ViewTrunkOnly", "Trunk Only"),
     Loc("PlantGraphEditor.Commands.ViewTrunkOnlyToolTip", "Shows the trunk without leaves.")},
    {PlantGraphEditorViewSkeletonCommand, Loc("PlantGraphEditor.Commands.ViewSkeleton", "Skeleton"),
     Loc("PlantGraphEditor.Commands.ViewSkeletonToolTip",
         "Shows only the points and lines of the branches.")},
    {PlantGraphEditorViewBonesCommand,
     Loc("PlantGraphEditor.Commands.ViewBones", "Trunk and Bones"),
     Loc("PlantGraphEditor.Commands.ViewBonesToolTip", "Shows the bones over the trunk.")},
    {PlantGraphEditorShowPersonCommand, Loc("PlantGraphEditor.Commands.ShowPerson", "Person"),
     Loc("PlantGraphEditor.Commands.ShowPersonToolTip",
         "Shows a person 180 cm tall beside the plant.")},
    {PlantGraphEditorShowRulerCommand, Loc("PlantGraphEditor.Commands.ShowRuler", "Ruler"),
     Loc("PlantGraphEditor.Commands.ShowRulerToolTip",
         "Shows rulers for the height and the width of the plant.")},
    {PlantGraphEditorColorByNoneCommand,
     Loc("PlantGraphEditor.Commands.ColorByNone", "Single Color"),
     Loc("PlantGraphEditor.Commands.ColorByNoneToolTip", "Draws the skeleton in one color.")},
    {PlantGraphEditorColorByRadiusCommand, Loc("PlantGraphEditor.Commands.ColorByRadius", "Radius"),
     Loc("PlantGraphEditor.Commands.ColorByRadiusToolTip",
         "Colors the skeleton by the thickness of the branches.")},
    {PlantGraphEditorColorByLengthFromRootCommand,
     Loc("PlantGraphEditor.Commands.ColorByLengthFromRoot", "Distance from Root"),
     Loc("PlantGraphEditor.Commands.ColorByLengthFromRootToolTip",
         "Colors the skeleton by the distance along the branches from the root.")},
    {PlantGraphEditorColorByGenerationCommand,
     Loc("PlantGraphEditor.Commands.ColorByGeneration", "Generation"),
     Loc("PlantGraphEditor.Commands.ColorByGenerationToolTip",
         "Colors the skeleton by how many times it has branched.")},
    {PlantGraphEditorColorByAgeCommand, Loc("PlantGraphEditor.Commands.ColorByAge", "Age"),
     Loc("PlantGraphEditor.Commands.ColorByAgeToolTip",
         "Colors the skeleton by the age of the buds.")},
    {PlantGraphEditorColorByLightCommand, Loc("PlantGraphEditor.Commands.ColorByLight", "Light"),
     Loc("PlantGraphEditor.Commands.ColorByLightToolTip",
         "Colors the skeleton by the light the buds received.")},
    {PlantGraphEditorColorByEthyleneCommand,
     Loc("PlantGraphEditor.Commands.ColorByEthylene", "Ethylene"),
     Loc("PlantGraphEditor.Commands.ColorByEthyleneToolTip",
         "Colors the skeleton by the hormone that builds up toward the root.")},
    {PlantGraphEditorShowValueTextCommand,
     Loc("PlantGraphEditor.Commands.ShowValueText", "Value Text"),
     Loc("PlantGraphEditor.Commands.ShowValueTextToolTip",
         "Writes the value that colors the skeleton beside each point.")},
    {PlantGraphEditorShowValueSpheresCommand,
     Loc("PlantGraphEditor.Commands.ShowValueSpheres", "Value Spheres"),
     Loc("PlantGraphEditor.Commands.ShowValueSpheresToolTip",
         "Draws a sphere at each point, sized by the value that colors the skeleton.")},
    {PlantGraphEditorDirectionNoneCommand, Loc("PlantGraphEditor.Commands.DirectionNone", "None"),
     Loc("PlantGraphEditor.Commands.DirectionNoneToolTip", "Draws no directions.")},
    {PlantGraphEditorDirectionGrowthCommand,
     Loc("PlantGraphEditor.Commands.DirectionGrowth", "Growth"),
     Loc("PlantGraphEditor.Commands.DirectionGrowthToolTip", "Draws the way each bud grows.")},
    {PlantGraphEditorDirectionSideBudCommand,
     Loc("PlantGraphEditor.Commands.DirectionSideBud", "Side Bud"),
     Loc("PlantGraphEditor.Commands.DirectionSideBudToolTip",
         "Draws the way the side bud of each point leaves.")},
    {PlantGraphEditorDirectionLightCommand,
     Loc("PlantGraphEditor.Commands.DirectionLight", "Light"),
     Loc("PlantGraphEditor.Commands.DirectionLightToolTip", "Draws the way to the most light.")},
    {PlantGraphEditorDirectionGuideCommand,
     Loc("PlantGraphEditor.Commands.DirectionGuide", "Guide"),
     Loc("PlantGraphEditor.Commands.DirectionGuideToolTip", "Draws the way each bud is led.")},
    {PlantGraphEditorAutomaticRangeCommand,
     Loc("PlantGraphEditor.Commands.AutomaticRange", "Automatic Range"),
     Loc("PlantGraphEditor.Commands.AutomaticRangeToolTip",
         "Colors from the least to the greatest value of the plant.")},
    {PlantGraphEditorOpenGraphCommand, Loc("PlantGraphEditor.Commands.OpenGraph", "Open Graph"),
     Loc("PlantGraphEditor.Commands.OpenGraphToolTip",
         "Opens the plant graph that this instance changes.")}};

struct PlantValueRow {
    Guid command;
    PlantPreviewValue value;
};

constexpr PlantValueRow PlantValueRows[] = {
    {PlantGraphEditorColorByNoneCommand, PlantPreviewValue::None},
    {PlantGraphEditorColorByRadiusCommand, PlantPreviewValue::Radius},
    {PlantGraphEditorColorByLengthFromRootCommand, PlantPreviewValue::LengthFromRoot},
    {PlantGraphEditorColorByGenerationCommand, PlantPreviewValue::Generation},
    {PlantGraphEditorColorByAgeCommand, PlantPreviewValue::Age},
    {PlantGraphEditorColorByLightCommand, PlantPreviewValue::Light},
    {PlantGraphEditorColorByEthyleneCommand, PlantPreviewValue::Ethylene}};

struct PlantDirectionRow {
    Guid command;
    PlantPreviewDirection direction;
};

constexpr PlantDirectionRow PlantDirectionRows[] = {
    {PlantGraphEditorDirectionNoneCommand, PlantPreviewDirection::None},
    {PlantGraphEditorDirectionGrowthCommand, PlantPreviewDirection::Growth},
    {PlantGraphEditorDirectionSideBudCommand, PlantPreviewDirection::SideBud},
    {PlantGraphEditorDirectionLightCommand, PlantPreviewDirection::Light},
    {PlantGraphEditorDirectionGuideCommand, PlantPreviewDirection::Guide}};

// 켜고 끄는 표시다.
struct PlantDisplayRow {
    Guid command;
    bool PlantValueDisplay::* flag;
};

constexpr PlantDisplayRow PlantDisplayRows[] = {
    {PlantGraphEditorShowValueTextCommand, &PlantValueDisplay::hasText},
    {PlantGraphEditorShowValueSpheresCommand, &PlantValueDisplay::hasSpheres}};

struct PlantPartRow {
    Guid command;
    PlantPreviewPart part;
};

constexpr PlantPartRow PlantPartRows[] = {
    {PlantGraphEditorShowTrunkCommand, PlantPreviewPart::Trunk},
    {PlantGraphEditorShowLeavesCommand, PlantPreviewPart::Leaves},
    {PlantGraphEditorShowSkeletonCommand, PlantPreviewPart::Skeleton},
    {PlantGraphEditorShowBonesCommand, PlantPreviewPart::Bones},
    {PlantGraphEditorShowBoundsCommand, PlantPreviewPart::Bounds},
    {PlantGraphEditorShowPersonCommand, PlantPreviewPart::Person},
    {PlantGraphEditorShowRulerCommand, PlantPreviewPart::Ruler}};

struct PlantViewRow {
    Guid command;
    PlantPreviewView view;
};

constexpr PlantViewRow PlantViewRows[] = {
    {PlantGraphEditorViewFinalCommand, PlantPreviewView::Final()},
    {PlantGraphEditorViewTrunkOnlyCommand, PlantPreviewView::Of(PlantPreviewPart::Trunk)},
    {PlantGraphEditorViewSkeletonCommand, PlantPreviewView::Of(PlantPreviewPart::Skeleton)},
    {PlantGraphEditorViewBonesCommand, PlantPreviewView::Of(PlantPreviewPart::Trunk) |
                                           PlantPreviewView::Of(PlantPreviewPart::Bones)}};

struct PlantMenuRow {
    StringView menu;
    StringView section;
    StringView name;
    Guid command;
    ui::VectorImageKey icon{};
    ui::MenuCheckKind check = ui::MenuCheckKind::None;
};

constexpr PlantMenuRow PlantInstanceMenuRows[] = {
    {PlantInstanceEditorToolBarName, PlantGraphEditorPlantSection, "Regenerate",
     PlantGraphEditorRegenerateCommand, RegenerateIcon},
    {PlantInstanceEditorToolBarName, PlantGraphEditorPlantSection, "Export",
     PlantGraphEditorExportCommand, ExportIcon},
    {PlantInstanceEditorToolBarName, PlantGraphEditorPlantSection, "OpenGraph",
     PlantGraphEditorOpenGraphCommand, GraphIcon}};

constexpr PlantMenuRow PlantMenuRows[] = {
    {PlantGraphEditorToolBarName, PlantGraphEditorPlantSection, "Regenerate",
     PlantGraphEditorRegenerateCommand, RegenerateIcon},
    {PlantGraphEditorToolBarName, PlantGraphEditorPlantSection, "Export",
     PlantGraphEditorExportCommand, ExportIcon},
    {PlantGraphEditorToolBarName, PlantGraphEditorPlantSection, "LockPreview",
     PlantGraphEditorLockPreviewCommand, ui::icons::Lock, ui::MenuCheckKind::Check},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowViewsSection,
     "ViewFinal",
     PlantGraphEditorViewFinalCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowViewsSection,
     "ViewTrunkOnly",
     PlantGraphEditorViewTrunkOnlyCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowViewsSection,
     "ViewSkeleton",
     PlantGraphEditorViewSkeletonCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowViewsSection,
     "ViewBones",
     PlantGraphEditorViewBonesCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowPartsSection,
     "ShowTrunk",
     PlantGraphEditorShowTrunkCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowPartsSection,
     "ShowLeaves",
     PlantGraphEditorShowLeavesCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowPartsSection,
     "ShowSkeleton",
     PlantGraphEditorShowSkeletonCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowPartsSection,
     "ShowBones",
     PlantGraphEditorShowBonesCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowPartsSection,
     "ShowBounds",
     PlantGraphEditorShowBoundsCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowPartsSection,
     "ShowPerson",
     PlantGraphEditorShowPersonCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowPartsSection,
     "ShowRuler",
     PlantGraphEditorShowRulerCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorColorMenuName,
     PlantGraphEditorColorSection,
     "ColorByNone",
     PlantGraphEditorColorByNoneCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorColorMenuName,
     PlantGraphEditorColorSection,
     "ColorByRadius",
     PlantGraphEditorColorByRadiusCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorColorMenuName,
     PlantGraphEditorColorSection,
     "ColorByLengthFromRoot",
     PlantGraphEditorColorByLengthFromRootCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorColorMenuName,
     PlantGraphEditorColorSection,
     "ColorByGeneration",
     PlantGraphEditorColorByGenerationCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorColorMenuName,
     PlantGraphEditorColorSection,
     "ColorByAge",
     PlantGraphEditorColorByAgeCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorColorMenuName,
     PlantGraphEditorColorSection,
     "ColorByLight",
     PlantGraphEditorColorByLightCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorColorMenuName,
     PlantGraphEditorColorSection,
     "ColorByEthylene",
     PlantGraphEditorColorByEthyleneCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorToolBarName, PlantGraphEditorGraphSection, "Find", PlantGraphEditorFindCommand,
     ui::icons::Search},
    {PlantGraphEditorToolBarName, PlantGraphEditorGraphSection, "Home", PlantGraphEditorHomeCommand,
     editor::GraphHomeIcon},
    {PlantGraphEditorToolBarName, PlantGraphEditorGraphSection, "AutoArrange",
     editor::GraphAutoArrangeCommand, editor::GraphAutoArrangeIcon},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowValuesSection,
     "ShowValueText",
     PlantGraphEditorShowValueTextCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorShowMenuName,
     PlantGraphEditorShowValuesSection,
     "ShowValueSpheres",
     PlantGraphEditorShowValueSpheresCommand,
     {},
     ui::MenuCheckKind::Check},
    {PlantGraphEditorDirectionMenuName,
     PlantGraphEditorDirectionSection,
     "DirectionNone",
     PlantGraphEditorDirectionNoneCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorDirectionMenuName,
     PlantGraphEditorDirectionSection,
     "DirectionGrowth",
     PlantGraphEditorDirectionGrowthCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorDirectionMenuName,
     PlantGraphEditorDirectionSection,
     "DirectionSideBud",
     PlantGraphEditorDirectionSideBudCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorDirectionMenuName,
     PlantGraphEditorDirectionSection,
     "DirectionLight",
     PlantGraphEditorDirectionLightCommand,
     {},
     ui::MenuCheckKind::Radio},
    {PlantGraphEditorDirectionMenuName,
     PlantGraphEditorDirectionSection,
     "DirectionGuide",
     PlantGraphEditorDirectionGuideCommand,
     {},
     ui::MenuCheckKind::Radio},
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

bool HasOpenGraph(const PlantGraphCommandArgs& args) noexcept {
    return args.isOpen.Execute();
}

ui::CommandAction PartAction(const SharedPtr<PlantGraphCommandArgs>& kept,
                             PlantPreviewPart part) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([kept, part]() noexcept {
                PlantPreviewView view = kept->view.Execute();
                view.Set(part, !view.Shows(part));
                kept->setView.Execute(view);
            }),
            .canExecute =
                Delegate<bool()>::CreateLambda([kept]() noexcept { return HasOpenGraph(*kept); }),
            .isChecked = Delegate<bool()>::CreateLambda([kept, part]() noexcept {
                return HasOpenGraph(*kept) && kept->view.Execute().Shows(part);
            })};
}

ui::CommandAction ViewAction(const SharedPtr<PlantGraphCommandArgs>& kept,
                             PlantPreviewView view) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([kept, view]() noexcept {
                kept->setView.Execute(kept->view.Execute().WithLayersOf(view));
            }),
            .canExecute =
                Delegate<bool()>::CreateLambda([kept]() noexcept { return HasOpenGraph(*kept); }),
            .isChecked = Delegate<bool()>::CreateLambda([kept, view]() noexcept {
                const PlantPreviewView now =
                    HasOpenGraph(*kept) ? kept->view.Execute() : PlantPreviewView::Final();
                return HasOpenGraph(*kept) && now == now.WithLayersOf(view);
            })};
}

ui::CommandAction ValueAction(const SharedPtr<PlantGraphCommandArgs>& kept,
                              PlantPreviewValue value) noexcept {
    return {.execute = Delegate<void()>::CreateLambda(
                [kept, value]() noexcept { kept->setValue.Execute(value); }),
            .canExecute =
                Delegate<bool()>::CreateLambda([kept]() noexcept { return HasOpenGraph(*kept); }),
            .isChecked = Delegate<bool()>::CreateLambda([kept, value]() noexcept {
                return HasOpenGraph(*kept) && kept->value.Execute() == value;
            })};
}

ui::CommandAction DisplayAction(const SharedPtr<PlantGraphCommandArgs>& kept,
                                bool PlantValueDisplay::* flag) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([kept, flag]() noexcept {
                PlantValueDisplay display = kept->display.Execute();
                display.*flag = !(display.*flag);
                kept->setDisplay.Execute(display);
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [kept]() noexcept { return HasOpenGraph(*kept) && kept->hasValue.Execute(); }),
            .isChecked = Delegate<bool()>::CreateLambda([kept, flag]() noexcept {
                return HasOpenGraph(*kept) && kept->display.Execute().*flag;
            })};
}

ui::CommandAction DirectionAction(const SharedPtr<PlantGraphCommandArgs>& kept,
                                  PlantPreviewDirection direction) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([kept, direction]() noexcept {
                PlantValueDisplay display = kept->display.Execute();
                display.direction = direction;
                kept->setDisplay.Execute(display);
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [kept]() noexcept { return HasOpenGraph(*kept) && kept->hasDirections.Execute(); }),
            .isChecked = Delegate<bool()>::CreateLambda([kept, direction]() noexcept {
                return HasOpenGraph(*kept) && kept->display.Execute().direction == direction;
            })};
}

ui::CommandAction AutomaticRangeAction(const SharedPtr<PlantGraphCommandArgs>& kept) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([kept]() noexcept {
                PlantValueDisplay display = kept->display.Execute();
                display.range = {};
                kept->setDisplay.Execute(display);
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [kept]() noexcept { return HasOpenGraph(*kept) && kept->hasValue.Execute(); }),
            .isChecked = Delegate<bool()>::CreateLambda([kept]() noexcept {
                return HasOpenGraph(*kept) && !kept->display.Execute().range.HasValue();
            })};
}

// 캔버스가 있는 창의 명령이다.
Result<void> MapGraphCommands(ui::CommandList& commands,
                              const SharedPtr<PlantGraphCommandArgs>& kept) noexcept {
    const auto isOpen = [kept]() noexcept { return HasOpenGraph(*kept); };
    Result<void> mapped = commands.Map(
        PlantGraphEditorFindCommand,
        {.execute = Delegate<void()>::CreateLambda([kept]() noexcept { OpenFindResults(*kept); }),
         .canExecute = Delegate<bool()>::CreateLambda(isOpen)});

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

    if (mapped) {
        mapped = commands.Map(
            PlantGraphEditorLockPreviewCommand,
            {.execute =
                 Delegate<void()>::CreateLambda([kept]() noexcept { kept->toggleLock.Execute(); }),
             .canExecute = Delegate<bool()>::CreateLambda(isOpen),
             .isChecked = Delegate<bool()>::CreateLambda(
                 [kept, isOpen]() noexcept { return isOpen() && kept->isLocked.Execute(); })});
    }

    return mapped;
}

Result<void> AddPlantMenuRows(editor::MenuRegistry& menus, const editor::MenuOwnerToken& owner,
                              Span<const PlantMenuRow> rows) noexcept {
    for (const PlantMenuRow& row : rows) {
        if (auto added = menus.AddEntry(owner, row.menu, row.section,
                                        {.kind = editor::MenuEntryKind::Command,
                                         .name = row.name,
                                         .action = {.check = row.check, .icon = row.icon},
                                         .command = row.command});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddShowMenu(editor::MenuRegistry& menus, const editor::MenuOwnerToken& owner,
                         StringView toolBar) noexcept {
    return menus.AddEntry(owner, toolBar, PlantGraphEditorPlantSection,
                          {.kind = editor::MenuEntryKind::SubMenu,
                           .name = "Show",
                           .label = Text(ShowText),
                           .action = {.icon = ShowIcon, .toolTip = Text(ShowToolTipText)},
                           .subMenu = PlantGraphEditorShowMenuName});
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

    constexpr StringView Menus[] = {PlantGraphEditorWiresMenuName, PlantGraphEditorShowMenuName,
                                    PlantGraphEditorColorMenuName,
                                    PlantGraphEditorDirectionMenuName};
    for (const StringView menu : Menus) {
        if (auto added = menus.RegisterMenu(owner, menu); !added) {
            return added;
        }
    }

    if (auto added = AddPlantMenuRows(menus, owner, PlantMenuRows); !added) {
        return added;
    }

    if (auto added = AddShowMenu(menus, owner, PlantGraphEditorToolBarName); !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, PlantGraphEditorShowMenuName, PlantGraphEditorShowPartsSection,
                           {.kind = editor::MenuEntryKind::SubMenu,
                            .name = "Color",
                            .label = Text(ColorText),
                            .action = {.toolTip = Text(ColorToolTipText)},
                            .subMenu = PlantGraphEditorColorMenuName});
        !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, PlantGraphEditorShowMenuName, PlantGraphEditorShowValuesSection,
                           {.kind = editor::MenuEntryKind::SubMenu,
                            .name = "Direction",
                            .label = Text(DirectionText),
                            .action = {.toolTip = Text(DirectionToolTipText)},
                            .subMenu = PlantGraphEditorDirectionMenuName});
        !added) {
        return added;
    }

    return menus.AddEntry(
        owner, PlantGraphEditorToolBarName, PlantGraphEditorGraphSection,
        {.kind = editor::MenuEntryKind::SubMenu,
         .name = "Wires",
         .label = Text(WiresText),
         .action = {.icon = editor::GraphWireStyleIcon, .toolTip = Text(WiresToolTipText)},
         .subMenu = PlantGraphEditorWiresMenuName});
}

Result<void> RegisterPlantInstanceToolBar(editor::MenuRegistry& menus,
                                          const editor::MenuOwnerToken& owner) noexcept {
    auto added = menus.AddSection(owner, PlantInstanceEditorToolBarName,
                                  {.name = PlantGraphEditorPlantSection});
    added = added ? AddPlantMenuRows(menus, owner, PlantInstanceMenuRows) : Move(added);
    return added ? AddShowMenu(menus, owner, PlantInstanceEditorToolBarName) : Move(added);
}

void BindPlantPreview(PlantGraphCommandArgs& args, PlantPreview& preview) noexcept {
    PlantPreview* const shown = &preview;
    args.view =
        Delegate<PlantPreviewView()>::CreateLambda([shown]() noexcept { return shown->View(); });
    args.setView = Delegate<void(PlantPreviewView)>::CreateLambda(
        [shown](PlantPreviewView view) noexcept { shown->SetView(view); });
    args.value =
        Delegate<PlantPreviewValue()>::CreateLambda([shown]() noexcept { return shown->Value(); });
    args.setValue = Delegate<void(PlantPreviewValue)>::CreateLambda(
        [shown](PlantPreviewValue value) noexcept { shown->SetValue(value); });
    args.display = Delegate<PlantValueDisplay()>::CreateLambda(
        [shown]() noexcept { return shown->Display(); });
    args.setDisplay = Delegate<void(const PlantValueDisplay&)>::CreateLambda(
        [shown](const PlantValueDisplay& display) noexcept { shown->SetDisplay(display); });
    args.hasValue =
        Delegate<bool()>::CreateLambda([shown]() noexcept { return shown->HasValue(); });
    args.hasDirections =
        Delegate<bool()>::CreateLambda([shown]() noexcept { return shown->HasDirections(); });
}

Result<SharedPtr<ui::CommandList>>
MakePlantGraphCommandList(Allocator& allocator, PlantGraphCommandArgs&& args) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!args.set || args.bindings == nullptr || !args.regenerate.IsBound() ||
        !args.stop.IsBound() || !args.canStop.IsBound() || !args.isOpen.IsBound() ||
        !args.view.IsBound() || !args.setView.IsBound() || !args.value.IsBound() ||
        !args.setValue.IsBound() || !args.display.IsBound() || !args.setDisplay.IsBound() ||
        !args.hasValue.IsBound() || !args.hasDirections.IsBound() || !args.exportPlants.IsBound() ||
        !args.canExport.IsBound()) {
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

    const auto isOpen = [kept]() noexcept { return HasOpenGraph(*kept); };
    ui::CommandList& commands = *list.Value();
    Result<void> mapped = commands.Map(PlantGraphEditorRegenerateCommand,
                                       {.execute = Delegate<void()>::CreateLambda(
                                            [kept]() noexcept { kept->regenerate.Execute(); }),
                                        .canExecute = Delegate<bool()>::CreateLambda(isOpen)});
    if (mapped) {
        mapped = commands.Map(
            PlantGraphEditorStopCommand,
            {.execute = Delegate<void()>::CreateLambda([kept]() noexcept { kept->stop.Execute(); }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [kept]() noexcept { return HasOpenGraph(*kept) && kept->canStop.Execute(); })});
    }

    if (mapped) {
        mapped = commands.Map(PlantGraphEditorExportCommand,
                              {.execute = Delegate<void()>::CreateLambda(
                                   [kept]() noexcept { kept->exportPlants.Execute(); }),
                               .canExecute = Delegate<bool()>::CreateLambda([kept]() noexcept {
                                   return HasOpenGraph(*kept) && kept->canExport.Execute();
                               })});
    }

    // 인스턴스 편집기에는 그래프가 없다.
    if (mapped && kept->canvas.Lock()) {
        mapped = MapGraphCommands(commands, kept);
    }

    if (mapped && kept->openGraph.IsBound()) {
        mapped = commands.Map(PlantGraphEditorOpenGraphCommand,
                              {.execute = Delegate<void()>::CreateLambda(
                                   [kept]() noexcept { kept->openGraph.Execute(); }),
                               .canExecute = Delegate<bool()>::CreateLambda([kept]() noexcept {
                                   return HasOpenGraph(*kept) && kept->canOpenGraph.Execute();
                               })});
    }

    for (const PlantPartRow& row : PlantPartRows) {
        if (mapped) {
            mapped = commands.Map(row.command, PartAction(kept, row.part));
        }
    }

    for (const PlantViewRow& row : PlantViewRows) {
        if (mapped) {
            mapped = commands.Map(row.command, ViewAction(kept, row.view));
        }
    }

    for (const PlantValueRow& row : PlantValueRows) {
        if (mapped) {
            mapped = commands.Map(row.command, ValueAction(kept, row.value));
        }
    }

    for (const PlantDisplayRow& row : PlantDisplayRows) {
        if (mapped) {
            mapped = commands.Map(row.command, DisplayAction(kept, row.flag));
        }
    }

    for (const PlantDirectionRow& row : PlantDirectionRows) {
        if (mapped) {
            mapped = commands.Map(row.command, DirectionAction(kept, row.direction));
        }
    }

    if (mapped) {
        mapped = commands.Map(PlantGraphEditorAutomaticRangeCommand, AutomaticRangeAction(kept));
    }

    return mapped ? Made::Success(Move(list.Value())) : Made::Failure(mapped.Error());
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
