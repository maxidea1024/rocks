#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphWindow.h"

#include "../Graph/PlantGraphAsset.h"
#include "../Parameters/PlantParameterNodeLayout.h"
#include "../Parameters/PlantParametersLayout.h"
#include "../PlantGraphEditorLog.h"
#include "../Table/PlantTableView.h"
#include "PlantGraphCommands.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphFindResults.h>
#include <GraphView/GraphPalette.h>
#include <GraphView/GraphSessionModel.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::plant {

namespace {

// 미리보기를 넓게 둔다.
constexpr float PreviewColumnShare = 0.45f;
constexpr float DetailsRowShare = 0.4f;
constexpr float ParametersRowShare = 0.35f;
constexpr float PaletteColumnShare = 0.25f;

constexpr TextLiteral PreviewTabText = Loc("PlantGraphEditor.Tab.Preview", "Preview");
constexpr TextLiteral GraphTabText = Loc("PlantGraphEditor.Tab.Graph", "Graph");
constexpr TextLiteral DetailsTabText = Loc("PlantGraphEditor.Tab.Details", "Details");
constexpr TextLiteral PaletteTabText = Loc("PlantGraphEditor.Tab.Palette", "Palette");
constexpr TextLiteral FindResultsTabText = Loc("PlantGraphEditor.Tab.FindResults", "Find Results");
constexpr TextLiteral MessagesTabText = Loc("PlantGraphEditor.Tab.Messages", "Messages");
constexpr TextLiteral ParametersTabText = Loc("PlantGraphEditor.Tab.Parameters", "Parameters");
constexpr TextLiteral DataTableTabText = Loc("PlantGraphEditor.Tab.DataTable", "Data Table");
constexpr ui::VectorImageKey DataTableIcon =
    ui::VectorImageKey::FromPath("PlantGraphEditor/DataTable");
constexpr ui::VectorImageKey ParametersIcon =
    ui::VectorImageKey::FromPath("PlantGraphEditor/Parameter");
constexpr TextLiteral NoMessagesText =
    Loc("PlantGraphEditor.Messages.None", "The plant was computed without problems.");
constexpr TextLiteral ExportNodeText =
    Loc("PlantGraphEditor.Menu.ExportNode", "Export This Node...");
constexpr TextLiteral ExportNodeToolTip =
    Loc("PlantGraphEditor.Menu.ExportNodeToolTip",
        "Writes only the mesh of this node to an asset, after showing what would change.");

bool HasEditorParts(const PlantGraphWindowArgs& args) noexcept {
    const editor::AssetEditorArgs& editor = *args.editor;
    return editor.bindings != nullptr && editor.details.document != nullptr &&
           editor.details.commands != nullptr && !editor.details.object.IsNull() &&
           editor.details.shaper && editor.details.assets != nullptr;
}

// 노드에 화면에 보일 결과가 있는지다. 접은 노드와 재경유는 계획이 가리킨 곳을 찾는다.
bool IsViewable(const PlantGraphCatalog& catalog, const nodegraph::GraphNode& node) noexcept {
    const PlantNodeType* const type = catalog.Find(node.type);
    return type == nullptr || !IsPlantSettingsPin(type->output);
}

// 결과를 다른 노드로 보내는지다.
bool IsConnectedOut(const nodegraph::Graph& graph, Guid node) noexcept {
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.fromNode == node) {
            return true;
        }
    }

    return false;
}

// 처음 볼 노드다: 주 그래프의 첫 Export 노드, 없으면 결과를 아무 데도 보내지 않는 첫 노드다.
Guid FirstViewed(const PlantGraphCatalog& catalog,
                 const nodegraph::GraphDocument& document) noexcept {
    const Name exportType = catalog.TypeName(PlantExportNodeType);
    Guid found{};
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id != document.mainGraph) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == exportType) {
                return node.id;
            }

            if (found == Guid{} && catalog.Find(node.type) != nullptr &&
                IsViewable(catalog, node) && !IsConnectedOut(graph, node.id)) {
                found = node.id;
            }
        }
    }

    return found;
}

bool HasNode(const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return true;
            }
        }
    }

    return false;
}

const PlantNodeType* TypeOfNode(const PlantGraphCatalog& catalog,
                                const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return catalog.Find(node.type);
            }
        }
    }

    return nullptr;
}

