#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphEditorWindow.h"

#include "EditorTextureGraphLog.h"
#include "TextureGraphAsset.h"
#include "TextureGraphEditorCommands.h"
#include "TextureGraphExportDialog.h"
#include "TextureGraphGpuCheck.h"
#include "TextureGraphPreviews.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorMaterial/EditorMaterialModuleApi.h>
#include <EditorMaterial/MaterialBakery.h>
#include <EditorTextureGraph/TextureGraphEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphPalette.h>
#include <GraphView/GraphSessionModel.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraphTools/GraphActions.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <TextureGraphGpu/TextureGraphGpuQueue.h>
#include <TextureGraphTools/TextureGraphCall.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 양옆 기둥과 가운데 그래프의 폭 비율이다(UE FTG_Editor::InitEditor의 SizeCoefficient).
constexpr float SideColumnSize = 0.25f;
constexpr float GraphColumnSize = 1.0f;
// 왼쪽 기둥을 먼저 붙이고 그 전체의 옆에 오른쪽 기둥을 붙인다. 그래서 왼쪽은 그래프와 둘이 나눈
// 비율, 오른쪽은 셋이 나눈 비율이다.
constexpr float LeftColumnShare = SideColumnSize / (SideColumnSize + GraphColumnSize);
constexpr float RightColumnShare = SideColumnSize / (2.0f * SideColumnSize + GraphColumnSize);
// 오른쪽 기둥에서 3D Preview가 차지하는 높이 비율이다.
constexpr float SurfaceShare = 0.5f;

constexpr TextLiteral PreviewTabText = Loc("TextureGraph.Editor.Tab.Preview", "Node Preview");
constexpr TextLiteral SurfaceTabText = Loc("TextureGraph.Editor.Tab.Surface", "3D Preview");
constexpr TextLiteral HistogramTabText = Loc("TextureGraph.Editor.Tab.Histogram", "Node Histogram");
constexpr TextLiteral PaletteTabText = Loc("TextureGraph.Editor.Tab.Palette", "Palette");
constexpr TextLiteral GraphTabText = Loc("TextureGraph.Editor.Tab.Graph", "Graph");
constexpr TextLiteral ExportedText = Loc("TextureGraph.Editor.Exported", "Textures were exported");
constexpr TextLiteral ExportedCountsText =
    Loc("TextureGraph.Editor.ExportedCounts", "{Created} created, {Updated} updated");
constexpr TextLiteral ExportFailedText =
    Loc("TextureGraph.Editor.ExportFailed", "Textures could not be exported");
constexpr TextLiteral ExportWaitsText =
    Loc("TextureGraph.Editor.ExportWaits", "Preparing the materials of the graph");
constexpr TextLiteral ExportWaitsDetailText =
    Loc("TextureGraph.Editor.ExportWaitsDetail", "The textures are exported when they are ready.");
constexpr TextLiteral NoOutputText =
    Loc("TextureGraph.Editor.NoOutput", "The graph has no Output node.");
constexpr TextLiteral NameTakenText =
    Loc("TextureGraph.Editor.NameTaken",
        "An asset that this graph cannot replace already uses the name of an output.");

constexpr TextLiteral RefreshCallsTitle =
    Loc("TextureGraph.Editor.RefreshCalls", "Refresh Texture Graph Nodes");

ui::Platform TextureGraphClipboard() noexcept {
    return {.readClipboardText = &platform::ReadClipboardText,
            .writeClipboardText = &platform::WriteClipboardText};
}

bool HasEditorMaterials(const TextureGraphEditorWindowArgs& args) noexcept {
    return args.editor->bindings != nullptr && args.editor->details.document != nullptr &&
           args.editor->details.commands != nullptr && !args.editor->details.object.IsNull() &&
           args.editor->details.shaper && args.editor->details.assets != nullptr;
}

} // namespace

TextureGraphEditorWindow::TextureGraphEditorWindow(Allocator& allocator) noexcept
    : allocator_(allocator), paletteEntries_(allocator), skippedOutputs_(allocator) {
}

TextureGraphEditorWindow::~TextureGraphEditorWindow() noexcept {
    Release();
}

