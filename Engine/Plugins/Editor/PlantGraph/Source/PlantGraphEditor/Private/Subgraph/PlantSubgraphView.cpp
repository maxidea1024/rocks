#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantSubgraphView.h"

#include "../Instance/PlantInstanceLayout.h"
#include "../PlantGraphEditorLog.h"
#include "PlantGraphNavigator.h"
#include "PlantSubgraphPins.h"
#include "PlantSubgraphPresenter.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDropHandler.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphRecord.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral SubgraphPinsUpdatedText =
    Loc("PlantGraphEditor.SubgraphPins.Updated",
        "{Count, plural, one {# node was} other {# nodes were}} updated to match the inputs and "
        "outputs of the plant graphs");

} // namespace

PlantSubgraphView::PlantSubgraphView(Allocator& allocator) noexcept
    : allocator_(allocator), graphs_(allocator), drop_(allocator), values_(allocator) {
}

PlantSubgraphView::~PlantSubgraphView() noexcept {
    Stop();
}

Result<void> PlantSubgraphView::Start(Args&& args) noexcept {
    if (!args.canvas || !args.model || args.assets == nullptr || args.document == nullptr ||
        args.nodes == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto presenter = SharedPtr<PlantSubgraphPresenter>::TryMake(allocator_, allocator_,
                                                                *args.assets, *args.nodes);
    auto pins =
        UniquePtr<PlantSubgraphPins>::TryMake(allocator_, allocator_, *args.assets, *args.nodes);
    auto rows = SharedPtr<PlantInstanceLayout>::TryMake(allocator_, allocator_);
    if (!presenter || !pins || !rows) {
        return Result<void>::Failure(!presenter ? presenter.Error()
                                     : !pins    ? pins.Error()
                                                : rows.Error());
    }

    args_ = Move(args);
    presenter_ = Move(presenter.Value());
    pins_ = Move(pins.Value());
    titledRevision_ = args_.assets->Revision();
    values_.Connect({.model = args_.model,
                     .assets = args_.assets,
                     .document = args_.document,
                     .nodes = args_.nodes,
                     .pins = pins_.Get()});
    valueRows_ = Move(rows.Value());
    valueRows_->Start(values_);
    if (auto started = graphs_.Start(args_.canvas); !started) {
        return started;
    }

    args_.canvas->SetPinPresenter(SharedPtr<editor::GraphPinPresenter>(presenter_));
    args_.canvas->SetOnNodeDoubleClicked(
        editor::GraphCanvas::NodeDoubleClickedHandler::CreateLambda(
            [this](Guid node) noexcept { Enter(node); }));
    return StartDrop();
}

Result<void> PlantSubgraphView::StartDrop() noexcept {
    drop_.Start({.model = SharedPtr<editor::GraphViewModel>(args_.model),
                 .canvas = WeakPtr<editor::GraphCanvas>(args_.canvas),
                 .assets = args_.assets,
                 .nodes = args_.nodes,
                 .pins = pins_.Get(),
                 .self = args_.self});
    args_.canvas->SetDropHandler(
        {.over = Delegate<ui::DragOverReply(const editor::GraphDropSpot&, const ui::DragEvent&)>::
             CreateLambda(
                 [this](const editor::GraphDropSpot&, const ui::DragEvent& event) noexcept {
                     return drop_.Judge(event);
                 }),
         .drop = Delegate<bool(const editor::GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
             [this](const editor::GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
                 return drop_.Drop(spot, event);
             }),
         .leave = Delegate<void(const ui::DragEvent&)>::CreateLambda(
             [this](const ui::DragEvent& event) noexcept { drop_.Leave(event); })});
    return Result<void>::Success();
}

void PlantSubgraphView::Stop() noexcept {
    if (valueRows_) {
        valueRows_->Stop();
        valueRows_.Reset();
    }

    values_.Release();
    graphs_.Stop();
    drop_.Stop();
    if (args_.canvas) {
        args_.canvas->SetDropHandler({});
        args_.canvas->SetOnNodeDoubleClicked({});
        args_.canvas->SetPinPresenter({});
    }

    if (presenter_) {
        presenter_->Stop();
        presenter_.Reset();
    }

    pins_.Reset();
    args_ = {};
}

void PlantSubgraphView::Update() noexcept {
    if (!pins_) {
        return;
    }

    if (titledRevision_ != args_.assets->Revision()) {
        titledRevision_ = args_.assets->Revision();
        // 그래프의 이름이 바뀌었을 수 있다.
        args_.canvas->RefreshPinPresentation();
    }

    pins_->Follow();
    UpdatePins();
    UpdateValues();
}

void PlantSubgraphView::UpdatePins() noexcept {
    if (args_.model->IsReadOnly() || !pins_->HasWork(args_.document->Revision()) ||
        args_.canvas->EditBusy() || args_.document->OpenDrags() != 0) {
        return;
    }

    const Result<usize> fixed = pins_->Update(*args_.model, args_.document->Revision());
    if (!fixed) {
        Log::Error(LogPlantGraphEditor,
                   "The Subgraph nodes of the plant graph {Asset} could not be updated ({Error})",
                   args_.self, ErrorCodeName(fixed.Error()));
        return;
    }

    if (fixed.Value() != 0 && args_.window != nullptr) {
        ui::NotificationInfo notice(allocator_);
        notice.text = Text::Format(Text(SubgraphPinsUpdatedText),
                                   {{"Count", static_cast<uint64>(fixed.Value())}});
        args_.window->Notify(Move(notice), false);
    }
}

void PlantSubgraphView::UpdateValues() noexcept {
    const PlantOverrideEditing::Seen seen = values_.Poll();
    if (seen != PlantOverrideEditing::Seen::Nothing) {
        valueRows_->SyncCells();
    }

    areRowsStale_ = areRowsStale_ || seen == PlantOverrideEditing::Seen::Rows;
    // 끄는 칸을 다시 지으면 끌기가 끊긴다.
    if (areRowsStale_ && !values_.IsDragging()) {
        areRowsStale_ = false;
        valueRows_->Refresh();
    }
}

bool PlantSubgraphView::NeedsFrames() const noexcept {
    return pins_ && ((!args_.model->IsReadOnly() && pins_->HasWork(args_.document->Revision())) ||
                     areRowsStale_ || values_.NeedsPoll());
}

Result<void> PlantSubgraphView::AddValueRows(editor::InspectorLayoutBuilder& layout,
                                             const editor::GraphNodePlace& place) noexcept {
    if (!valueRows_) {
        return Result<void>::Success();
    }

    values_.Show(place);
    areRowsStale_ = false;
    return valueRows_->Customize(layout);
}

Result<void> PlantSubgraphView::Adjust(editor::GraphNodePropertyChange& change) noexcept {
    return pins_ ? pins_->Adjust(change) : Result<void>::Success();
}

void PlantSubgraphView::Enter(Guid node) noexcept {
    AssetId opened{};
    {
        auto read = args_.model->Read();
        if (!read) {
            return;
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const nodegraph::Graph* const graph = view.FindGraph(args_.canvas->Graph());
        const nodegraph::GraphNode* const found =
            graph != nullptr ? view.FindNode(*graph, node) : nullptr;
        if (found == nullptr) {
            return;
        }

        if (found->type == args_.nodes->Catalog().TypeName(PlantSubgraphNodeType)) {
            EditorPackageSet& packages = args_.assets->Packages();
            PlantSubgraphSettings settings(allocator_);
            if (LoadPlantSubgraph(packages.Registry(), packages.Access(), *found, settings)) {
                opened = settings.graph.asset;
            }
        } else if (args_.nodes->Registry().IsBoundary(found->type)) {
            // 읽는 것을 놓은 뒤에 옮긴다.
            node = {};
        }
    }

    if (!opened.IsNull()) {
        if (args_.navigator != nullptr && args_.navigator->CanOpen(opened)) {
            args_.navigator->Open({.asset = opened});
        }
    } else if (node == Guid{}) {
        (void)graphs_.GoToParent();
    } else {
        (void)graphs_.Enter(node);
    }
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