Result<void> AddDiagnostic(Allocator& allocator, const PlantGraphProblem& problem, AssetId asset,
                           nodegraph::GraphDiagnosticList& out) noexcept {
    StringBuilder text(allocator);
    if (auto written = text.TryAppend(PlantGraphProblemMessage(problem.kind)); !written) {
        return written;
    }

    const StringView counted = PlantGraphProblemCounts(problem.kind);
    if (!counted.IsEmpty() && problem.count != 0) {
        if (auto written = text.TryAppendFormat(" ({} {})", counted, problem.count); !written) {
            return written;
        }
    }

    if (problem.error != ErrorCode::None) {
        if (auto written = text.TryAppendFormat(" ({})", ErrorCodeName(problem.error)); !written) {
            return written;
        }
    }

    return out.Add(problem.IsWarning() ? nodegraph::GraphDiagnosticSeverity::Warning
                                       : nodegraph::GraphDiagnosticSeverity::Error,
                   static_cast<uint32>(problem.kind), asset.value, problem.graph, problem.node,
                   Name(), text.View());
}

struct PlantTab {
    StringView id;
    TextLiteral title;
    ui::VectorImageKey icon;
    SharedPtr<ui::Element> content;
    ModuleLease lease{};
};

Result<void> AddPlantTab(Allocator& allocator, ui::DockManager& area,
                         const SharedPtr<ui::TextShaper>& shaper, const PlantTab& tab) noexcept {
    auto spawner = ui::MakeDockTabSpawner(allocator, shaper, tab.title, tab.content, tab.lease);
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    if (auto added = area.RegisterSpawner(tab.id, Text(tab.title), {}, ui::DockRole::Panel, true,
                                          true, Move(spawner.Value()));
        !added) {
        return added;
    }

    return area.SetTabIcon(tab.id, tab.icon);
}

} // namespace

PlantGraphWindow::PlantGraphWindow(Allocator& allocator) noexcept
    : allocator_(allocator), paletteEntries_(allocator), nodeDetails_(allocator),
      preview_(allocator), exporting_(allocator) {
}

PlantGraphWindow::~PlantGraphWindow() noexcept {
    Release();
}