Result<void> TextureGraphEditorWindow::Build(const TextureGraphEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || !args.commandSet || args.nodes == nullptr || !args.visuals ||
        args.notifications == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 셸의 그래프 편집 기반이나 명령 셋이 없으면 되돌리기·삭제 같은 기본 조작이 빠지므로 열지
    // 않는다.
    if (args.editor->graphs == nullptr || args.editor->graphCommands == nullptr ||
        args.generic == nullptr || args.graphEditor == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!HasEditorMaterials(args)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    nodes_ = args.nodes;
    notifications_ = args.notifications;
    scheduler_ = args.scheduler;
    shaper_ = args.editor->details.shaper;
    document_ = args.editor->details.document;
    assetContext_ = {.assets = args.editor->details.assets,
                     .browsing = args.editor->details.browsing,
                     .kinds = args.editor->details.kinds};
    Result<void> built = BuildGraph(args);
    if (built) {
        built = BuildPreviews(args);
    }

    if (built) {
        built = canvas_->SetModel(model_);
    }

    if (built) {
        built = canvas_->SetCommands(args.generic, args.graphEditor, args.editor->bindings);
    }

    if (built) {
        built = BuildPalette(args);
    }

    if (built) {
        built = BuildDocks(args);
    }

    if (built) {
        built = BuildCommands(args);
    }

    if (!built) {
        Release();
    }

    return built;
}

Result<void>
TextureGraphEditorWindow::BuildGraph(const TextureGraphEditorWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    EditorPackageSet& packages = editor.details.assets->Packages();
    NamePool* names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const DocumentId document = editor.details.document->Id();
    auto session = editor.graphs->Open(document, editor.details.object,
                                       BindTextureGraph(args.nodes->MutableRegistry()));
    if (!session) {
        return Result<void>::Failure(session.Error());
    }

    auto model =
        GraphSessionModel::TryMake(allocator_, *editor.graphs, *session.Value(),
                                   *editor.graphCommands, *editor.details.commands, document);
    if (!model) {
        return Result<void>::Failure(model.Error());
    }

    auto text = SharedPtr<nodegraph::GraphTextContext>::TryMake(
        allocator_, allocator_, *names, packages.Registry(), packages.Access());
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator_, allocator_, editor.details.shaper);
    if (!canvas) {
        return Result<void>::Failure(canvas.Error());
    }

    // 여기부터 실패하면 Release가 캔버스에서 모델을 뗀다.
    asset_ = session.Value()->GetAssetId();
    model_ = Move(model.Value());
    clipboardText_ = Move(text.Value());
    canvas_ = Move(canvas.Value());
    canvas_->SetVisuals(args.visuals);
    canvas_->SetAssetFieldFactory(GraphAssetFieldFactory::CreateLambda(
        [this](GraphAssetFieldArgs&& field) noexcept { return MakeAssetField(Move(field)); }));
    canvas_->SetPinValueFollowUp(GraphPinValueFollowUp::CreateLambda(
        [this](const GraphPinValuePlace& place, const nodegraph::GraphNode& node,
               const nodegraph::GraphPinValue* value, nodegraph::GraphCommandList& out) noexcept {
            return FollowPinValue(place, node, value, out);
        }));
    canvas_->SetClipboard({.text = clipboardText_.Get(), .sourceAsset = asset_.value});
    return Result<void>::Success();
}

