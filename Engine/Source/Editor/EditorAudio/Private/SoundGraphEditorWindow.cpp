#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorWindow.h"

#include "Analyzers/SoundAnalyzers.h"
#include "EditorAudioLog.h"
#include "Members/SoundGraphMembersView.h"
#include "SoundGraphEditorCommands.h"
#include "SoundGraphEditorPreferences.h"
#include "SoundPreviewPlayer.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorAudio/SoundGraphEditorUserSettings.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDropHandler.h>
#include <GraphView/GraphSessionModel.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <SoundGraphTools/SoundGraphEditTools.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 두 에셋의 그래프 필드 이름이다.
constexpr StringView DocumentField = "document";
constexpr StringView LayoutField = "layout";
// 왼쪽 기둥의 폭 비율이다(UE MetaSound 편집기 기본 배치).
constexpr float LeftColumnShare = 0.25f;
// 왼쪽 기둥에서 Members가 차지하는 높이 비율이다.
constexpr float MembersShare = 0.5f;
// 오른쪽 기둥의 폭 비율이다. UE(0.08)는 Spectrum의 눈금 글자가 들어가기에 좁다.
constexpr float AnalyzersShare = 0.2f;

constexpr TextLiteral MembersTabText = Loc("SoundGraphEditor.Tab.Members", "Members");
constexpr TextLiteral DetailsTabText = Loc("SoundGraphEditor.Tab.Details", "Details");
constexpr TextLiteral GraphTabText = Loc("SoundGraphEditor.Tab.Graph", "Graph");
constexpr TextLiteral AnalyzersTabText = Loc("SoundGraphEditor.Tab.Analyzers", "Analyzers");
constexpr TextLiteral OpenFailedText =
    Loc("SoundGraphEditor.OpenPatchFailed", "{Name} could not be opened");
constexpr TextLiteral ExtraSetterText =
    Loc("SoundGraphEditor.ExtraSetter",
        "A variable can have only one Set node. The extra Set nodes were not pasted.");
constexpr TextLiteral MissingPatchText =
    Loc("SoundGraphEditor.MissingPatch", "The patch of this node is missing");

ui::Platform ClipboardPlatform() noexcept {
    return {.readClipboardText = &platform::ReadClipboardText,
            .writeClipboardText = &platform::WriteClipboardText};
}

GraphBinding BindSoundGraph(SoundGraphEditorKind kind,
                            nodegraph::NodeTypeRegistry& registry) noexcept {
    if (kind == SoundGraphEditorKind::Patch) {
        return MakeGraphBinding<SoundGraphPatch, &SoundGraphPatch::document,
                                &SoundGraphPatch::layout>(registry, DocumentField, LayoutField);
    }

    return MakeGraphBinding<SoundGraph, &SoundGraph::document, &SoundGraph::layout>(
        registry, DocumentField, LayoutField);
}

// 이 창의 문서에 두면 반드시 오류인 종류인지다(컴파일러의 PatchOnlyNode·SourceOnlyNode와 같다).
bool IsMisplacedType(const soundgraph::SoundGraphCatalog& catalog, Name type, bool patch) noexcept {
    const soundgraph::SoundDocumentNodeType* found = catalog.Find(type);
    if (found == nullptr) {
        return false;
    }

    return patch ? found->role == soundgraph::SoundDocumentRole::OnPlay ||
                       found->role == soundgraph::SoundDocumentRole::StartTime
                 : found->patchOnly;
}

} // namespace

SoundGraphEditorWindow::SoundGraphEditorWindow(Allocator& allocator) noexcept
    : allocator_(allocator), nodeDetails_(allocator), outputTypes_(allocator), checker_(allocator),
      values_(allocator), analyzerFeed_(allocator), analyzersPanel_(allocator),
      assetDrop_(allocator), promoteNodes_(allocator) {
}

SoundGraphEditorWindow::~SoundGraphEditorWindow() noexcept {
    Release();
}

