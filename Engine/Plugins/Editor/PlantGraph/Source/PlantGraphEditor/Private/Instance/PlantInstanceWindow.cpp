#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantInstanceWindow.h"

#include "../PlantGraphEditorLog.h"
#include "../Window/PlantGraphCommands.h"
#include "../Window/PlantWindowParts.h"
#include "PlantInstanceLayout.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphFindResults.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraph/PlantGraphInstance.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::plant {

namespace {

constexpr float InstanceDetailsShare = 0.35f;
constexpr float InstanceMessagesShare = 0.25f;

constexpr TextLiteral InstancePreviewText = Loc("PlantGraphEditor.Instance.Tab.Preview", "Preview");
constexpr TextLiteral InstanceDetailsText = Loc("PlantGraphEditor.Instance.Tab.Details", "Details");
constexpr TextLiteral InstanceMessagesText =
    Loc("PlantGraphEditor.Instance.Tab.Messages", "Messages");
constexpr TextLiteral NoProblemsText =
    Loc("PlantGraphEditor.Instance.NoProblems", "The plant was computed without problems.");

} // namespace

PlantInstanceWindow::PlantInstanceWindow(Allocator& allocator) noexcept
    : PlantEditorWindow(allocator), editing_(allocator), exporting_(allocator) {
}

PlantInstanceWindow::~PlantInstanceWindow() noexcept {
    Release();
}