Result<void>
TextureGraphEditorWindow::BuildPreviews(const TextureGraphEditorWindowArgs& args) noexcept {
    if (ShellSceneRendering* scenes = args.editor->preview.scenes) {
        auto gpu = SharedPtr<texturegraph::TextureGraphGpuQueue>::TryMake(allocator_, allocator_,
                                                                          scenes->Lane());
        if (!gpu) {
            return Result<void>::Failure(gpu.Error());
        }

        gpu_ = Move(gpu.Value());
    }

    if (args.materials != nullptr) {
        auto bakery = args.materials->MakeBakery(*args.editor);
        if (bakery) {
            bakery_ = Move(bakery.Value());
        } else {
            // 머티리얼 노드가 없는 그래프는 그대로 쓸 수 있다.
            Log::Warning(LogEditorTextureGraph,
                         "The texture graph editor cannot draw materials ({Error})",
                         ErrorCodeName(bakery.Error()));
        }
    }

    const TextureGraphPreviewsArgs previewArgs{.nodes = nodes_,
                                               .model = model_,
                                               .canvas = WeakPtr<GraphCanvas>(canvas_),
                                               .packages = &assetContext_.assets->Packages(),
                                               .document = document_,
                                               .scheduler = scheduler_,
                                               .gpu = gpu_.Get(),
                                               .bakery = bakery_.Get(),
                                               .renderer = args.editor->preview.renderer,
                                               .shaper = args.editor->details.shaper};
    auto previews = SharedPtr<TextureGraphPreviews>::TryMake(allocator_, allocator_, previewArgs);
    if (!previews) {
        return Result<void>::Failure(previews.Error());
    }

    if (auto started = previews.Value()->Start(); !started) {
        return started;
    }

    previews_ = Move(previews.Value());
    canvas_->SetNodeBodySource(SharedPtr<GraphNodeBodySource>(previews_));
    canvas_->SetOnPreviewNode(GraphCanvas::PreviewNodeHandler::CreateLambda(
        [this](Guid node) noexcept { previews_->TogglePinned(node); }));
    canvas_->SetOnSelectionChanged(GraphCanvas::SelectionChangedHandler::CreateLambda(
        [this]() noexcept { previews_->OnSelectionChanged(); }));
    return Result<void>::Success();
}

Result<void>
TextureGraphEditorWindow::BuildPalette(const TextureGraphEditorWindowArgs& args) noexcept {
    auto palette =
        SharedPtr<GraphPalette>::TryMake(allocator_, allocator_, args.editor->details.shaper);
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

Result<void>
TextureGraphEditorWindow::BuildDocks(const TextureGraphEditorWindowArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    struct Row {
        StringView tab;
        TextLiteral text;
        SharedPtr<ui::Element> content;
        ui::VectorImageKey icon;
    };

    const Row rows[] = {
        {TextureGraphEditorPreviewTab, PreviewTabText, previews_->Panel(), panel_icons::Viewport},
        {TextureGraphEditorSurfaceTab, SurfaceTabText, previews_->SurfacePanel(),
         panel_icons::PreviewScene},
        {TextureGraphEditorHistogramTab, HistogramTabText, previews_->HistogramPanel(),
         panel_icons::Stats},
        {TextureGraphEditorPaletteTab, PaletteTabText, SharedPtr<ui::Element>(palette_),
         panel_icons::Palette},
        {TextureGraphEditorGraphTab, GraphTabText, SharedPtr<ui::Element>(canvas_),
         panel_icons::Graph}};
    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper);
    for (const Row& row : rows) {
        auto spawner = ui::MakeDockTabSpawner(allocator_, shaper, row.text, row.content);
        if (!spawner) {
            return Result<void>::Failure(spawner.Error());
        }

        if (auto added = area.RegisterSpawner(row.tab, Text(row.text), {}, ui::DockRole::Panel,
                                              true, true, Move(spawner.Value()));
            !added) {
            return added;
        }

        if (auto set = area.SetTabIcon(row.tab, row.icon); !set) {
            return set;
        }
    }

    if (auto opened = area.OpenTab(TextureGraphEditorGraphTab); !opened) {
        return opened;
    }

    // 왼쪽에 Palette, 오른쪽 위에 Node Preview와 Node Histogram, 오른쪽 아래에 3D Preview다(UE
    // FTG_Editor::InitEditor).
    if (auto docked =
            area.DockAtEdge(TextureGraphEditorPaletteTab, ui::DockSide::Left, LeftColumnShare);
        !docked) {
        return docked;
    }

    if (auto docked =
            area.DockAtEdge(TextureGraphEditorPreviewTab, ui::DockSide::Right, RightColumnShare);
        !docked) {
        return docked;
    }

    if (auto docked = area.Dock(TextureGraphEditorSurfaceTab, TextureGraphEditorPreviewTab,
                                ui::DockSide::Bottom, SurfaceShare);
        !docked) {
        return docked;
    }

    if (auto docked = area.Dock(TextureGraphEditorHistogramTab, TextureGraphEditorPreviewTab,
                                ui::DockSide::Center);
        !docked) {
        return docked;
    }

    // 나중에 붙인 탭이 앞에 온다. 처음에는 Node Preview를 보인다.
    if (auto shown = area.ActivateTab(TextureGraphEditorPreviewTab); !shown) {
        return shown;
    }

    for (const StringView alone : {TextureGraphEditorGraphTab, TextureGraphEditorPaletteTab}) {
        if (auto hidden = area.SetHideTabWell(alone, true); !hidden) {
            return hidden;
        }
    }

    docks_ = Move(docks.Value());
    previews_->Surface().SetIsTabShown(
        Delegate<bool()>::CreateLambda([weak = WeakPtr<ui::DockManager>(docks_)]() noexcept {
            const SharedPtr<ui::DockManager> docks = weak.Lock();
            return docks && docks->IsActiveInGroup(TextureGraphEditorSurfaceTab);
        }));
    return Result<void>::Success();
}

