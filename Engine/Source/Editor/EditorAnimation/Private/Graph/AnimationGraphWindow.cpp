#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphWindow.h"

#include "../AssetName.h"
#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationRelatedAssets.h"
#include "../Slots/AnimationSlotManagerPanel.h"
#include "AnimationGraphApplying.h"
#include "AnimationGraphCommands.h"
#include "AnimationGraphEditorNodes.h"
#include "AnimationGraphMessages.h"
#include "AnimationGraphNodeActions.h"
#include "AnimationGraphPresenter.h"
#include "AnimationGraphSelfCheck.h"
#include "Assets/AnimationGraphAssetList.h"
#include "Curves/AnimationGraphCurvesPanel.h"
#include "Live/AnimationGraphLiveCanvas.h"
#include "Live/AnimationGraphLiveControl.h"
#include "Members/AnimationGraphMembersView.h"
#include "Preview/AnimationGraphOuterBox.h"
#include "Preview/AnimationGraphPreview.h"
#include "Preview/AnimationGraphPreviewParameters.h"
#include "Watch/AnimationGraphPoseWatching.h"
#include "Watch/AnimationGraphPoseWatchPanel.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationStateAlias.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphDropHandler.h>
#include <GraphView/GraphFindResults.h>
#include <GraphView/GraphSessionModel.h>
#include <GraphView/GraphTitleBar.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace animation_graph_window {

// 에셋의 그래프 필드 이름이다.
constexpr StringView DocumentField = "document";
constexpr StringView LayoutField = "layout";
// 왼쪽과 오른쪽 기둥의 폭, 아래 탭의 높이 비율이다(UE AnimationBlueprintEditorMode의 기본 배치).
constexpr float LeftShare = 0.25f;
constexpr float DetailsShare = 0.2f;
constexpr float BottomShare = 0.2f;
// 왼쪽 기둥에서 Members가 갖는 높이의 비율이다.
constexpr float MembersShare = 0.5f;
// 오른쪽 기둥에서 Preview Parameters가 갖는 높이의 비율이다.
constexpr float PreviewParametersShare = 0.5f;

// 메시 편집기의 Anim Curves 탭과 같은 아이콘이다.
constexpr ui::VectorImageKey CurvesTabIcon = ui::VectorImageKey::FromPath("Tabs/AnimCurves");
constexpr ui::VectorImageKey PoseWatchTabIcon = ui::VectorImageKey::FromPath("Tabs/PoseWatch");

constexpr TextLiteral ViewportTabText = Loc("AnimationGraphEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral GraphTabText = Loc("AnimationGraphEditor.Tab.Graph", "Graph");
constexpr TextLiteral MembersTabText = Loc("AnimationGraphEditor.Tab.Members", "Members");
constexpr TextLiteral DetailsTabText = Loc("AnimationGraphEditor.Tab.Details", "Details");
constexpr TextLiteral PreviewParametersTabText =
    Loc("AnimationGraphEditor.Tab.PreviewParameters", "Preview Parameters");
constexpr TextLiteral CurvesTabText = Loc("AnimationGraphEditor.Tab.Curves", "Curves");
constexpr TextLiteral PoseWatchTabText = Loc("AnimationGraphEditor.Tab.PoseWatch", "Pose Watch");
constexpr TextLiteral FindResultsTabText =
    Loc("AnimationGraphEditor.Tab.FindResults", "Find Results");
constexpr TextLiteral MessagesTabText = Loc("AnimationGraphEditor.Tab.Messages", "Messages");
constexpr TextLiteral NoMessagesText =
    Loc("AnimationGraphEditor.Messages.Empty", "No errors or warnings");
constexpr TextLiteral OpenFailedText =
    Loc("AnimationGraphEditor.OpenAssetFailed", "{Name} could not be opened");
constexpr TextLiteral UnnamedOpenFailedText =
    Loc("AnimationGraphEditor.OpenNodeAssetFailed", "The asset of this node could not be opened");
constexpr TextLiteral MissingAssetText =
    Loc("AnimationGraphEditor.MissingAsset", "The asset of this node is missing");

// Home이 찾는 노드다. 주 그래프와 상태 그래프, 상태 기계, 조건 그래프의 차례다.
constexpr StringView HomeKeys[] = {AnimationOutputNodeKey, AnimationStateEntryNodeKey,
                                   AnimationConditionOutputNodeKey};
constexpr usize HomeKeyCount = sizeof(HomeKeys) / sizeof(HomeKeys[0]);

struct Tab {
    StringView id;
    TextLiteral title;
    Optional<ui::VectorImageKey> icon;
    SharedPtr<ui::Element> content;
    ModuleLease lease{};
};

Result<void> AddTab(Allocator& allocator, ui::DockManager& docks,
                    const SharedPtr<ui::TextShaper>& shaper, const Tab& tab) noexcept {
    auto spawner = ui::MakeDockTabSpawner(allocator, shaper, tab.title, tab.content, tab.lease);
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    auto added = docks.RegisterSpawner(tab.id, Text(tab.title), {}, ui::DockRole::Panel, true, true,
                                       Move(spawner.Value()));
    return added && tab.icon ? docks.SetTabIcon(tab.id, *tab.icon) : Move(added);
}

} // namespace animation_graph_window