Result<void> PlantInstanceWindow::Build(const PlantInstanceWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr || !args.commandSet ||
        args.nodes == nullptr || args.editor->bindings == nullptr ||
        args.editor->details.document == nullptr || args.editor->details.commands == nullptr ||
        args.editor->details.object.IsNull() || !args.editor->details.shaper ||
        args.editor->details.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    nodes_ = args.nodes;
    assets_ = args.editor->details.assets;
    document_ = args.editor->details.document;
    kinds_ = args.kinds;
    const editor::AssetDocument* const opened = document_->AsAssetDocument();
    if (opened == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    asset_ = opened->GetAssetId();
    shaper_ = args.editor->details.shaper;
    using Step = Result<void> (PlantInstanceWindow::*)(const PlantInstanceWindowArgs&) noexcept;
    constexpr Step Steps[] = {&PlantInstanceWindow::BuildDetails,
                              &PlantInstanceWindow::BuildMessages, &PlantInstanceWindow::BuildDocks,
                              &PlantInstanceWindow::BuildCommands,
                              &PlantInstanceWindow::BuildSession};
    for (const Step step : Steps) {
        if (auto built = (this->*step)(args); !built) {
            Release();
            return built;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantInstanceWindow::BuildDetails(const PlantInstanceWindowArgs& args) noexcept {
    editing_.Connect({.packages = &assets_->Packages(),
                      .commands = args.editor->details.commands,
                      .document = document_,
                      .instance = args.editor->details.object});
    auto layout = SharedPtr<PlantInstanceLayout>::TryMake(allocator_, allocator_);
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    layout_ = Move(layout.Value());
    layout_->Start(editing_);
    layouts_[0] = {.type = TypeIdOf<PlantGraphInstance>(),
                   .customize =
                       Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateLambda(
                           [layout = layout_](editor::InspectorLayoutBuilder& builder) noexcept {
                               return layout->Customize(builder);
                           })};
    editor::AssetDetailsArgs wanted = args.editor->details;
    wanted.instanceLayouts = layouts_;
    auto details = args.extensions->MakeAssetDetails(wanted);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    return Result<void>::Success();
}

Result<void> PlantInstanceWindow::BuildMessages(const PlantInstanceWindowArgs&) noexcept {
    // 캔버스가 없어 줄이 노드로 가지 않는다.
    auto messages = UniquePtr<PlantGraphMessages>::TryMake(allocator_, allocator_,
                                                           WeakPtr<editor::GraphCanvas>());
    auto view = SharedPtr<editor::MessageLogListView>::TryMake(allocator_, allocator_);
    if (!messages || !view) {
        return Result<void>::Failure(!messages ? messages.Error() : view.Error());
    }

    if (auto ready = view.Value()->Initialize(
            {.shaper = shaper_,
             .platform = {.writeClipboardText = &platform::WriteClipboardText},
             .hasFilter = false,
             .emptyText = Text(NoProblemsText)});
        !ready) {
        return ready;
    }

    messages_ = Move(messages.Value());
    messagesView_ = Move(view.Value());
    messagesView_->SetSource(messages_.Get());
    return Result<void>::Success();
}

Result<void> PlantInstanceWindow::BuildDocks(const PlantInstanceWindowArgs& args) noexcept {
    if (auto built = preview_.Build(*args.editor, args.viewports); !built) {
        return built;
    }

    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    namespace icons = editor::panel_icons;
    const PlantTab tabs[] = {{PlantInstanceEditorPreviewTab, InstancePreviewText, icons::Viewport,
                              SharedPtr<ui::Element>(preview_.Viewport())},
                             {PlantInstanceEditorDetailsTab, InstanceDetailsText, icons::Details,
                              details_.element, details_.lease},
                             {PlantInstanceEditorMessagesTab, InstanceMessagesText,
                              icons::MessageLog, SharedPtr<ui::Element>(messagesView_)}};
    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper_);
    Result<void> ready = Result<void>::Success();
    for (const PlantTab& tab : tabs) {
        ready = ready ? AddPlantTab(allocator_, area, shaper_, tab) : Move(ready);
    }

    ready = ready ? area.OpenTab(PlantInstanceEditorPreviewTab) : Move(ready);
    ready = ready ? area.DockAtEdge(PlantInstanceEditorDetailsTab, ui::DockSide::Right,
                                    InstanceDetailsShare)
                  : Move(ready);
    ready = ready ? area.Dock(PlantInstanceEditorMessagesTab, PlantInstanceEditorDetailsTab,
                              ui::DockSide::Bottom, InstanceMessagesShare)
                  : Move(ready);
    ready = ready ? area.SetHideTabWell(PlantInstanceEditorPreviewTab, true) : Move(ready);
    ready =
        ready ? BuildPreviewScene(*args.editor, args.viewports, area,
                                  PlantInstanceEditorPreviewSceneTab, PlantInstanceEditorDetailsTab)
              : Move(ready);
    if (ready) {
        docks_ = Move(docks.Value());
        ConnectPreviewScene(PlantInstanceEditorPreviewSceneTab);
    }

    return ready;
}

Result<void> PlantInstanceWindow::BuildCommands(const PlantInstanceWindowArgs& args) noexcept {
    auto isOpen = SharedPtr<bool>::TryMake(allocator_, true);
    if (!isOpen) {
        return Result<void>::Failure(isOpen.Error());
    }

    isOpen_ = Move(isOpen.Value());
    PlantGraphCommandArgs made{
        .set = args.commandSet,
        .bindings = args.editor->bindings,
        .isOpen = Delegate<bool()>::CreateLambda([open = isOpen_]() noexcept { return *open; }),
        .regenerate = Delegate<void()>::CreateLambda([this]() noexcept { Regenerate(); }),
        .stop = Delegate<void()>::CreateLambda([this]() noexcept { session_->Interrupt(); }),
        .canStop = Delegate<bool()>::CreateLambda(
            [this]() noexcept { return session_ && session_->NeedsUpdate(); }),
        .exportPlants = Delegate<void()>::CreateLambda([this]() noexcept { exporting_.Open({}); }),
        .canExport = Delegate<bool()>::CreateLambda([this]() noexcept {
            return exporting_.CanOpen() && !editing_.Graph().IsNull() &&
                   editing_.GraphError() == ErrorCode::None;
        }),
        .openGraph = Delegate<void()>::CreateLambda([this]() noexcept { OpenGraph(); }),
        .canOpenGraph =
            Delegate<bool()>::CreateLambda([this]() noexcept { return CanOpenGraph(); })};
    BindPlantPreview(made, preview_);
    auto commands = MakePlantGraphCommandList(allocator_, Move(made));
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

Result<void> PlantInstanceWindow::BuildSession(const PlantInstanceWindowArgs& args) noexcept {
    EditorPackageSet& packages = assets_->Packages();
    auto meshes =
        UniquePtr<PlantPackageMeshes>::TryMake(allocator_, allocator_, packages, args.scheduler);
    auto surfaces = UniquePtr<PlantPackageSurfaces>::TryMake(allocator_, allocator_, packages);
    auto session = UniquePtr<PlantGraphSession>::TryMake(allocator_, allocator_, args.scheduler);
    if (!meshes || !surfaces || !session) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    meshes_ = Move(meshes.Value());
    surfaces_ = Move(surfaces.Value());
    session_ = Move(session.Value());
    assetRevision_ = assets_->Revision();
    if (auto started = session_->Start(PlantGraphSession::MakePlan::CreateLambda(
            [this](PlantGraphPlan& plan, Array<PlantGraphProblem>& problems) noexcept {
                return MakePlan(plan, problems);
            }));
        !started) {
        return started;
    }

    exporting_.Connect({.from = SharedPtr<ui::Element>(docks_),
                        .shaper = shaper_,
                        .assets = assets_,
                        .session = session_.Get(),
                        .scheduler = args.scheduler,
                        .notifications = args.notifications,
                        .graph = asset_});
    return Result<void>::Success();
}

Result<void> PlantInstanceWindow::MakePlan(PlantGraphPlan& plan,
                                           Array<PlantGraphProblem>& problems) noexcept {
    EditorPackageSet& packages = assets_->Packages();
    PlantResolvedDocument resolved(allocator_);
    bool hasGraph = false;
    // 계획은 메시의 패키지를 열 수 있으므로 객체를 빌린 동안에는 사본만 만든다.
    if (auto read = editing_.Read(PlantInstanceEditing::Reader::CreateLambda(
            [&](const PlantGraph* graph, const PlantGraphInstance& instance) noexcept {
                hasGraph = graph != nullptr;
                return hasGraph ? resolved.Build(*nodes_, packages.Registry(), packages.Access(),
                                                 graph->document, graph->parameters.View(),
                                                 instance.overrides.View(), problems)
                                : Result<void>::Success();
            }));
        !read) {
        return read;
    }

    if (!hasGraph) {
        return editing_.GraphError() == ErrorCode::None
                   ? Result<void>::Success()
                   : Result<void>::Failure(editing_.GraphError());
    }

    const Guid viewed = FirstViewedPlantNode(nodes_->Catalog(), resolved.Document());
    if (viewed == Guid{}) {
        return Result<void>::Success();
    }

    const Guid targets[] = {viewed};
    return plan.Build(*nodes_, packages.Registry(), packages.Access(), resolved.Document(), targets,
                      problems, meshes_.Get(), surfaces_.Get());
}

void PlantInstanceWindow::FollowAssets() noexcept {
    bool isStale = meshes_->DropChanged();
    isStale = surfaces_->DropChanged() || isStale;
    if (assetRevision_ != assets_->Revision()) {
        assetRevision_ = assets_->Revision();
        // 없던 에셋이 생겼을 수 있다.
        editing_.RetryGraph();
        for (const PlantGraphProblem& problem : session_->Problems()) {
            isStale = isStale || problem.kind == PlantGraphProblemKind::BadMesh ||
                      problem.kind == PlantGraphProblemKind::BadSurface;
        }
    }

    if (isStale) {
        session_->Invalidate(PlantGraphSession::Change::Settled);
    }
}

void PlantInstanceWindow::FollowValues() noexcept {
    const PlantInstanceEditing::Seen seen = editing_.Poll();
    const bool isDragging = document_->OpenDrags() != 0;
    if (seen != PlantInstanceEditing::Seen::Nothing) {
        // 앞의 내보내기의 문제는 바꾼 값의 것이 아니다.
        exporting_.ClearNotes();
        session_->Invalidate(isDragging ? PlantGraphSession::Change::Dragging
                                        : PlantGraphSession::Change::Settled);
        isValueDragged_ = isDragging;
        layout_->SyncCells();
    } else if (isValueDragged_ && !isDragging) {
        isValueDragged_ = false;
        session_->Invalidate(PlantGraphSession::Change::Settled);
    }

    areRowsStale_ = areRowsStale_ || seen == PlantInstanceEditing::Seen::Rows;
    // 끄는 칸을 다시 지으면 끌기가 끊긴다.
    if (areRowsStale_ && !isDragging) {
        areRowsStale_ = false;
        layout_->Refresh();
    }
}

void PlantInstanceWindow::Update() noexcept {
    if (released_ || !session_) {
        return;
    }

    FollowAssets();
    FollowValues();
    if (session_->Update()) {
        preview_.Show(*session_);
    }

    preview_.ShowState(*session_);
    exporting_.Update();
    ShowProblems();
}

bool PlantInstanceWindow::NeedsFrames() const noexcept {
    return !released_ && session_ &&
           (session_->NeedsUpdate() || areRowsStale_ || isValueDragged_ || editing_.NeedsPoll() ||
            preview_.NeedsFrames() || exporting_.NeedsFrames());
}

void PlantInstanceWindow::ShowProblems() noexcept {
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
            shown = AddPlantDiagnostic(allocator_, problem, editing_.Graph(), diagnostics);
        }
    }

    for (const nodegraph::GraphDiagnostic& note : exporting_.Notes()) {
        shown = shown ? diagnostics.Add(note.severity, note.code, note.asset, note.graph, note.node,
                                        note.pin, note.message.View())
                      : Move(shown);
    }

    shown = shown ? messages_->Show(diagnostics.items.View()) : Move(shown);
    messagesView_->Refresh();
    if (!shown) {
        Log::Warning(LogPlantGraphEditor,
                     "The problems of the plant graph instance {Asset} could not be shown "
                     "({Error})",
                     asset_, ErrorCodeName(shown.Error()));
    }

    if (isComputed && session_->Error() != ErrorCode::None) {
        Log::Error(LogPlantGraphEditor,
                   "The plant graph instance {Asset} could not be computed ({Error})", asset_,
                   ErrorCodeName(session_->Error()));
    }
}

void PlantInstanceWindow::Regenerate() noexcept {
    meshes_->Clear();
    surfaces_->Clear();
    session_->Regenerate();
}

bool PlantInstanceWindow::CanOpenGraph() const noexcept {
    return kinds_ != nullptr && !editing_.Graph().IsNull() &&
           kinds_->CanOpen(ObjectTypeIdOf<PlantGraph>());
}

void PlantInstanceWindow::OpenGraph() noexcept {
    if (!CanOpenGraph()) {
        return;
    }

    if (auto opened = kinds_->Open(ObjectTypeIdOf<PlantGraph>(), editing_.Graph()); !opened) {
        // 사용자에게는 여는 쪽이 알린다.
        Log::Error(LogPlantGraphEditor, "The plant graph {Asset} could not be opened ({Error})",
                   editing_.Graph(), ErrorCodeName(opened.Error()));
    }
}

bool PlantInstanceWindow::SelfCheck(const editor::PanelSelfCheckContext&) noexcept {
    if (released_ || !commands_ || !session_) {
        Log::Error(LogPlantGraphEditor, "The plant graph instance editor has no content to check");
        return false;
    }

    if (!editing_.Graph().IsNull() && session_->State() == PlantSessionState::Failed) {
        Log::Error(LogPlantGraphEditor, "The plant graph instance editor shows no plant");
        return false;
    }

    return true;
}

void PlantInstanceWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    if (isOpen_) {
        *isOpen_ = false;
    }

    // 세부 내용이 열린 끌기를 닫으며 문서에 쓸 수 있어 다른 것보다 먼저 놓는다.
    if (details_.release.IsBound()) {
        const Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    details_.retarget = {};
    if (layout_) {
        layout_->Stop();
    }

    // 세션은 빌려준 계산이 끝나기를 기다린다.
    exporting_.Interrupt();
    if (session_) {
        session_->Stop();
    }

    exporting_.Release();
    ReleasePreview();
    if (messagesView_) {
        messagesView_->SetSource(nullptr);
    }

    editing_.Release();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