Result<void>
TextureGraphEditorWindow::BuildCommands(const TextureGraphEditorWindowArgs& args) noexcept {
    auto commands = MakeTextureGraphEditorCommandList(
        allocator_, {.set = args.commandSet,
                     .bindings = args.editor->bindings,
                     .canvas = WeakPtr<GraphCanvas>(canvas_),
                     .previews = WeakPtr<TextureGraphPreviews>(previews_),
                     .outputType = nodes_->Catalog().OutputType(),
                     .exportTextures = Delegate<void()>::CreateLambda(
                         [this]() noexcept { (void)OpenExportDialog(); })});
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

Result<GraphAssetField>
TextureGraphEditorWindow::MakeAssetField(GraphAssetFieldArgs&& args) noexcept {
    const InspectorRowUi ui{.shaper = args.shaper,
                            .platform = TextureGraphClipboard(),
                            .fontSize = args.fontSize,
                            .assets = assetContext_};
    auto box = InspectorAssetEntryBox::Make(*args.allocator, ui,
                                            {.allowedType = args.assetType,
                                             .current = Move(args.current),
                                             .onChanged = Move(args.onChanged),
                                             .enabled = Move(args.enabled)});
    if (!box) {
        return Result<GraphAssetField>::Failure(box.Error());
    }

    InspectorAssetEntryBox* shown = box.Value().Get();
    return Result<GraphAssetField>::Success({.element = SharedPtr<ui::Element>(box.Value()),
                                             .refresh = Delegate<Result<void>()>::CreateLambda(
                                                 [shown]() noexcept { return shown->Refresh(); })});
}

SharedPtr<ui::CommandList> TextureGraphEditorWindow::ElementCommands() const noexcept {
    return canvas_ ? canvas_->GraphEditorCommandList() : SharedPtr<ui::CommandList>();
}

void TextureGraphEditorWindow::Update() noexcept {
    if (released_) {
        return;
    }

    if (bakery_) {
        bakery_->Update();
    }

    if (exportWaits_ && bakery_->Revision() != exportRevision_) {
        TextureGraphExportResult result;
        (void)ExportTextures(result);
    }

    previews_->Update();
    if (callsRevision_ != previews_->AssetRevision()) {
        RefreshCalls();
    }

    canvas_->SyncReadOnly();
}

Result<void> TextureGraphEditorWindow::FollowPinValue(const GraphPinValuePlace& place,
                                                      const nodegraph::GraphNode& node,
                                                      const nodegraph::GraphPinValue* value,
                                                      nodegraph::GraphCommandList& out) noexcept {
    const texturegraph::TextureGraphCatalog& catalog = nodes_->Catalog();
    const texturegraph::TextureNodeType* type = catalog.Find(node.type);
    if (type == nullptr || type->op != texturegraph::TextureNodeOp::Graph ||
        place.pin != catalog.InputKey(node.type, texturegraph::TextureGraphAssetPin)) {
        return Result<void>::Success();
    }

    const nodegraph::GraphDocument* called = nullptr;
    if (value != nullptr && value->asset != Guid{}) {
        // 읽을 수 없는 그래프는 핀 없이 고른다. 계산이 까닭을 노드에 보인다.
        auto loaded = previews_->Loader().LoadGraph(AssetId{value->asset});
        called = loaded ? loaded.Value() : nullptr;
    }

    return texturegraph::AddTextureGraphCallCommands(allocator_, *nodes_, place.graph, node, called,
                                                     out);
}

void TextureGraphEditorWindow::RefreshCalls() noexcept {
    if (model_->IsReadOnly()) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            // 다른 편집이 문서를 잡고 있다. 다음 프레임에 다시 한다.
            return;
        }

        if (auto listed = texturegraph::RefreshTextureGraphCalls(
                allocator_, *nodes_, read.Value().Document(), previews_->Loader(), list);
            !listed) {
            Log::Warning(LogEditorTextureGraph,
                         "The pins of texture graph nodes could not be checked ({Error})",
                         ErrorCodeName(listed.Error()));
            callsRevision_ = previews_->AssetRevision();
            return;
        }
    }

    if (list.Size() != 0) {
        const GraphEditResult edited = model_->Execute(list, Text(RefreshCallsTitle));
        if (edited.issue == CommandIssue::Busy) {
            return;
        }

        if (!edited.IsSuccess()) {
            Log::Warning(LogEditorTextureGraph,
                         "The pins of texture graph nodes could not be changed ({Error})",
                         ErrorCodeName(edited.error));
        }
    }

    callsRevision_ = previews_->AssetRevision();
}