AnimationGraphWindow::AnimationGraphWindow(Allocator& allocator) noexcept
    : allocator_(allocator), nodeDetails_(allocator), live_(allocator), poseDrawing_(allocator),
      liveCanvases_(allocator), tabs_(allocator), assetDrop_(allocator), checker_(allocator),
      saveQuestion_(allocator) {
}

AnimationGraphWindow::~AnimationGraphWindow() noexcept {
    Release();
}

Result<void> AnimationGraphWindow::Build(const AnimationGraphWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr || args.nodes == nullptr ||
        args.signatures == nullptr || args.kinds == nullptr || args.preferences == nullptr ||
        !args.commandSet) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 셸의 그래프 편집 기반이나 명령 셋이 없으면 되돌리기나 삭제 같은 기본 조작이 빠지므로 열지
    // 않는다.
    const AssetEditorArgs& editor = *args.editor;
    if (editor.graphs == nullptr || editor.graphCommands == nullptr || args.generic == nullptr ||
        args.graphEditor == nullptr || !args.nodes->IsReady()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (editor.bindings == nullptr || editor.details.document == nullptr ||
        editor.details.commands == nullptr || editor.details.object.IsNull() ||
        !editor.details.shaper || editor.details.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    documents_ = &args.nodes->Documents();
    kinds_ = args.kinds;
    assets_ = editor.details.assets;
    window_ = editor.window;
    shaper_ = editor.details.shaper;
    object_ = editor.details.object;
    Result<void> built = BuildDetails(args);
    if (built) {
        built = BuildGraph(args);
    }

    if (built) {
        built = BuildPoseWatch(args);
    }

    if (built) {
        built = BuildChecker(args);
    }

    if (built) {
        built = BuildFind(args);
    }

    if (built) {
        built = BuildMembers(args);
    }

    if (built) {
        built = BuildMessages(args);
    }

    if (built) {
        built = BuildPreview(args);
    }

    if (built) {
        built = BuildSlotManager(args);
    }

    if (built) {
        built = BuildDocks(args);
    }

    if (built) {
        built = FollowSelection(args);
    }

    if (built) {
        built = BuildApplying(args);
    }

    if (built) {
        built = preview_->Start(applying_, checker_);
    }

    if (built) {
        built = BuildNodeActions(args);
    }

    if (built) {
        built = BuildCommands(args);
    }

    if (built) {
        built = preview_->Connect(commands_);
    }

    if (built) {
        poseDrawing_.Start(watching_, *preview_->Panel()->Skeleton());
    }

    if (built) {
        auto related = MakeAnimationRelatedAssets(allocator_, *args.editor, args.relatedAssets,
                                                  preview_->Panel());
        if (related) {
            relatedAssets_ = Move(related.Value());
        } else {
            built = Result<void>::Failure(related.Error());
        }
    }

    if (!built) {
        Release();
        return built;
    }

    Update();
    return built;
}

Result<void> AnimationGraphWindow::BuildDetails(const AnimationGraphWindowArgs& args) noexcept {
    if (auto made = nodeDetails_.Initialize(); !made) {
        return made;
    }

    AssetDetailsArgs wiring = args.editor->details;
    wiring.instanceLayouts = nodeDetails_.Layouts();
    auto details = args.extensions->MakeAssetDetails(wiring);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    return Result<void>::Success();
}

Result<void> AnimationGraphWindow::BuildGraph(const AnimationGraphWindowArgs& args) noexcept {
    using namespace animation_graph_window;
    const AssetEditorArgs& editor = *args.editor;
    EditorPackageSet& packages = assets_->Packages();
    const DocumentId document = editor.details.document->Id();
    auto session = editor.graphs->Open(
        document, editor.details.object,
        MakeGraphBinding<AnimationGraph, &AnimationGraph::document, &AnimationGraph::layout>(
            args.nodes->Documents().Registry(), DocumentField, LayoutField));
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
        allocator_, allocator_, documents_->Names(), packages.Registry(), packages.Access());
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    // 여기부터 실패하면 Release가 캔버스에서 모델을 뗀다.
    asset_ = session.Value()->GetAssetId();
    model_ = Move(model.Value());
    clipboardText_ = Move(text.Value());
    visuals_ = args.nodes->Visuals();
    generic_ = args.generic;
    graphEditor_ = args.graphEditor;
    bindings_ = editor.bindings;
    if (auto started = live_.Start(SharedPtr<GraphViewModel>(model_), documents_->Catalog());
        !started) {
        return started;
    }

    if (auto built = BuildLive(args); !built) {
        return built;
    }

    return tabs_.Start(
        {.shaper = shaper_,
         .model = SharedPtr<GraphViewModel>(model_),
         .firstTab = AnimationGraphEditorGraphTab,
         .title = Text(GraphTabText),
         .icon = panel_icons::Graph,
         .graphEditor = graphEditor_,
         .bindings = bindings_,
         .equip =
             Delegate<Result<void>(GraphTab&)>::CreateRaw(this, &AnimationGraphWindow::EquipTab),
         .strip = Delegate<void(GraphTab&)>::CreateRaw(this, &AnimationGraphWindow::StripTab),
         .activeChanged =
             Delegate<void()>::CreateRaw(this, &AnimationGraphWindow::FollowActiveCanvas),
         .selectionChanged =
             Delegate<void()>::CreateRaw(this, &AnimationGraphWindow::OnGraphSelectionChanged)});
}