Result<void> PlantGraphWindow::Build(const PlantGraphWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr || !args.commandSet ||
        args.nodes == nullptr || !args.visuals) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 없으면 되돌리기·삭제 같은 기본 조작이 빠지므로 열지 않는다.
    if (args.editor->graphs == nullptr || args.editor->graphCommands == nullptr ||
        args.generic == nullptr || args.graphEditor == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!HasEditorParts(args)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    nodes_ = args.nodes;
    assets_ = args.editor->details.assets;
    document_ = args.editor->details.document;
    using Step = Result<void> (PlantGraphWindow::*)(const PlantGraphWindowArgs&) noexcept;
    constexpr Step Steps[] = {&PlantGraphWindow::BuildGraph,    &PlantGraphWindow::BuildPalette,
                              &PlantGraphWindow::BuildLists,    &PlantGraphWindow::BuildDetails,
                              &PlantGraphWindow::BuildDocks,    &PlantGraphWindow::FollowSelection,
                              &PlantGraphWindow::BuildCommands, &PlantGraphWindow::BuildSession};
    for (const Step step : Steps) {
        if (auto built = (this->*step)(args); !built) {
            Release();
            return built;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantGraphWindow::BuildGraph(const PlantGraphWindowArgs& args) noexcept {
    const editor::AssetEditorArgs& editor = *args.editor;
    EditorPackageSet& packages = assets_->Packages();
    NamePool* names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const editor::DocumentId document = document_->Id();
    auto session = editor.graphs->Open(document, editor.details.object,
                                       BindPlantGraph(args.nodes->MutableRegistry()));
    if (!session) {
        return Result<void>::Failure(session.Error());
    }

    auto model = editor::GraphSessionModel::TryMake(allocator_, *editor.graphs, *session.Value(),
                                                    *editor.graphCommands, *editor.details.commands,
                                                    document);
    if (!model) {
        return Result<void>::Failure(model.Error());
    }

    auto text = SharedPtr<nodegraph::GraphTextContext>::TryMake(
        allocator_, allocator_, *names, packages.Registry(), packages.Access());
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    auto canvas =
        SharedPtr<editor::GraphCanvas>::TryMake(allocator_, allocator_, editor.details.shaper);
    if (!canvas) {
        return Result<void>::Failure(canvas.Error());
    }

    // 여기부터 실패하면 Release가 캔버스에서 모델을 뗀다.
    asset_ = session.Value()->GetAssetId();
    graph_ = editor.details.object;
    model_ = Move(model.Value());
    clipboardText_ = Move(text.Value());
    canvas_ = Move(canvas.Value());
    canvas_->SetVisuals(args.visuals);
    canvas_->SetClipboard({.text = clipboardText_.Get(), .sourceAsset = asset_.value});
    if (auto set = canvas_->SetModel(model_); !set) {
        return set;
    }

    if (auto set = canvas_->SetCommands(args.generic, args.graphEditor, editor.bindings); !set) {
        return set;
    }

    if (auto added = model_->AddListener(*this); !added) {
        return added;
    }

    isListening_ = true;
    return Result<void>::Success();
}

Result<void> PlantGraphWindow::BuildPalette(const PlantGraphWindowArgs& args) noexcept {
    auto palette = SharedPtr<editor::GraphPalette>::TryMake(allocator_, allocator_,
                                                            args.editor->details.shaper);
    if (!palette) {
        return Result<void>::Failure(palette.Error());
    }

    if (auto ready = palette.Value()->Initialize(); !ready) {
        return ready;
    }

    if (auto listed = nodegraph::CollectNodeTypeActions(
            nodes_->Registry(), nodes_->Catalog().Domain(), allocator_, paletteEntries_);
        !listed) {
        return listed;
    }

    if (auto shown = palette.Value()->SetEntries(paletteEntries_.View()); !shown) {
        return shown;
    }

    palette_ = Move(palette.Value());
    return Result<void>::Success();
}

Result<void> PlantGraphWindow::BuildLists(const PlantGraphWindowArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    auto find = SharedPtr<editor::GraphFindResults>::TryMake(allocator_, allocator_, shaper);
    if (!find) {
        return Result<void>::Failure(find.Error());
    }

    if (auto ready = find.Value()->Initialize(); !ready) {
        return ready;
    }

    find_ = Move(find.Value());
    if (auto connected = find_->Connect(canvas_); !connected) {
        return connected;
    }

    auto messages = UniquePtr<PlantGraphMessages>::TryMake(allocator_, allocator_,
                                                           WeakPtr<editor::GraphCanvas>(canvas_));
    auto view = SharedPtr<editor::MessageLogListView>::TryMake(allocator_, allocator_);
    if (!messages || !view) {
        return Result<void>::Failure(!messages ? messages.Error() : view.Error());
    }

    if (auto ready = view.Value()->Initialize(
            {.shaper = shaper,
             .platform = {.writeClipboardText = &platform::WriteClipboardText},
             .hasFilter = false,
             .emptyText = Text(NoMessagesText)});
        !ready) {
        return ready;
    }

    messages_ = Move(messages.Value());
    messagesView_ = Move(view.Value());
    messagesView_->SetSource(messages_.Get());
    auto table = SharedPtr<PlantTableView>::TryMake(allocator_, allocator_, shaper);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    table_ = Move(table.Value());
    return table_->Initialize(
        {.onMarked = Delegate<void(Span<const PlantTableMark>)>::CreateLambda(
             [this](Span<const PlantTableMark> marks) noexcept { preview_.SetMarks(marks); }),
         .writeClipboardText = Delegate<Result<void>(StringView)>::CreateLambda(
             [](StringView text) noexcept { return platform::WriteClipboardText(text); })});
}

Result<void> PlantGraphWindow::BuildDetails(const PlantGraphWindowArgs& args) noexcept {
    using Customize = Delegate<Result<void>(editor::InspectorLayoutBuilder&)>;
    parameters_.Connect({.packages = &assets_->Packages(),
                         .commands = args.editor->details.commands,
                         .document = document_,
                         .graph = graph_});
    auto node = SharedPtr<PlantParameterNodeLayout>::TryMake(allocator_, allocator_);
    auto list = SharedPtr<PlantParametersLayout>::TryMake(allocator_, allocator_);
    if (!node || !list) {
        return Result<void>::Failure(!node ? node.Error() : list.Error());
    }

    nodeLayout_ = Move(node.Value());
    parametersLayout_ = Move(list.Value());
    nodeLayout_->Start({.packages = &assets_->Packages(),
                        .nodes = nodes_,
                        .editing = &parameters_,
                        .shown = Delegate<const editor::GraphNodeEditing*()>::CreateLambda(
                            [this]() noexcept { return nodeDetails_.Nodes(); }),
                        .model = model_});
    parametersLayout_->Start({.assets = assets_,
                              .nodes = nodes_,
                              .editing = &parameters_,
                              .model = model_,
                              .canvas = WeakPtr<editor::GraphCanvas>(canvas_)});
    detailsLayouts_[0] = {
        .type = TypeIdOf<editor::GraphNodeObject>(),
        .customize = Customize::CreateLambda(
            [layout = nodeLayout_](editor::InspectorLayoutBuilder& builder) noexcept {
                return layout->Customize(builder);
            })};
    // 밖으로 낸 값은 Parameters 탭이 보인다.
    detailsLayouts_[1] = {
        .type = TypeIdOf<PlantGraph>(),
        .customize = Customize::CreateLambda([](editor::InspectorLayoutBuilder& builder) noexcept {
            return builder.HideField("parameters");
        })};
    parametersLayouts_[0] = {
        .type = TypeIdOf<PlantGraph>(),
        .customize = Customize::CreateLambda(
            [layout = parametersLayout_](editor::InspectorLayoutBuilder& builder) noexcept {
                return layout->Customize(builder);
            })};
    editor::AssetDetailsArgs wanted = args.editor->details;
    wanted.instanceLayouts = detailsLayouts_;
    auto details = args.extensions->MakeAssetDetails(wanted);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    wanted.instanceLayouts = parametersLayouts_;
    auto parameters = args.extensions->MakeAssetDetails(wanted);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    parametersContent_ = Move(parameters.Value());
    canvas_->SetOnConfirmDelete(editor::GraphCanvas::ConfirmDeleteHandler::CreateLambda(
        [this](Span<const Guid>, Delegate<void()>&& removeNodes) noexcept {
            return parameters_.RemoveNodes(removeNodes);
        }));
    return Result<void>::Success();
}

Result<void> PlantGraphWindow::BuildDocks(const PlantGraphWindowArgs& args) noexcept {
    shaper_ = args.editor->details.shaper;
    if (auto built = preview_.Build(*args.editor, args.viewports); !built) {
        return built;
    }

    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    namespace icons = editor::panel_icons;
    const PlantTab tabs[] = {
        {PlantGraphEditorPreviewTab, PreviewTabText, icons::Viewport,
         SharedPtr<ui::Element>(preview_.Viewport())},
        {PlantGraphEditorGraphTab, GraphTabText, icons::Graph, SharedPtr<ui::Element>(canvas_)},
        {PlantGraphEditorDetailsTab, DetailsTabText, icons::Details, details_.element,
         details_.lease},
        {PlantGraphEditorParametersTab, ParametersTabText, ParametersIcon,
         parametersContent_.element, parametersContent_.lease},
        {PlantGraphEditorPaletteTab, PaletteTabText, icons::Palette,
         SharedPtr<ui::Element>(palette_)},
        {PlantGraphEditorFindResultsTab, FindResultsTabText, icons::FindResults,
         SharedPtr<ui::Element>(find_)},
        {PlantGraphEditorMessagesTab, MessagesTabText, icons::MessageLog,
         SharedPtr<ui::Element>(messagesView_)},
        {PlantGraphEditorDataTableTab, DataTableTabText, DataTableIcon,
         SharedPtr<ui::Element>(table_)}};
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper);
    Result<void> ready = Result<void>::Success();
    for (const PlantTab& tab : tabs) {
        if (ready) {
            ready = AddPlantTab(allocator_, area, shaper, tab);
        }
    }

    if (ready) {
        ready = area.OpenTab(PlantGraphEditorGraphTab);
    }

    if (ready) {
        ready = area.DockAtEdge(PlantGraphEditorPreviewTab, ui::DockSide::Left, PreviewColumnShare);
    }

    if (ready) {
        ready = area.Dock(PlantGraphEditorDetailsTab, PlantGraphEditorGraphTab,
                          ui::DockSide::Bottom, DetailsRowShare);
    }

    if (ready) {
        ready = area.Dock(PlantGraphEditorParametersTab, PlantGraphEditorPreviewTab,
                          ui::DockSide::Bottom, ParametersRowShare);
    }

    if (ready) {
        ready = area.SetClosedPlace(PlantGraphEditorPaletteTab, PlantGraphEditorGraphTab,
                                    ui::DockSide::Right, PaletteColumnShare);
    }

    constexpr StringView BesideDetails[] = {
        PlantGraphEditorFindResultsTab, PlantGraphEditorMessagesTab, PlantGraphEditorDataTableTab};
    for (const StringView tab : BesideDetails) {
        if (ready) {
            ready = area.SetClosedPlace(tab, PlantGraphEditorDetailsTab, ui::DockSide::Center);
        }
    }

    constexpr StringView Single[] = {PlantGraphEditorGraphTab, PlantGraphEditorPreviewTab};
    for (const StringView tab : Single) {
        if (ready) {
            ready = area.SetHideTabWell(tab, true);
        }
    }

    if (ready) {
        ready = BuildPreviewScene(args, area);
    }

    if (ready) {
        docks_ = Move(docks.Value());
        if (previewScene_) {
            editor::ConnectPreviewSceneTab(*preview_.Viewport(), docks_,
                                           PlantGraphEditorPreviewSceneTab);
        }
    }

    return ready;
}

Result<void> PlantGraphWindow::BuildPreviewScene(const PlantGraphWindowArgs& args,
                                                 ui::DockManager& area) noexcept {
    if (args.viewports == nullptr) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<editor::PreviewSceneTab>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const PlantPreview* const preview = &preview_;
    if (auto started =
            made.Value()->Start({.viewports = args.viewports,
                                 .settings = args.editor->preview.settings,
                                 .commands = args.editor->preview.commands,
                                 .shaper = args.editor->details.shaper,
                                 .scene = Delegate<editor::EditorPreviewScene*()>::CreateLambda(
                                     [preview]() noexcept { return preview->Scene(); })});
        !started) {
        return started;
    }

    previewScene_ = Move(made.Value());
    if (auto added = editor::RegisterPreviewSceneTab(
            allocator_, area, PlantGraphEditorPreviewSceneTab, previewScene_);
        !added) {
        return added;
    }

    return area.SetClosedPlace(PlantGraphEditorPreviewSceneTab, PlantGraphEditorDetailsTab,
                               ui::DockSide::Center);
}

Result<void> PlantGraphWindow::FollowSelection(const PlantGraphWindowArgs& args) noexcept {
    canvas_->SetOnSelectionChanged(
        editor::GraphCanvas::SelectionChangedHandler::CreateLambda([this]() noexcept {
            isSelectionChanged_ = true;
            nodeDetails_.OnSelectionChanged();
        }));
    if (!details_.retarget.IsBound()) {
        // 대상을 바꾸지 못하는 세부 내용이면 늘 에셋을 보인다.
        Log::Warning(LogPlantGraphEditor,
                     "The asset details cannot change their target; the plant graph editor shows "
                     "no node settings");
        return Result<void>::Success();
    }

    editor::GraphDetailsArgs wiring;
    wiring.graphs = args.editor->graphs;
    wiring.commands = args.editor->graphCommands;
    wiring.document = document_->Id();
    wiring.object = args.editor->details.object;
    wiring.canvas = canvas_;
    wiring.docks = docks_;
    wiring.tab = PlantGraphEditorDetailsTab;
    wiring.content = &details_;
    wiring.window = args.editor->window;
    return nodeDetails_.Start(Move(wiring));
}

Result<void> PlantGraphWindow::BuildCommands(const PlantGraphWindowArgs& args) noexcept {
    auto commands = MakePlantGraphCommandList(
        allocator_,
        {.set = args.commandSet,
         .bindings = args.editor->bindings,
         .canvas = WeakPtr<editor::GraphCanvas>(canvas_),
         .docks = WeakPtr<ui::DockManager>(docks_),
         .find = WeakPtr<editor::GraphFindResults>(find_),
         .exportType = nodes_->Catalog().TypeName(PlantExportNodeType),
         .regenerate = Delegate<void()>::CreateLambda([this]() noexcept { Regenerate(); }),
         .stop = Delegate<void()>::CreateLambda([this]() noexcept { session_->Interrupt(); }),
         .canStop = Delegate<bool()>::CreateLambda(
             [this]() noexcept { return session_ && session_->NeedsUpdate(); }),
         .toggleLock = Delegate<void()>::CreateLambda([this]() noexcept { SetLocked(!isLocked_); }),
         .isLocked = Delegate<bool()>::CreateLambda([this]() noexcept { return isLocked_; }),
         .view = Delegate<PlantPreviewView()>::CreateLambda(
             [this]() noexcept { return preview_.View(); }),
         .setView = Delegate<void(PlantPreviewView)>::CreateLambda(
             [this](PlantPreviewView view) noexcept { preview_.SetView(view); }),
         .value = Delegate<PlantPreviewValue()>::CreateLambda(
             [this]() noexcept { return preview_.Value(); }),
         .setValue = Delegate<void(PlantPreviewValue)>::CreateLambda(
             [this](PlantPreviewValue value) noexcept { preview_.SetValue(value); }),
         .display = Delegate<PlantValueDisplay()>::CreateLambda(
             [this]() noexcept { return preview_.Display(); }),
         .setDisplay = Delegate<void(const PlantValueDisplay&)>::CreateLambda(
             [this](const PlantValueDisplay& display) noexcept { preview_.SetDisplay(display); }),
         .hasValue =
             Delegate<bool()>::CreateLambda([this]() noexcept { return preview_.HasValue(); }),
         .hasDirections =
             Delegate<bool()>::CreateLambda([this]() noexcept { return preview_.HasDirections(); }),
         .exportPlants = Delegate<void()>::CreateLambda([this]() noexcept { exporting_.Open({}); }),
         .canExport =
             Delegate<bool()>::CreateLambda([this]() noexcept { return exporting_.CanOpen(); })});
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    canvas_->SetOnExtendContextMenu(editor::GraphCanvas::ExtendContextMenuHandler::CreateLambda(
        [this](const editor::GraphContextMenuContext& context, ui::MenuBuilder& menu) noexcept {
            ExtendNodeMenu(context, menu);
        }));
    return Result<void>::Success();
}

Result<void> PlantGraphWindow::BuildSession(const PlantGraphWindowArgs& args) noexcept {
    EditorPackageSet& packages = assets_->Packages();
    auto meshes =
        UniquePtr<PlantPackageMeshes>::TryMake(allocator_, allocator_, packages, args.scheduler);
    auto surfaces = UniquePtr<PlantPackageSurfaces>::TryMake(allocator_, allocator_, packages);
    auto session = UniquePtr<PlantGraphSession>::TryMake(allocator_, allocator_, args.scheduler);
    if (!meshes || !surfaces || !session) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    {
        auto read = model_->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        viewed_ = FirstViewed(nodes_->Catalog(), read.Value().Document());
    }

    meshes_ = Move(meshes.Value());
    surfaces_ = Move(surfaces.Value());
    session_ = Move(session.Value());
    assetRevision_ = assets_->Revision();
    if (viewed_ != Guid{}) {
        const Guid nodes[] = {viewed_};
        canvas_->SetSelection(nodes);
        // 아직 화면에 붙지 않아 다음 프레임을 예약할 수 없다.
        nodeDetails_.Flush();
    }

    if (auto started = session_->Start(PlantGraphSession::MakePlan::CreateLambda(
            [this](PlantGraphPlan& plan, Array<PlantGraphProblem>& problems) noexcept {
                return MakePlan(plan, problems);
            }));
        !started) {
        return started;
    }

    exporting_.Connect({.canvas = canvas_,
                        .shaper = args.editor->details.shaper,
                        .assets = assets_,
                        .session = session_.Get(),
                        .scheduler = args.scheduler,
                        .notifications = args.notifications,
                        .graph = asset_});
    return Result<void>::Success();
}

Result<void> PlantGraphWindow::MakePlan(PlantGraphPlan& plan,
                                        Array<PlantGraphProblem>& problems) noexcept {
    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphDocument& document = read.Value().Document();
    if (viewed_ == Guid{} || !HasNode(document, viewed_)) {
        viewed_ = FirstViewed(nodes_->Catalog(), document);
        // 잠근 노드가 없어졌다.
        isLocked_ = false;
        preview_.SetLocked({});
    }

    if (viewed_ == Guid{}) {
        return Result<void>::Success();
    }

    EditorPackageSet& packages = assets_->Packages();
    PlantResolvedDocument resolved(allocator_);
    if (auto made = Resolve(document, resolved, problems); !made) {
        return made;
    }

    const Guid targets[] = {viewed_};
    return plan.Build(*nodes_, packages.Registry(), packages.Access(), resolved.Document(), targets,
                      problems, meshes_.Get(), surfaces_.Get());
}

Result<void> PlantGraphWindow::Resolve(const nodegraph::GraphDocument& document,
                                       PlantResolvedDocument& out,
                                       Array<PlantGraphProblem>& problems) noexcept {
    EditorPackageSet& packages = assets_->Packages();
    auto borrowed = packages.Registry().Resolve<PlantGraph>(packages.Access(), graph_);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto graph = borrowed.Value().Get();
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    return out.Build(*nodes_, packages.Registry(), packages.Access(), document,
                     graph.Value()->parameters.View(), {}, problems);
}

void PlantGraphWindow::OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool) noexcept {
    if (session_ && batch.semanticTouched) {
        // 앞의 내보내기의 문제는 고친 그래프의 것이 아니다.
        exporting_.ClearNotes();
        session_->Invalidate(batch.interactive ? PlantGraphSession::Change::Dragging
                                               : PlantGraphSession::Change::Settled);
    }
}

void PlantGraphWindow::ViewSelection() noexcept {
    if (!isSelectionChanged_) {
        return;
    }

    if (isLocked_ || canvas_->Selection().Count() != 1) {
        isSelectionChanged_ = false;
        return;
    }

    auto read = model_->Read();
    if (!read) {
        return;
    }

    isSelectionChanged_ = false;
    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(canvas_->Graph());
    const Guid selected = *canvas_->Selection().begin();
    const nodegraph::GraphNode* const node =
        graph != nullptr ? view.FindNode(*graph, selected) : nullptr;
    if (node != nullptr && selected != viewed_ && IsViewable(nodes_->Catalog(), *node)) {
        viewed_ = selected;
        session_->Invalidate(PlantGraphSession::Change::Settled);
    }
}

void PlantGraphWindow::FollowAssets() noexcept {
    bool isStale = meshes_->DropChanged();
    isStale = surfaces_->DropChanged() || isStale;
    if (assetRevision_ != assets_->Revision()) {
        assetRevision_ = assets_->Revision();
        // 없던 에셋이 생겼을 수 있다.
        for (const PlantGraphProblem& problem : session_->Problems()) {
            isStale = isStale || problem.kind == PlantGraphProblemKind::BadMesh ||
                      problem.kind == PlantGraphProblemKind::BadSurface;
        }
    }

    if (isStale) {
        session_->Invalidate(PlantGraphSession::Change::Settled);
    }
}

void PlantGraphWindow::FollowParameters() noexcept {
    const PlantParameterEditing::Seen seen = parameters_.Poll();
    const bool isDragging = document_->OpenDrags() != 0;
    if (seen != PlantParameterEditing::Seen::Nothing) {
        exporting_.ClearNotes();
        session_->Invalidate(isDragging ? PlantGraphSession::Change::Dragging
                                        : PlantGraphSession::Change::Settled);
        isParameterDragged_ = isDragging;
    } else if (isParameterDragged_ && !isDragging) {
        isParameterDragged_ = false;
        session_->Invalidate(PlantGraphSession::Change::Settled);
    }

    areRowsStale_ = areRowsStale_ || seen == PlantParameterEditing::Seen::Rows;
    // 끄는 칸을 다시 지으면 끌기가 끊긴다.
    if (areRowsStale_ && !isDragging) {
        areRowsStale_ = false;
        nodeLayout_->Refresh();
        parametersLayout_->Refresh();
    }
}

void PlantGraphWindow::Update() noexcept {
    if (released_ || !session_) {
        return;
    }

    ViewSelection();
    FollowAssets();
    FollowParameters();
    if (session_->Update()) {
        preview_.Show(*session_);
    }

    preview_.ShowState(*session_);
    ShowTable();
    exporting_.Update();
    ShowProblems();
    canvas_->SyncReadOnly();
}

bool PlantGraphWindow::NeedsFrames() const noexcept {
    return !released_ && session_ &&
           (session_->NeedsUpdate() || isSelectionChanged_ || areRowsStale_ ||
            isParameterDragged_ || parameters_.NeedsPoll() || preview_.NeedsFrames() ||
            exporting_.NeedsFrames());
}

void PlantGraphWindow::SetValueRange(const PlantValueRange& range) noexcept {
    PlantValueDisplay display = preview_.Display();
    display.range = range;
    preview_.SetDisplay(display);
}

bool PlantGraphWindow::ShowsTable() const noexcept {
    return docks_ && docks_->IsOpenInGroup(PlantGraphEditorDataTableTab) &&
           docks_->IsActiveInGroup(PlantGraphEditorDataTableTab);
}

void PlantGraphWindow::ShowTable() noexcept {
    const PlantComputeOutcome* const outcome = ShowsTable() ? session_->Shown() : nullptr;
    const uint64 job = outcome != nullptr ? outcome->job : 0;
    if (job == tabledJob_) {
        return;
    }

    tabledJob_ = job;
    if (outcome != nullptr) {
        table_->Show(outcome->value, job);
    } else {
        table_->Clear();
    }
}

void PlantGraphWindow::ShowProblems() noexcept {
    const bool isComputed = shownProblems_ != session_->ProblemRevision();
    if (!isComputed && shownNotes_ == exporting_.NotesRevision()) {
        return;
    }

    shownProblems_ = session_->ProblemRevision();
    shownNotes_ = exporting_.NotesRevision();
    nodegraph::GraphDiagnosticList diagnostics(allocator_);
    Result<void> shown = Result<void>::Success();
    for (const PlantGraphProblem& problem : session_->Problems()) {
        // 불러오는 중인 것은 미리보기가 알린다.
        if (shown && problem.kind != PlantGraphProblemKind::MeshLoading) {
            shown = AddDiagnostic(allocator_, problem, asset_, diagnostics);
        }
    }

    for (const nodegraph::GraphDiagnostic& note : exporting_.Notes()) {
        if (shown) {
            shown = diagnostics.Add(note.severity, note.code, note.asset, note.graph, note.node,
                                    note.pin, note.message.View());
        }
    }

    if (shown) {
        shown = canvas_->SetDiagnostics(diagnostics.items.View());
    }

    if (shown) {
        shown = messages_->Show(diagnostics.items.View());
    }

    messagesView_->Refresh();
    if (!shown) {
        Log::Warning(LogPlantGraphEditor,
                     "The problems of the plant graph {Asset} could not be shown ({Error})", asset_,
                     ErrorCodeName(shown.Error()));
    }

    if (isComputed && session_->Error() != ErrorCode::None) {
        Log::Error(LogPlantGraphEditor, "The plant graph {Asset} could not be computed ({Error})",
                   asset_, ErrorCodeName(session_->Error()));
    }
}

void PlantGraphWindow::ExtendNodeMenu(const editor::GraphContextMenuContext& context,
                                      ui::MenuBuilder& menu) noexcept {
    if (context.kind != editor::GraphContextMenuKind::Node ||
        context.section != editor::GraphContextMenuSections::NodeActionsStart) {
        return;
    }

    auto read = model_->Read();
    if (!read) {
        return;
    }

    const PlantNodeType* const type =
        TypeOfNode(nodes_->Catalog(), read.Value().Document(), context.node);
    if (type == nullptr ||
        type != nodes_->Catalog().Find(nodes_->Catalog().TypeName(PlantExportNodeType))) {
        return;
    }

    menu.AddEntry(Text(ExportNodeText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this, node = context.node]() noexcept { exporting_.Open(node); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return exporting_.CanOpen(); }),
                   .toolTip = Text(ExportNodeToolTip)});
}