Result<void> SoundGraphEditorWindow::Build(const SoundGraphEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || !args.commandSet || args.extensions == nullptr ||
        args.nodes == nullptr || !args.visuals || args.player == nullptr ||
        args.preferences == nullptr || args.kinds == nullptr || args.notifications == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 셸의 그래프 편집 기반이나 명령 셋이 없으면 되돌리기·삭제 같은 기본 조작이 빠지므로 열지
    // 않는다.
    const AssetEditorArgs& editor = *args.editor;
    if (editor.graphs == nullptr || editor.graphCommands == nullptr || args.generic == nullptr ||
        args.graphEditor == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (editor.bindings == nullptr || editor.details.document == nullptr ||
        editor.details.commands == nullptr || editor.details.object.IsNull() ||
        !editor.details.shaper || editor.details.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    kind_ = args.kind;
    player_ = args.player;
    preferences_ = args.preferences;
    nodes_ = args.nodes;
    kinds_ = args.kinds;
    notifications_ = args.notifications;
    packages_ = &editor.details.assets->Packages();
    assetContext_ = {.assets = editor.details.assets,
                     .browsing = editor.details.browsing,
                     .kinds = editor.details.kinds};
    Result<void> built = BuildDetails(args);
    if (built) {
        built = BuildGraph(args);
    }

    if (built) {
        built = BuildMembers(args);
    }

    if (built) {
        built = BuildDrop();
    }

    if (built) {
        built = BuildAnalyzers(args);
    }

    if (built) {
        built = BuildDocks(args);
    }

    if (built) {
        built = FollowSelection(args);
    }

    if (built) {
        built = BuildCommands(args);
    }

    if (!built) {
        Release();
    }

    return built;
}

Result<void> SoundGraphEditorWindow::BuildDetails(const SoundGraphEditorWindowArgs& args) noexcept {
    if (auto made = nodeDetails_.Initialize(*nodes_, kind_ == SoundGraphEditorKind::Patch); !made) {
        return made;
    }

    AssetDetailsArgs detailsArgs = args.editor->details;
    detailsArgs.instanceLayouts = nodeDetails_.Layouts();
    auto details = args.extensions->MakeAssetDetails(detailsArgs);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    return Result<void>::Success();
}

Result<void> SoundGraphEditorWindow::BuildGraph(const SoundGraphEditorWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    EditorPackageSet& packages = *packages_;
    NamePool* names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const DocumentId document = editor.details.document->Id();
    auto session = editor.graphs->Open(document, editor.details.object,
                                       BindSoundGraph(kind_, args.nodes->MutableRegistry()));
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
    if (auto modeled = canvas_->SetModel(model_); !modeled) {
        return modeled;
    }

    canvas_->SetClipboard({.text = clipboardText_.Get(), .sourceAsset = asset_.value});
    canvas_->SetOnNodeDoubleClicked(GraphCanvas::NodeDoubleClickedHandler::CreateLambda(
        [this](Guid node) noexcept { OpenNodeAsset(node); }));
    canvas_->SetMenuTypeFilter(
        GraphCanvas::MenuTypeFilter::CreateLambda([this](Name type) noexcept {
            return !IsMisplacedType(nodes_->Catalog(), type, kind_ == SoundGraphEditorKind::Patch);
        }));
    canvas_->SetOnPreparePaste(GraphCanvas::PreparePasteHandler::CreateLambda(
        [this](nodegraph::GraphFragment& fragment) noexcept { PreparePaste(fragment); }));
    canvas_->SetOnExtendContextMenu(GraphCanvas::ExtendContextMenuHandler::CreateLambda(
        [this](const GraphContextMenuContext& context, ui::MenuBuilder& menu) noexcept {
            ExtendGraphMenu(context, menu);
        }));
    if (auto started = checker_.Start({.packages = packages_,
                                       .nodes = nodes_,
                                       .model = model_,
                                       .canvas = canvas_,
                                       .asset = asset_,
                                       .object = editor.details.object});
        !started) {
        return started;
    }

    if (kind_ == SoundGraphEditorKind::Graph && player_ != nullptr) {
        if (auto started = live_.Start(
                {.player = player_, .checker = &checker_, .model = model_, .asset = asset_});
            !started) {
            return started;
        }
    }

    if (auto started =
            values_.Start({.player = kind_ == SoundGraphEditorKind::Graph ? player_ : nullptr,
                           .preferences = args.preferences,
                           .canvas = canvas_,
                           .names = names,
                           .asset = asset_});
        !started) {
        return started;
    }

    return canvas_->SetCommands(args.generic, args.graphEditor, editor.bindings);
}

Result<void> SoundGraphEditorWindow::BuildMembers(const SoundGraphEditorWindowArgs& args) noexcept {
    auto members = SharedPtr<SoundGraphMembersView>::TryMake(allocator_, allocator_,
                                                             args.editor->details.shaper);
    if (!members) {
        return Result<void>::Failure(members.Error());
    }

    members_ = Move(members.Value());
    if (auto started = members_->Start({.packages = packages_,
                                        .nodes = nodes_,
                                        .model = model_,
                                        .canvas = canvas_,
                                        .asset = asset_,
                                        .patch = kind_ == SoundGraphEditorKind::Patch,
                                        .generic = args.generic,
                                        .bindings = args.editor->bindings,
                                        .platform = ClipboardPlatform()});
        !started) {
        return started;
    }

    canvas_->SetOnSelectionChanged(
        GraphCanvas::SelectionChangedHandler::CreateLambda([this]() noexcept {
            members_->OnGraphSelectionChanged();
            nodeDetails_.OnGraphSelectionChanged();
        }));
    members_->SetOnSelectionChanged(
        Delegate<void()>::CreateLambda([this]() noexcept { nodeDetails_.OnMembersChanged(); }));
    return Result<void>::Success();
}

Result<void>
SoundGraphEditorWindow::FollowSelection(const SoundGraphEditorWindowArgs& args) noexcept {
    if (!details_.retarget.IsBound()) {
        // 대상을 바꾸지 못하는 세부 내용이면 늘 에셋을 보인다.
        Log::Warning(LogEditorAudio,
                     "The asset details cannot change their target; the sound graph editor shows "
                     "no node properties");
        return Result<void>::Success();
    }

    return nodeDetails_.Start({.target = EditTarget(),
                               .asset = asset_,
                               .editor = args.editor,
                               .canvas = canvas_,
                               .docks = docks_,
                               .members = members_,
                               .content = &details_});
}

Result<void>
SoundGraphEditorWindow::BuildAnalyzers(const SoundGraphEditorWindowArgs& args) noexcept {
    if (kind_ == SoundGraphEditorKind::Patch) {
        return Result<void>::Success();
    }

    auto analyzers = SharedPtr<SoundAnalyzers>::TryMake(allocator_, allocator_);
    if (!analyzers) {
        return Result<void>::Failure(analyzers.Error());
    }

    analyzers_ = Move(analyzers.Value());
    if (auto ready = analyzersPanel_.Initialize(args.editor->details.shaper, analyzers_,
                                                args.editor->preview.renderer);
        !ready) {
        return ready;
    }

    analyzersPanel_.Update(preferences_->Values());
    return analyzerFeed_.Start({.player = player_, .analyzers = analyzers_, .asset = asset_});
}

Result<void> SoundGraphEditorWindow::BuildDrop() noexcept {
    if (auto started = assetDrop_.Start({.target = EditTarget(),
                                         .canvas = canvas_.Get(),
                                         .notifications = notifications_,
                                         .asset = asset_});
        !started) {
        return started;
    }

    canvas_->SetDropHandler(
        {.over =
             Delegate<ui::DragOverReply(const GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
                 [this](const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
                     const ui::DragOverReply member = members_->JudgeDrop(spot, event);
                     return member != ui::DragOverReply::Unhandled ? member
                                                                   : assetDrop_.Judge(spot, event);
                 }),
         .drop = Delegate<bool(const GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
             [this](const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
                 return members_->DropMember(spot, event) || assetDrop_.Drop(spot, event);
             }),
         .leave = Delegate<void(const ui::DragEvent&)>::CreateLambda(
             [this](const ui::DragEvent& event) noexcept {
                 members_->LeaveDrop(event);
                 assetDrop_.Leave(event);
             })});
    return Result<void>::Success();
}

Result<GraphAssetField>
SoundGraphEditorWindow::MakeAssetField(GraphAssetFieldArgs&& args) noexcept {
    const InspectorRowUi ui{.shaper = args.shaper,
                            .platform = ClipboardPlatform(),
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

void SoundGraphEditorWindow::PreparePaste(nodegraph::GraphFragment& fragment) noexcept {
    uint32 removedSetters = 0;
    auto prepared = ReadSoundGraph(
        EditTarget(), allocator_,
        SoundGraphReader::CreateLambda(
            [&fragment,
             &removedSetters](const soundgraph::SoundGraphMemberEditContext& context) noexcept {
                auto done = soundgraph::PrepareSoundGraphPaste(context, fragment);
                removedSetters = done ? done.Value() : 0;
                return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
            }));
    if (!prepared) {
        // 조각은 그대로 붙는다. 겹친 이름은 자동 검사가 노드에 표시한다.
        Log::Warning(LogEditorAudio,
                     "The names of the pasted sound graph nodes could not be made unique ({Error})",
                     ErrorCodeName(prepared.Error()));
    } else if (removedSetters > 0) {
        ui::NotificationInfo info(allocator_);
        info.text = Text(ExtraSetterText);
        (void)notifications_->Add(Move(info));
    }
}

void SoundGraphEditorWindow::Update() noexcept {
    checker_.Update();
    live_.Update();
    values_.Update();
    if (members_) {
        members_->Update();
    }

    nodeDetails_.Update();
    if (analyzers_ && docks_) {
        const SoundGraphEditorUserSettings& settings = preferences_->Values();
        analyzerFeed_.Update(docks_->IsActiveInGroup(SoundGraphEditorAnalyzersTab) &&
                             preferences_->ShowsAnyAnalyzer());
        analyzersPanel_.Update(settings);
    }

    if (canvas_) {
        canvas_->SyncReadOnly();
    }
}

bool SoundGraphEditorWindow::NeedsFrames() const noexcept {
    return checker_.NeedsUpdate() || live_.IsPending() || values_.IsPending() ||
           analyzerFeed_.IsListening() || (members_ && members_->NeedsUpdate());
}

Result<void> SoundGraphEditorWindow::BuildDocks(const SoundGraphEditorWindowArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    auto members = ui::MakeDockTabSpawner(allocator_, shaper, MembersTabText,
                                          SharedPtr<ui::Element>(members_));
    if (!members) {
        return Result<void>::Failure(members.Error());
    }

    auto details = ui::MakeDockTabSpawner(allocator_, shaper, DetailsTabText, details_.element,
                                          details_.lease);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    auto graph =
        ui::MakeDockTabSpawner(allocator_, shaper, GraphTabText, SharedPtr<ui::Element>(canvas_));
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper);
    Result<void> ready =
        area.RegisterSpawner(SoundGraphEditorDetailsTab, Text(DetailsTabText), {},
                             ui::DockRole::Panel, true, true, Move(details.Value()));
    if (ready) {
        ready = area.RegisterSpawner(SoundGraphEditorMembersTab, Text(MembersTabText), {},
                                     ui::DockRole::Panel, true, true, Move(members.Value()));
    }

    if (ready) {
        ready = area.RegisterSpawner(SoundGraphEditorGraphTab, Text(GraphTabText), {},
                                     ui::DockRole::Panel, true, true, Move(graph.Value()));
    }

    if (ready && analyzersPanel_.Root()) {
        auto analyzers =
            ui::MakeDockTabSpawner(allocator_, shaper, AnalyzersTabText, analyzersPanel_.Root());
        ready = analyzers
                    ? area.RegisterSpawner(SoundGraphEditorAnalyzersTab, Text(AnalyzersTabText), {},
                                           ui::DockRole::Panel, true, true, Move(analyzers.Value()))
                    : Result<void>::Failure(analyzers.Error());
    }

    if (ready) {
        ready = area.SetTabIcon(SoundGraphEditorDetailsTab, panel_icons::Details);
    }

    if (ready) {
        ready = area.SetTabIcon(SoundGraphEditorMembersTab, panel_icons::Members);
    }

    if (ready) {
        ready = area.SetTabIcon(SoundGraphEditorGraphTab, panel_icons::Graph);
    }

    if (ready && analyzersPanel_.Root()) {
        ready = area.SetTabIcon(SoundGraphEditorAnalyzersTab, panel_icons::Analyzers);
    }

    if (ready) {
        ready = area.OpenTab(SoundGraphEditorGraphTab);
    }

    if (ready) {
        // 오른쪽 기둥은 나중에 전체 폭에서 떼므로, 왼쪽 기둥이 전체의 LeftColumnShare가 되게 그만큼
        // 크게 잡는다.
        const float left =
            analyzersPanel_.Root() ? LeftColumnShare / (1.0f - AnalyzersShare) : LeftColumnShare;
        ready = area.DockAtEdge(SoundGraphEditorMembersTab, ui::DockSide::Left, left);
    }

    if (ready) {
        ready = area.Dock(SoundGraphEditorDetailsTab, SoundGraphEditorMembersTab,
                          ui::DockSide::Bottom, 1.0f - MembersShare);
    }

    if (ready && analyzersPanel_.Root()) {
        ready = area.DockAtEdge(SoundGraphEditorAnalyzersTab, ui::DockSide::Right, AnalyzersShare);
    }

    if (ready) {
        ready = area.SetHideTabWell(SoundGraphEditorGraphTab, true);
    }

    if (ready) {
        docks_ = Move(docks.Value());
    }

    return ready;
}

Result<void>
SoundGraphEditorWindow::BuildCommands(const SoundGraphEditorWindowArgs& args) noexcept {
    // Home이 갈 출력 노드 종류다. 값 출력만 있는 Patch도 출력으로 간다.
    for (const soundgraph::SoundDocumentNodeType& type : soundgraph::SoundDocumentNodeTypes()) {
        if (type.role != soundgraph::SoundDocumentRole::Output &&
            type.role != soundgraph::SoundDocumentRole::ValueOutput) {
            continue;
        }

        auto name = args.nodes->Names().TryIntern(type.type);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = outputTypes_.TryPushBack(name.Value()); !added) {
            return added;
        }
    }

    auto commands = MakeSoundGraphEditorCommandList(
        allocator_, {.set = args.commandSet,
                     .bindings = args.editor->bindings,
                     .canvas = WeakPtr<GraphCanvas>(canvas_),
                     .outputTypes = outputTypes_.View(),
                     .player = kind_ == SoundGraphEditorKind::Graph ? player_ : nullptr,
                     .asset = asset_,
                     .checker = &checker_,
                     .preferences = args.preferences});
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

SharedPtr<ui::CommandList> SoundGraphEditorWindow::ElementCommands() const noexcept {
    return canvas_ ? canvas_->GraphEditorCommandList() : SharedPtr<ui::CommandList>();
}

Result<bool> SoundGraphEditorWindow::ReadShownPatch(Guid node, Guid& patch) noexcept {
    auto read = model_->Read();
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    const nodegraph::Graph* graph = read.Value().View().FindGraph(canvas_->Graph());
    for (usize at = 0; graph != nullptr && at < graph->nodes.Size(); ++at) {
        if (graph->nodes[at].id == node) {
            return soundgraph::ReadSoundPatchNode(graph->nodes[at], nodes_->Catalog(), allocator_,
                                                  patch);
        }
    }

    return Result<bool>::Success(false);
}

void SoundGraphEditorWindow::OpenNodeAsset(Guid node) noexcept {
    Guid patch{};
    auto called = ReadShownPatch(node, patch);
    if (!called) {
        Log::Warning(LogEditorAudio,
                     "The node of the sound graph {Asset} could not be read ({Error})", asset_,
                     ErrorCodeName(called.Error()));
        return;
    }

    if (!called.Value()) {
        return;
    }

    const AssetIndex* index = packages_->Index();
    auto entry = index != nullptr ? index->FindById(AssetId{patch})
                                  : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    if (!entry) {
        NoticeOpenFailed({}, entry.Error());
        return;
    }

    // 여는 동안 색인이 바뀔 수 있어 먼저 옮겨 적는다.
    const TypeId type = entry.Value()->type;
    String path(allocator_);
    const bool named = path.TryAssign(entry.Value()->path.View()).IsOk();
    if (auto opened = kinds_->Open(type, AssetId{patch}); !opened) {
        NoticeOpenFailed(named ? path.View() : StringView("SoundGraphPatch"), opened.Error());
    }
}

void SoundGraphEditorWindow::NoticeOpenFailed(StringView path, ErrorCode error) noexcept {
    Log::Error(LogEditorAudio,
               "The patch '{Path}' of the sound graph {Asset} could not be opened "
               "({Error})",
               path, asset_, ErrorCodeName(error));
    ui::NotificationInfo info(allocator_);
    if (path.IsEmpty()) {
        info.text = Text(MissingPatchText);
    } else {
        auto parsed = ParseLogicalPath(allocator_, path);
        info.text = Text::Format(
            OpenFailedText, {{"Name", Text::FromValue(parsed ? parsed.Value().Name() : path)}});
        info.subText = Text::FromValue(ErrorCodeName(error));
    }

    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    (void)notifications_->Add(Move(info));
}

void SoundGraphEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    if (player_ != nullptr && !asset_.IsNull() && player_->IsPlaying(asset_)) {
        player_->Stop();
    }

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
    nodeDetails_.Release();
    analyzerFeed_.Stop();
    analyzersPanel_.Release();
    values_.Stop();
    live_.Stop();
    checker_.Stop();
    assetDrop_.Stop();
    if (members_) {
        members_->Stop();
    }

    // 캔버스는 독 영역의 탭 생성기가 쥐어 이 객체보다 오래 산다. 문맥과 모델에서 먼저 뗀다.
    if (canvas_) {
        canvas_->SetClipboard({});
        canvas_->SetOnNodeDoubleClicked({});
        canvas_->SetMenuTypeFilter({});
        canvas_->SetOnPreparePaste({});
        canvas_->SetOnExtendContextMenu({});
        canvas_->SetDropHandler({});
        (void)canvas_->SetModel({});
        canvas_->SetAssetFieldFactory({});
    }

    clipboardText_.Reset();
    model_.Reset();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