Result<void> AnimationGraphWindow::EquipTab(GraphTab& tab) noexcept {
    // 바뀐 답의 알림을 캔버스가 하나씩 받으므로 캔버스마다 따로 만든다.
    auto presenter =
        SharedPtr<AnimationGraphPresenter>::TryMake(allocator_, allocator_, documents_->Catalog());
    if (!presenter) {
        return Result<void>::Failure(presenter.Error());
    }

    // 처리기가 쥐는 탭의 주소는 StripTab까지 산다. 첫 탭은 Members와 명령보다 먼저 생기므로
    // 그것들은 부를 때 본다.
    GraphCanvas& canvas = *tab.Canvas();
    GraphTab* const shown = &tab;
    canvas.SetVisuals(visuals_);
    canvas.SetPinPresenter(SharedPtr<GraphPinPresenter>(Move(presenter.Value())));
    canvas.SetClipboard({.text = clipboardText_.Get(), .sourceAsset = asset_.value});
    canvas.SetOnNodeDoubleClicked(GraphCanvas::NodeDoubleClickedHandler::CreateLambda(
        [this, shown](Guid node) noexcept { OpenNode(*shown, node); }));
    canvas.SetDropHandler(
        {.over =
             Delegate<ui::DragOverReply(const GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
                 [this](const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
                     // 끄는 것의 종류가 달라 하나만 답한다.
                     const ui::DragOverReply reply =
                         members_ ? members_->JudgeDrop(spot, event) : ui::DragOverReply::Unhandled;
                     return reply != ui::DragOverReply::Unhandled ? reply
                                                                  : assetDrop_.Judge(spot, event);
                 }),
         .drop = Delegate<bool(const GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
             [this, shown](const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
                 GraphCanvas& target = *shown->Canvas();
                 const bool isDropped = (members_ && members_->DropMember(target, spot, event)) ||
                                        assetDrop_.Drop(target, spot, event);
                 if (isDropped) {
                     // Details가 놓은 노드를 보이게 한다.
                     tabs_.Activate(*shown);
                 }

                 return isDropped;
             }),
         .leave = Delegate<void(const ui::DragEvent&)>::CreateLambda(
             [this](const ui::DragEvent& event) noexcept {
                 if (members_) {
                     members_->LeaveDrop(event);
                 }

                 assetDrop_.Leave(event);
             }),
         .takesNodes = true});
    canvas.SetOnExtendContextMenu(GraphCanvas::ExtendContextMenuHandler::CreateLambda(
        [this](const GraphContextMenuContext& context, ui::MenuBuilder& menu) noexcept {
            if (commands_) {
                AnimationGraphNodeActions::AddMenuEntries(
                    WeakPtr<AnimationGraphNodeActions>(actions_), context, *commands_, menu);
            }
        }));
    if (auto commanded = canvas.SetCommands(generic_, graphEditor_, bindings_); !commanded) {
        return commanded;
    }

    auto live = SharedPtr<AnimationGraphLiveCanvas>::TryMake(allocator_, allocator_);
    if (!live) {
        return Result<void>::Failure(live.Error());
    }

    if (auto attached = live.Value()->Attach(tab, live_, *liveControl_, watching_, shaper_);
        !attached) {
        return attached;
    }

    if (auto added = liveCanvases_.TryPushBack(SharedPtr<AnimationGraphLiveCanvas>(live.Value()));
        !added) {
        live.Value()->Detach();
        return added;
    }

    // 뒤에 연 탭도 지금의 진단을 바로 보인다.
    return shownCheck_ != 0 ? canvas.SetDiagnostics(checker_.Diagnostics())
                            : Result<void>::Success();
}

void AnimationGraphWindow::StripTab(GraphTab& tab) noexcept {
    GraphCanvas& canvas = *tab.Canvas();
    canvas.SetClipboard({});
    canvas.SetDropHandler({});
    canvas.SetOnExtendContextMenu({});
    canvas.SetOnNodeDoubleClicked({});
    canvas.SetPinPresenter({});
    for (usize index = 0; index < liveCanvases_.Size(); ++index) {
        if (liveCanvases_[index]->IsOf(tab)) {
            liveCanvases_[index]->Detach();
            (void)liveCanvases_.TryRemoveAt(index);
            break;
        }
    }
}

void AnimationGraphWindow::FollowActiveCanvas() noexcept {
    if (released_) {
        return;
    }

    const SharedPtr<GraphCanvas>& canvas = tabs_.ActiveTab().Canvas();
    nodeDetails_.SetCanvas(canvas);
    if (find_) {
        // 모델이 같아 구독을 바꾸지 않으므로 실패하지 않는다.
        (void)find_->Connect(canvas);
    }

    OnGraphSelectionChanged();
}

void AnimationGraphWindow::OnGraphSelectionChanged() noexcept {
    if (released_) {
        return;
    }

    nodeDetails_.OnGraphSelectionChanged();
    watching_->NoteSelectionChanged();
    if (members_) {
        members_->OnGraphSelectionChanged();
    }
}

Result<void> AnimationGraphWindow::BuildChecker(const AnimationGraphWindowArgs& args) noexcept {
    if (auto started = checker_.Start({.packages = &assets_->Packages(),
                                       .nodes = documents_,
                                       .signatures = args.signatures,
                                       .applied = args.editor->appliedEdits,
                                       .document = args.editor->details.document,
                                       .model = model_,
                                       .asset = asset_,
                                       .object = object_});
        !started) {
        return started;
    }

    // 붙잡을 때 쓰는 첫 미리 보기에 지금 프로그램이 들게 먼저 검사한다. 검사하지 못해도 창은 연다.
    (void)checker_.CheckNow();
    return Result<void>::Success();
}