void PlantGraphWindow::Regenerate() noexcept {
    meshes_->Clear();
    surfaces_->Clear();
    session_->Regenerate();
}

void PlantGraphWindow::SetLocked(bool isLocked) noexcept {
    Text name;
    if (isLocked) {
        auto read = model_->Read();
        if (!read) {
            return;
        }

        const PlantNodeType* const type =
            TypeOfNode(nodes_->Catalog(), read.Value().Document(), viewed_);
        if (type == nullptr) {
            return;
        }

        name = Text::FromValue(type->displayName);
    }

    isLocked_ = isLocked;
    preview_.SetLocked(Move(name));
    // 풀면 지금 고른 노드를 본다.
    isSelectionChanged_ = true;
}

SharedPtr<ui::CommandList> PlantGraphWindow::ElementCommands() const noexcept {
    return canvas_ ? canvas_->GraphEditorCommandList() : SharedPtr<ui::CommandList>();
}

bool PlantGraphWindow::SelfCheck(const editor::PanelSelfCheckContext&) noexcept {
    if (released_ || !commands_) {
        Log::Error(LogPlantGraphEditor, "The plant graph editor has no content to check");
        return false;
    }

    const bool ran = commands_->Execute(PlantGraphEditorLineWiresCommand) &&
                     commands_->IsChecked(PlantGraphEditorLineWiresCommand) &&
                     commands_->Execute(PlantGraphEditorCurveWiresCommand) &&
                     commands_->IsChecked(PlantGraphEditorCurveWiresCommand) &&
                     commands_->Execute(PlantGraphEditorHomeCommand);
    if (!ran) {
        Log::Error(LogPlantGraphEditor, "A plant graph editor command did not run");
        return false;
    }

    if (viewed_ == Guid{} || session_->State() == PlantSessionState::Failed) {
        Log::Error(LogPlantGraphEditor, "The plant graph editor shows no plant");
        return false;
    }

    return true;
}

void PlantGraphWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    // 세부 내용이 열린 끌기를 닫으며 문서에 쓸 수 있어 다른 것보다 먼저 놓는다.
    if (canvas_) {
        canvas_->SetOnSelectionChanged({});
    }

    nodeDetails_.Stop();
    if (details_.release.IsBound()) {
        const Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    details_.retarget = {};
    if (parametersContent_.release.IsBound()) {
        const Delegate<void()> release = Move(parametersContent_.release);
        release.Execute();
    }

    parametersContent_.retarget = {};
    if (nodeLayout_) {
        nodeLayout_->Stop();
    }

    if (parametersLayout_) {
        parametersLayout_->Stop();
    }

    if (isListening_) {
        model_->RemoveListener(*this);
        isListening_ = false;
    }

    // 세션은 빌려준 계산이 끝나기를 기다린다.
    exporting_.Interrupt();
    if (session_) {
        session_->Stop();
    }

    exporting_.Release();
    if (table_) {
        table_->Release();
    }

    if (previewScene_) {
        previewScene_->Release();
    }

    preview_.Release();
    if (find_) {
        (void)find_->Connect({});
    }

    if (messagesView_) {
        messagesView_->SetSource(nullptr);
    }

    // 캔버스는 독 영역의 탭 생성기가 쥐어 이 객체보다 오래 산다. 문맥과 모델에서 먼저 뗀다.
    if (canvas_) {
        canvas_->SetOnExtendContextMenu({});
        canvas_->SetOnConfirmDelete({});
        canvas_->SetClipboard({});
        (void)canvas_->SetModel({});
    }

    if (palette_) {
        (void)palette_->SetEntries({});
    }

    parameters_.Release();
    clipboardText_.Reset();
    model_.Reset();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