bool TextureGraphEditorWindow::NeedsFrames() const noexcept {
    return !released_ && (previews_->NeedsFrames() || (bakery_ && bakery_->NeedsFrames()));
}

TextureGraphExportArgs TextureGraphEditorWindow::MakeExportArgs() const noexcept {
    return {.session = *assetContext_.assets,
            .history = document_->History(),
            .model = *model_,
            .nodes = *nodes_,
            .scheduler = scheduler_,
            .gpu = gpu_.Get(),
            .bakery = bakery_.Get(),
            .skipped = skippedOutputs_.View(),
            .graph = asset_};
}

Result<void> TextureGraphEditorWindow::OpenExportDialog() noexcept {
    if (released_ || !model_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<texturegraph::TextureGraphOutput> outputs(allocator_);
    TextureGraphExportResult result;
    Result<void> opened =
        ListTextureGraphOutputs(allocator_, MakeExportArgs(), outputs, result.problem);
    if (opened && outputs.IsEmpty()) {
        opened = Result<void>::Failure(ErrorCode::NotFound);
    }

    if (opened && !exportDialog_) {
        auto dialog = SharedPtr<TextureGraphExportDialog>::TryMake(allocator_, allocator_, shaper_);
        if (dialog) {
            exportDialog_ = Move(dialog.Value());
        } else {
            opened = Result<void>::Failure(dialog.Error());
        }
    }

    if (opened) {
        // Release가 창을 닫으므로 this는 부르는 동안 산다.
        opened = exportDialog_->Open(*canvas_, outputs.View(), skippedOutputs_.View(),
                                     TextureGraphExportDialog::Chosen::CreateLambda(
                                         [this](Span<const Guid> skipped) noexcept {
                                             skippedOutputs_.Clear();
                                             Result<void> kept = skippedOutputs_.TryAppend(skipped);
                                             TextureGraphExportResult exported;
                                             if (kept) {
                                                 (void)ExportTextures(exported);
                                             } else {
                                                 NoticeExport(kept, exported);
                                             }
                                         }));
    }

    if (!opened) {
        Log::Error(
            LogEditorTextureGraph,
            "The export window of the graph {Asset} could not be opened ({Error}, {Problem})",
            asset_, ErrorCodeName(opened.Error()),
            texturegraph::TextureGraphProblemText(result.problem.kind).Source());
        NoticeExport(opened, result);
    }

    return opened;
}

Result<void> TextureGraphEditorWindow::ExportTextures(TextureGraphExportResult& result) noexcept {
    if (released_ || !model_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool waited = exportWaits_;
    exportWaits_ = false;
    exportRevision_ = bakery_ ? bakery_->Revision() : 0;
    Result<void> done = ExportTextureGraph(allocator_, MakeExportArgs(), result);
    if (result.problem.kind == texturegraph::TextureGraphProblemKind::MaterialNotReady) {
        exportWaits_ = true;
        if (!waited) {
            NoticeWaiting();
        }

        return done;
    }

    if (!done) {
        Log::Error(LogEditorTextureGraph,
                   "The textures of the graph {Asset} could not be exported ({Error}, {Problem})",
                   asset_, ErrorCodeName(done.Error()),
                   texturegraph::TextureGraphProblemText(result.problem.kind).Source());
    }

    NoticeExport(done, result);
    return done;
}

void TextureGraphEditorWindow::NoticeWaiting() noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text(ExportWaitsText);
    info.subText = Text(ExportWaitsDetailText);
    (void)notifications_->Add(Move(info));
}

void TextureGraphEditorWindow::NoticeExport(const Result<void>& done,
                                            const TextureGraphExportResult& result) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text(done ? ExportedText : ExportFailedText);
    if (done) {
        info.subText =
            Text::Format(ExportedCountsText, {{"Created", static_cast<uint64>(result.created)},
                                              {"Updated", static_cast<uint64>(result.updated)}});
        info.defaultState = ui::NotificationCompletionState::Success;
    } else {
        if (result.nameTaken) {
            info.subText = Text(NameTakenText);
        } else if (result.problem.kind != texturegraph::TextureGraphProblemKind::None) {
            info.subText = Text(texturegraph::TextureGraphProblemText(result.problem.kind));
        } else if (done.Error() == ErrorCode::NotFound) {
            info.subText = Text(NoOutputText);
        } else {
            info.subText = Text::FromValue(ErrorCodeName(done.Error()));
        }

        info.defaultState = ui::NotificationCompletionState::Fail;
        (void)notifications_->AddShowLogLink(info);
    }

    (void)notifications_->Add(Move(info));
}