Result<void> AnimationGraphWindow::BuildFind(const AnimationGraphWindowArgs& args) noexcept {
    auto find =
        SharedPtr<GraphFindResults>::TryMake(allocator_, allocator_, args.editor->details.shaper);
    if (!find) {
        return Result<void>::Failure(find.Error());
    }

    if (auto ready = find.Value()->Initialize(); !ready) {
        return ready;
    }

    find_ = Move(find.Value());
    find_->SetReveal(Delegate<SharedPtr<GraphCanvas>(Guid)>::CreateRaw(&tabs_, &GraphTabs::Reveal));
    return find_->Connect(tabs_.ActiveTab().Canvas());
}

Result<void> AnimationGraphWindow::BuildMembers(const AnimationGraphWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    auto members = SharedPtr<AnimationGraphMembersView>::TryMake(allocator_, allocator_,
                                                                 editor.details.shaper);
    if (!members) {
        return Result<void>::Failure(members.Error());
    }

    members_ = Move(members.Value());
    ShowAssetName();
    if (auto started = members_->Start(
            {.packages = &assets_->Packages(),
             .nodes = documents_,
             .edits = editor.details.commands,
             .graphs = editor.graphCommands,
             .signatures = args.signatures,
             .model = model_,
             .active = tabs_.Active(),
             .live = &live_,
             .asset = asset_,
             .object = object_,
             .generic = args.generic,
             .bindings = editor.bindings,
             .notify = Delegate<void(Text&&, Text&&)>::CreateRaw(
                 this, &AnimationGraphWindow::NotifyProblem),
             .showReferences = Delegate<void(Span<const Guid>)>::CreateRaw(
                 this, &AnimationGraphWindow::ShowReferences),
             .reveal =
                 Delegate<SharedPtr<GraphCanvas>(Guid)>::CreateRaw(&tabs_, &GraphTabs::Reveal),
             .openGraph = Delegate<bool(Guid, bool)>::CreateRaw(&tabs_, &GraphTabs::Open)});
        !started) {
        return started;
    }

    return assetDrop_.Start({.target = {.packages = &assets_->Packages(),
                                        .nodes = documents_,
                                        .edits = editor.details.commands,
                                        .graphs = editor.graphCommands,
                                        .model = model_,
                                        .object = object_},
                             .signatures = args.signatures,
                             .asset = asset_,
                             .notify = Delegate<void(Text&&, Text&&)>::CreateRaw(
                                 this, &AnimationGraphWindow::NotifyProblem)});
}

Result<void> AnimationGraphWindow::BuildMessages(const AnimationGraphWindowArgs& args) noexcept {
    auto messages = UniquePtr<AnimationGraphMessages>::TryMake(
        allocator_, allocator_, tabs_.Active(),
        AnimationGraphMessages::RevealHandler::CreateRaw(&tabs_, &GraphTabs::Reveal));
    auto view = SharedPtr<MessageLogListView>::TryMake(allocator_, allocator_);
    if (!messages || !view) {
        return Result<void>::Failure(!messages ? messages.Error() : view.Error());
    }

    if (auto ready = view.Value()->Initialize(
            {.shaper = args.editor->details.shaper,
             .platform = {.writeClipboardText = &platform::WriteClipboardText},
             .hasFilter = false,
             .emptyText = Text(animation_graph_window::NoMessagesText)});
        !ready) {
        return ready;
    }

    messages_ = Move(messages.Value());
    messagesView_ = Move(view.Value());
    messagesView_->SetSource(messages_.Get());
    return Result<void>::Success();
}

Result<void> AnimationGraphWindow::BuildSlotManager(const AnimationGraphWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    auto panel = SharedPtr<AnimationSlotManagerPanel>::TryMake(allocator_, allocator_, shaper_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    slotManager_ = Move(panel.Value());
    auto started =
        slotManager_->Start({.packages = &assets_->Packages(),
                             .history = &editor.details.document->History(),
                             .window = window_,
                             .kinds = kinds_,
                             .shell = editor.preview.commands,
                             .platform = {.readClipboardText = &platform::ReadClipboardText,
                                          .writeClipboardText = &platform::WriteClipboardText}});
    if (started) {
        ShowSkeletonSlots();
    }

    return started;
}

void AnimationGraphWindow::ShowSkeletonSlots() noexcept {
    EditorPackageSet& packages = assets_->Packages();
    ObjectHandle skeleton{};
    const auto read = ReadObject<AnimationGraph>(packages.Registry(), packages.Access(), object_,
                                                 [&](const AnimationGraph& graph) noexcept {
                                                     skeleton = graph.skeleton.Handle();
                                                     return Result<void>::Success();
                                                 });
    if (read) {
        slotManager_->SetSkeleton(skeleton);
    }
}

void AnimationGraphWindow::OpenSlotManager(Name slot) noexcept {
    if (released_ || !docks_) {
        return;
    }

    if (auto opened = docks_->InvokeTab(AnimationGraphEditorSlotManagerTab); !opened) {
        Log::Error(LogEditorAnimation, "The Slot Manager tab could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return;
    }

    ShowSkeletonSlots();
    if (!slot.IsNone()) {
        slotManager_->SelectSlot(slot);
    }
}

bool AnimationGraphWindow::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    if (released_ || assets_ == nullptr || documents_ == nullptr) {
        Log::Error(LogEditorAnimation,
                   "The animation graph window was released before its self check");
        return false;
    }

    return RunAnimationGraphSelfCheck({.allocator = allocator_,
                                       .window = *this,
                                       .assets = *assets_,
                                       .nodes = *documents_,
                                       .object = object_,
                                       .asset = asset_},
                                      context);
}

Result<void> AnimationGraphWindow::AskBeforeSave(AssetEditorCloseReply&& reply) noexcept {
    if (released_ || !docks_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return saveQuestion_.Ask(*docks_, shaper_,
                             {.packages = &assets_->Packages(),
                              .window = window_,
                              .object = object_,
                              .type = ObjectTypeIdOf<AnimationGraph>()},
                             Move(reply));
}

Result<void> AnimationGraphWindow::BuildDocks(const AnimationGraphWindowArgs& args) noexcept {
    using namespace animation_graph_window;
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper);
    const Tab tabs[] = {
        {AnimationGraphEditorViewportTab, ViewportTabText, panel_icons::Viewport,
         preview_->Element()},
        {AnimationGraphEditorMembersTab, MembersTabText, panel_icons::Members,
         SharedPtr<ui::Element>(members_)},
        {AnimationGraphEditorDetailsTab, DetailsTabText, panel_icons::Details, details_.element,
         details_.lease},
        {AnimationGraphEditorPreviewParametersTab, PreviewParametersTabText,
         panel_icons::Parameters, SharedPtr<ui::Element>(previewParameters_)},
        {AnimationGraphEditorCurvesTab, CurvesTabText, CurvesTabIcon,
         SharedPtr<ui::Element>(curves_)},
        {AnimationGraphEditorPoseWatchTab, PoseWatchTabText, PoseWatchTabIcon,
         SharedPtr<ui::Element>(poseWatch_)},
        {AnimationGraphEditorMessagesTab, MessagesTabText, panel_icons::MessageLog,
         SharedPtr<ui::Element>(messagesView_)},
        {AnimationGraphEditorFindResultsTab, FindResultsTabText, panel_icons::FindResults,
         SharedPtr<ui::Element>(find_)},
        {AnimationGraphEditorSlotManagerTab,
         AnimationSlotManagerTitle,
         {},
         SharedPtr<ui::Element>(slotManager_)},
    };
    Result<void> ready = tabs_.Register(docks.Value());
    for (const Tab& tab : tabs) {
        if (ready) {
            ready = AddTab(allocator_, area, shaper, tab);
        }
    }

    if (ready) {
        ready = BuildSkeletonTree(args, area);
    }

    if (ready) {
        ready = PlaceTabs(area);
    }

    if (ready) {
        ready = BuildAssetList(args, area);
    }

    if (ready) {
        ready = BuildPreviewScene(args, area);
    }

    if (ready) {
        docks_ = Move(docks.Value());
        ConnectPreviewScene();
    }

    return ready;
}

Result<void> AnimationGraphWindow::BuildAssetList(const AnimationGraphWindowArgs& args,
                                                  ui::DockManager& area) noexcept {
    ShellAssetBrowsing* const browsing = args.editor->details.browsing;
    if (browsing == nullptr || !browsing->CanMakeAssetPicker()) {
        Log::Warning(LogEditorAnimation,
                     "The animation graph editor has no Asset Browser tab because the shell has no "
                     "asset picker");
        return Result<void>::Success();
    }

    auto made = SharedPtr<AnimationGraphAssetList>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    assetList_ = Move(made.Value());
    Result<void> ready = assetList_->Start(
        {.browsing = browsing,
         .assets = assets_,
         .shaper = shaper_,
         .asset = asset_,
         .object = object_,
         .open = Delegate<void(AssetId)>::CreateRaw(this, &AnimationGraphWindow::OpenAsset)});
    if (ready) {
        ready = assetList_->AddTab(area);
    }

    if (ready) {
        ready = area.Dock(AnimationGraphEditorAssetBrowserTab,
                          AnimationGraphEditorPreviewParametersTab, ui::DockSide::Center);
    }

    return ready ? area.ActivateTab(AnimationGraphEditorPreviewParametersTab) : Move(ready);
}

Result<void> AnimationGraphWindow::PlaceTabs(ui::DockManager& area) noexcept {
    using namespace animation_graph_window;
    Result<void> ready = area.OpenTab(AnimationGraphEditorGraphTab);
    if (ready) {
        // 비율은 창 전체의 것이다. 그다음에 붙는 왼쪽 기둥이 줄이는 만큼 미리 키운다.
        ready = area.DockAtEdge(AnimationGraphEditorDetailsTab, ui::DockSide::Right,
                                DetailsShare / (1.0f - LeftShare));
    }

    if (ready) {
        ready = area.DockAtEdge(AnimationGraphEditorViewportTab, ui::DockSide::Left, LeftShare);
    }

    if (ready) {
        ready = area.Dock(AnimationGraphEditorMembersTab, AnimationGraphEditorViewportTab,
                          ui::DockSide::Bottom, MembersShare);
    }

    if (ready) {
        ready = area.Dock(AnimationGraphEditorPoseWatchTab, AnimationGraphEditorMembersTab,
                          ui::DockSide::Center);
    }

    if (ready) {
        ready = area.ActivateTab(AnimationGraphEditorMembersTab);
    }

    if (ready) {
        ready = area.Dock(AnimationGraphEditorPreviewParametersTab, AnimationGraphEditorDetailsTab,
                          ui::DockSide::Bottom, PreviewParametersShare);
    }

    // 같은 자리를 정한 탭은 열 때 한 묶음이 된다.
    if (ready) {
        ready = area.SetClosedPlace(AnimationGraphEditorMessagesTab, AnimationGraphEditorGraphTab,
                                    ui::DockSide::Bottom, BottomShare);
    }

    if (ready) {
        ready =
            area.SetClosedPlace(AnimationGraphEditorFindResultsTab, AnimationGraphEditorGraphTab,
                                ui::DockSide::Bottom, BottomShare);
    }

    if (ready) {
        ready = area.SetClosedPlace(AnimationGraphEditorSlotManagerTab,
                                    AnimationGraphEditorPreviewParametersTab, ui::DockSide::Center);
    }

    if (ready) {
        ready = area.SetClosedPlace(AnimationGraphEditorCurvesTab, AnimationGraphEditorMembersTab,
                                    ui::DockSide::Center);
    }

    if (ready) {
        ready = area.SetClosedPlace(AnimationGraphEditorSkeletonTreeTab,
                                    AnimationGraphEditorMembersTab, ui::DockSide::Center);
    }

    if (ready) {
        ready = area.SetHideTabWell(AnimationGraphEditorGraphTab, true);
    }

    return ready ? area.SetHideTabWell(AnimationGraphEditorViewportTab, true) : Move(ready);
}

Result<void> AnimationGraphWindow::FollowSelection(const AnimationGraphWindowArgs& args) noexcept {
    if (!details_.retarget.IsBound()) {
        // 대상을 바꾸지 못하는 세부 내용이면 늘 에셋을 보인다.
        Log::Warning(LogEditorAnimation,
                     "The asset details cannot change their target; the animation graph editor "
                     "shows no node properties");
        return Result<void>::Success();
    }

    return nodeDetails_.Start({.editor = args.editor,
                               .packages = &assets_->Packages(),
                               .nodes = documents_,
                               .signatures = args.signatures,
                               .model = SharedPtr<GraphViewModel>(model_),
                               .canvas = tabs_.ActiveTab().Canvas(),
                               .docks = docks_,
                               .members = members_,
                               .content = &details_,
                               .asset = asset_,
                               .notify = Delegate<void(Text&&, Text&&)>::CreateRaw(
                                   this, &AnimationGraphWindow::NotifyProblem),
                               .openSlotManager = Delegate<void(Name)>::CreateRaw(
                                   this, &AnimationGraphWindow::OpenSlotManager),
                               .openGraph = Delegate<void(Guid)>::CreateLambda(
                                   [this](Guid graph) noexcept { (void)Navigator().Open(graph); }),
                               .editBlendGraph = Delegate<void()>::CreateLambda([this]() noexcept {
                                   if (actions_) {
                                       actions_->Run(AnimationGraphNodeAction::EditBlendGraph);
                                   }
                               })});
}

Result<void> AnimationGraphWindow::BuildApplying(const AnimationGraphWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationGraphApplying>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 두 처리기는 Release가 Stop을 부를 때 놓인다.
    applying_ = Move(made.Value());
    return applying_->Start(
        {.edits = args.editor->appliedEdits,
         .packages = &assets_->Packages(),
         .nodes = documents_,
         .signatures = args.signatures,
         .checker = &checker_,
         .window = window_,
         .asset = asset_,
         .object = object_,
         .shaper = args.editor->details.shaper,
         .anchor = WeakPtr<ui::Element>(SharedPtr<ui::Element>(docks_)),
         .readName = Delegate<Result<void>(String&)>::CreateLambda([this](String& out) noexcept {
             return ReadAssetName(assets_->Packages(), asset_, out, allocator_);
         }),
         .showMessages = Delegate<void()>::CreateLambda([this]() noexcept { OpenMessages(); })});
}

Result<void> AnimationGraphWindow::BuildNodeActions(const AnimationGraphWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationGraphNodeActions>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 처리기는 Release가 Stop을 부를 때 놓인다.
    actions_ = Move(made.Value());
    return actions_->Start(
        {.active = tabs_.Active(),
         .packages = &assets_->Packages(),
         .nodes = documents_,
         .signatures = args.signatures,
         .live = liveControl_.Get(),
         .watching = watching_.Get(),
         .asset = asset_,
         .shaper = args.editor->details.shaper,
         .openAsset = Delegate<void(AssetId)>::CreateRaw(this, &AnimationGraphWindow::OpenAsset),
         .openGraph = Delegate<void(Guid)>::CreateLambda(
             [this](Guid graph) noexcept { (void)Navigator().Open(graph); }),
         .notify = Delegate<void(Text&&, Text&&, ui::NotificationCompletionState)>::CreateRaw(
             this, &AnimationGraphWindow::Notify)});
}

Result<void> AnimationGraphWindow::BuildCommands(const AnimationGraphWindowArgs& args) noexcept {
    using namespace animation_graph_window;
    Name homeTypes[HomeKeyCount];
    for (usize index = 0; index < HomeKeyCount; ++index) {
        homeTypes[index] = documents_->Catalog().FindName(HomeKeys[index]);
    }

    auto commands = MakeAnimationGraphCommandList(
        allocator_, {.set = args.commandSet,
                     .bindings = args.editor->bindings,
                     .active = tabs_.Active(),
                     .docks = WeakPtr<ui::DockManager>(docks_),
                     .find = WeakPtr<GraphFindResults>(find_),
                     .applying = WeakPtr<AnimationGraphApplying>(applying_),
                     .actions = WeakPtr<AnimationGraphNodeActions>(actions_),
                     .preview = WeakPtr<AnimationGraphPreview>(preview_),
                     .live = WeakPtr<AnimationGraphLiveControl>(liveControl_),
                     .homeTypes = homeTypes});
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

void AnimationGraphWindow::Update() noexcept {
    if (released_ || !applying_) {
        return;
    }

    // 탭의 제목이 에셋의 이름을 쓴다.
    ShowAssetName();
    // 사라진 그래프의 탭을 먼저 없앤다. 나머지는 활성 캔버스를 본다.
    tabs_.Update();
    checker_.Update();
    ShowCheck();
    applying_->Update();
    ShowLive();
    members_->Update();
    nodeDetails_.Update();
    actions_->Update();
    preview_->Update();
    previewParameters_->Update();
    UpdateCurves();
    UpdatePoseWatch();
    if (outerBox_) {
        outerBox_->Update();
    }

    ShowSkeletonSlots();
    slotManager_->Update();
    if (assetList_) {
        assetList_->Update(*docks_);
    }
}

bool AnimationGraphWindow::NeedsUpdate() const noexcept {
    return !released_ && applying_ &&
           (!isNamed_ || namedRevision_ != assets_->Revision() || tabs_.NeedsUpdate() ||
            checker_.NeedsUpdate() || checker_.CheckCount() != shownCheck_ ||
            applying_->NeedsUpdate() || NeedsLive() || members_->NeedsUpdate() ||
            nodeDetails_.NeedsUpdate() || actions_->NeedsUpdate() || preview_->NeedsUpdate() ||
            previewParameters_->NeedsUpdate() || NeedsCurves() || NeedsPoseWatch() ||
            slotManager_->NeedsUpdate() || (outerBox_ && outerBox_->NeedsUpdate()) ||
            (assetList_ && assetList_->NeedsUpdate(*docks_)));
}

void AnimationGraphWindow::ShowCheck() noexcept {
    if (checker_.CheckCount() == shownCheck_) {
        return;
    }

    shownCheck_ = checker_.CheckCount();
    // 검사기의 표는 다음 검사에서 비워진다. 캐릭터는 그동안에도 이 프로그램을 재생할 수 있다.
    if (auto kept = live_.Maps().Add(checker_.Map()); !kept) {
        Log::Warning(LogEditorAnimation,
                     "The nodes of the animation graph {Asset} could not be kept for showing the "
                     "running state ({Error})",
                     asset_, ErrorCodeName(kept.Error()));
    }

    Result<void> shown = Result<void>::Success();
    if (checker_.DiagnosticsRevision() != shownDiagnostics_) {
        // 표지를 바꾸면 노드를 다시 만들므로 진단이 바뀐 때만 준다.
        for (usize index = 0; index < tabs_.Count(); ++index) {
            auto set = tabs_.At(index).Canvas()->SetDiagnostics(checker_.Diagnostics());
            shown = shown ? Move(set) : Move(shown);
        }

        shownDiagnostics_ = shown ? checker_.DiagnosticsRevision() : shownDiagnostics_;
    }

    const Result<void> listed = messages_->Show(checker_);
    messagesView_->Refresh();
    if (!shown || !listed) {
        Log::Warning(LogEditorAnimation,
                     "The messages of the animation graph {Asset} could not be shown ({Error})",
                     asset_, ErrorCodeName(!shown ? shown.Error() : listed.Error()));
    }
}

void AnimationGraphWindow::OpenMessages() noexcept {
    if (!docks_) {
        return;
    }

    if (auto opened = docks_->InvokeTab(AnimationGraphEditorMessagesTab); !opened) {
        Log::Error(LogEditorAnimation, "The Messages tab could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
    }
}

void AnimationGraphWindow::ShowReferences(Span<const Guid> nodes) noexcept {
    Result<void> shown = find_->ShowNodes(nodes);
    if (shown) {
        shown = docks_->InvokeTab(AnimationGraphEditorFindResultsTab);
    }

    if (!shown) {
        Log::Error(LogEditorAnimation,
                   "The references in the animation graph {Asset} could not be shown ({Error})",
                   asset_, ErrorCodeName(shown.Error()));
    }
}

void AnimationGraphWindow::ShowAssetName() noexcept {
    const uint64 revision = assets_->Revision();
    if (isNamed_ && namedRevision_ == revision) {
        return;
    }

    // 색인에서 잠시 빠진 에셋(이름을 바꾸는 중)이면 앞의 이름을 둔다.
    isNamed_ = true;
    namedRevision_ = revision;
    String name(allocator_);
    if (ReadAssetName(assets_->Packages(), asset_, name, allocator_)) {
        tabs_.SetDocumentName(Text::FromValue(name.View()));
        members_->SetAssetName(name.View());
        watching_->SetAssetName(name.View());
    }
}

void AnimationGraphWindow::OpenNode(GraphTab& tab, Guid node) noexcept {
    if (tab.Navigator().Enter(node)) {
        return;
    }

    const auto state = ReadAliasedState(*tab.Canvas(), node);
    if (state && !(state.Value() == Guid{})) {
        (void)tab.Canvas()->JumpToNode(state.Value());
        return;
    }

    auto asset = actions_->ReadNodeAsset(node);
    if (!asset) {
        Log::Warning(LogEditorAnimation,
                     "The node of the animation graph {Asset} could not be read ({Error})", asset_,
                     ErrorCodeName(asset.Error()));
    } else if (!asset.Value().IsNull()) {
        OpenAsset(asset.Value());
    }
}

Result<Guid> AnimationGraphWindow::ReadAliasedState(const GraphCanvas& canvas,
                                                    Guid node) const noexcept {
    using Found = Result<Guid>;
    auto read = canvas.Model()->Read();
    if (!read) {
        return Found::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(canvas.Graph());
    const nodegraph::GraphNode* const alias =
        graph != nullptr ? view.FindNode(*graph, node) : nullptr;
    const AnimationGraphCatalog& catalog = documents_->Catalog();
    const AnimationNodeType* const type = alias != nullptr ? catalog.Find(alias->type) : nullptr;
    if (type == nullptr || type->kind != AnimationNodeKind::StateAlias) {
        return Found::Success(Guid{});
    }

    Array<Guid> states(allocator_);
    if (auto collected = CollectAliasedAnimationStates(view, catalog, graph->id, *alias, states);
        !collected) {
        return Found::Failure(collected.Error());
    }

    return Found::Success(states.Size() == 1 ? states[0] : Guid{});
}

void AnimationGraphWindow::OpenAsset(AssetId asset) noexcept {
    const AssetIndex* index = assets_->Packages().Index();
    auto entry = index != nullptr ? index->FindById(asset)
                                  : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    if (!entry) {
        NotifyOpenFailed({}, entry.Error());
        return;
    }

    // 여는 동안 색인이 바뀔 수 있어 먼저 옮겨 적는다.
    const TypeId type = entry.Value()->type;
    String name(allocator_);
    auto path = ParseLogicalPath(allocator_, entry.Value()->path.View());
    const Result<void> named =
        path ? name.TryAssign(path.Value().Name()) : Result<void>::Failure(path.Error());
    if (!named) {
        NotifyOpenFailed({}, named.Error());
        return;
    }

    if (kinds_->CanOpen(type)) {
        // 실패는 여는 쪽이 알린다(AssetOpener).
        (void)kinds_->Open(type, asset);
        return;
    }

    NotifyOpenFailed(name.View(), ErrorCode::Unsupported);
}

void AnimationGraphWindow::NotifyOpenFailed(StringView name, ErrorCode error) noexcept {
    using namespace animation_graph_window;
    Log::Error(LogEditorAnimation,
               "The asset '{Name}' could not be opened from the animation graph {Asset} "
               "({Error})",
               name, asset_, ErrorCodeName(error));
    if (name.IsEmpty() && error == ErrorCode::NotFound) {
        NotifyProblem(Text(MissingAssetText), Text());
        return;
    }

    NotifyProblem(name.IsEmpty() ? Text(UnnamedOpenFailedText)
                                 : Text::Format(OpenFailedText, {{"Name", Text::FromValue(name)}}),
                  Text::FromValue(ErrorCodeName(error)));
}

void AnimationGraphWindow::NotifyProblem(Text&& text, Text&& detail) noexcept {
    Notify(Move(text), Move(detail), ui::NotificationCompletionState::Fail);
}

void AnimationGraphWindow::Notify(Text&& text, Text&& detail,
                                  ui::NotificationCompletionState state) noexcept {
    if (window_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Move(text);
    info.subText = Move(detail);
    info.defaultState = state;
    window_->Notify(Move(info), true);
}

void AnimationGraphWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    if (const SharedPtr<RelatedAssetBar> related = Move(relatedAssets_)) {
        related->Release();
    }

    // 세부 내용이 열린 끌기를 닫으며 문서에 쓸 수 있어 다른 것보다 먼저 놓는다(24.4절). 그동안의
    // 선택 알림은 released_가 막는다.
    if (actions_) {
        actions_->Stop();
    }

    if (members_) {
        members_->Stop();
    }

    assetDrop_.Stop();
    if (assetList_) {
        assetList_->Stop();
    }

    saveQuestion_.Cancel();
    if (slotManager_) {
        slotManager_->Stop();
    }

    nodeDetails_.Stop();

    if (details_.release.IsBound()) {
        const Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    details_.retarget = {};
    nodeDetails_.Release();
    // 미리 보기 에셋을 놓기 전에 그것을 재생하는 캐릭터를 없앤다.
    ReleasePreview();
    if (applying_) {
        applying_->Stop();
    }

    checker_.Stop();
    if (messagesView_) {
        messagesView_->SetSource(nullptr);
    }

    messages_.Reset();
    if (find_) {
        // 떼기만 하므로 실패하지 않는다.
        find_->SetReveal({});
        (void)find_->Connect({});
    }

    if (poseWatch_) {
        poseWatch_->Release();
    }

    if (watching_) {
        watching_->Stop();
    }

    // 캔버스는 독 영역의 탭 생성기가 쥐어 이 객체보다 오래 산다. 문맥과 모델에서 먼저 뗀다.
    tabs_.Stop();
    if (liveControl_) {
        liveControl_->Stop();
    }

    live_.Stop();
    clipboardText_.Reset();
    visuals_.Reset();
    generic_ = nullptr;
    graphEditor_ = nullptr;
    bindings_ = nullptr;
    model_.Reset();
    documents_ = nullptr;
    kinds_ = nullptr;
    assets_ = nullptr;
    window_ = nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