bool TextureGraphEditorWindow::SelfCheck(const PanelSelfCheckContext&) noexcept {
    if (released_ || !commands_) {
        Log::Error(LogEditorTextureGraph, "The texture graph editor has no content to check");
        return false;
    }

    const bool ran = commands_->Execute(TextureGraphEditorLineWiresCommand) &&
                     commands_->IsChecked(TextureGraphEditorLineWiresCommand) &&
                     commands_->Execute(TextureGraphEditorCurveWiresCommand) &&
                     commands_->IsChecked(TextureGraphEditorCurveWiresCommand) &&
                     commands_->Execute(TextureGraphEditorTilePreviewCommand) &&
                     previews_->IsTiled() &&
                     commands_->Execute(TextureGraphEditorTilePreviewCommand) &&
                     !previews_->IsTiled() && commands_->Execute(TextureGraphEditorHomeCommand);
    if (!ran) {
        Log::Error(LogEditorTextureGraph, "A texture graph editor command did not run");
        return false;
    }

    previews_->Update();
    if (previews_->Shown() == Guid{} ||
        previews_->Problem().kind != texturegraph::TextureGraphProblemKind::None) {
        Log::Error(LogEditorTextureGraph, "The texture graph preview was not made ({Problem})",
                   texturegraph::TextureGraphProblemText(previews_->Problem().kind).Source());
        return false;
    }

    return !gpu_ || CheckTextureGraphGpu(allocator_, *gpu_);
}

void TextureGraphEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    // 캔버스는 독 영역의 탭 생성기가 쥐어 이 객체보다 오래 산다. 문맥과 모델에서 먼저 뗀다.
    if (canvas_) {
        canvas_->SetOnSelectionChanged({});
        canvas_->SetOnPreviewNode({});
        canvas_->SetClipboard({});
        (void)canvas_->SetModel({});
        canvas_->SetNodeBodySource({});
        canvas_->SetAssetFieldFactory({});
        canvas_->SetPinValueFollowUp({});
    }

    if (previews_) {
        previews_->Stop();
    }

    if (bakery_) {
        bakery_->Stop();
        bakery_.Reset();
    }

    if (exportDialog_) {
        exportDialog_->Close();
        exportDialog_.Reset();
    }

    exportWaits_ = false;
    gpu_.Reset();

    if (palette_) {
        (void)palette_->SetEntries({});
    }

    clipboardText_.Reset();
    model_.Reset();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
