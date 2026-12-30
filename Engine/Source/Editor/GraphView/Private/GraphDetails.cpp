#include <GraphView/GraphDetails.h>

#include "GraphViewLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphDocument.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 노드 편집이 거절됐을 때의 알림이다.
constexpr TextLiteral NodeEditRejectedText =
    Loc("GraphView.Details.EditRejected", "The node could not be changed");

} // namespace

GraphDetails::GraphDetails(Allocator& allocator) noexcept : allocator_(allocator), tab_(allocator) {
}

GraphDetails::~GraphDetails() noexcept {
    Stop();
}

Result<void> GraphDetails::Start(GraphDetailsArgs&& args) noexcept {
    if (nodes_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.graphs == nullptr || args.commands == nullptr || !args.canvas || !args.docks ||
        args.tab.IsEmpty() || args.content == nullptr || !args.content->retarget.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = tab_.TryAssign(args.tab); !copied) {
        return copied;
    }

    auto nodes =
        UniquePtr<GraphNodeEditing>::TryMake(allocator_, allocator_, *args.graphs, *args.commands);
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    if (auto started = nodes.Value()->Start(args.document, args.object); !started) {
        return started;
    }

    args_ = Move(args);
    args_.tab = tab_.View();
    nodes_ = Move(nodes.Value());
    nodes_->SetOnPending(
        GraphNodeEditing::PendingHandler::CreateLambda([this]() noexcept { Schedule(); }));
    nodes_->SetOnPropertyChange(Move(args_.propertyChange));
    // 거절된 편집은 값만 되돌아가 보이므로 알린다.
    nodes_->SetOnRejected(GraphNodeEditing::RejectedHandler::CreateLambda(
        [this](StringView, const CommandResult& result) noexcept { NotifyRejected(result); }));
    running_ = true;
    return Result<void>::Success();
}

void GraphDetails::Stop() noexcept {
    running_ = false;
    selectionPending_ = false;
    placed_ = {};
    timer_.Reset();
    if (nodes_) {
        // 세부 내용이 열린 끌기를 닫으며 낼 통지가 새 예약을 걸지 않게 한다. 속성 처리기는
        // 남긴다: 그 끌기의 마지막 값도 같은 규칙으로 써야 한다.
        nodes_->SetOnPending({});
        nodes_->SetOnRejected({});
    }
}

void GraphDetails::SetCanvas(const SharedPtr<GraphCanvas>& canvas) noexcept {
    if (!running_ || !canvas || canvas.Get() == args_.canvas.Get()) {
        return;
    }

    args_.canvas = canvas;
    OnSelectionChanged();
}

void GraphDetails::OnSelectionChanged() noexcept {
    if (!running_) {
        return;
    }

    placed_ = {};
    selectionPending_ = true;
    Schedule();
}

void GraphDetails::ShowNode(const GraphNodePlace& place) noexcept {
    if (!running_) {
        return;
    }

    placed_ = place;
    selectionPending_ = true;
    Schedule();
    if (args_.docks->IsOpenInGroup(args_.tab) && !args_.docks->IsActiveInGroup(args_.tab)) {
        (void)args_.docks->FlashInGroup(args_.tab);
    }
}

bool GraphDetails::DropMissingNode() noexcept {
    if (!running_ || !placed_) {
        return true;
    }

    const SharedPtr<GraphViewModel>& model = args_.canvas->Model();
    if (!model) {
        return false;
    }

    auto read = model->Read();
    if (!read) {
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(placed_->graph);
    if (graph == nullptr || view.FindNode(*graph, placed_->node) == nullptr) {
        placed_ = {};
        selectionPending_ = true;
        Schedule();
    }

    return true;
}

void GraphDetails::Schedule() noexcept {
    if (timer_ || !running_) {
        return;
    }

    // 통지는 배치나 편집 기록 안에서 올 수 있어 다음 프레임에 한다. 화면 트리에 붙지 않은
    // 창(시험)은 프레임이 없으므로 Flush를 기다린다.
    ui::Application* app = ui::Application::Find(*args_.docks);
    if (app == nullptr) {
        return;
    }

    auto timer = app->StartFrameTimer(SharedPtr<ui::Element>(args_.docks),
                                      Delegate<void(double)>::CreateLambda([this](double) noexcept {
                                          Flush();
                                          // 콜백 안에서 놓아도 된다(다음 프레임부터 멈춘다).
                                          if (!selectionPending_ && !nodes_->HasPending()) {
                                              timer_.Reset();
                                          }
                                      }));
    if (!timer) {
        Log::Error(LogGraphView, "The node details could not be updated ({Error})",
                   ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
}

void GraphDetails::Flush() noexcept {
    if (!running_) {
        return;
    }

    if (selectionPending_) {
        auto shown = ShowSelection();
        if (!shown && shown.Error() == ErrorCode::Busy) {
            // 대리 값을 끄는 중이거나 문서를 다른 쪽이 잡고 있다. 다음 프레임에 다시 한다. 끄는
            // 값은 그동안에도 반영한다.
            nodes_->Flush();
            return;
        }

        selectionPending_ = false;
        if (!shown) {
            Log::Error(LogGraphView, "The selected nodes could not be shown in Details ({Error})",
                       ErrorCodeName(shown.Error()));
            if (auto asset = ShowAsset(); !asset) {
                Log::Error(LogGraphView, "The asset could not be shown in Details ({Error})",
                           ErrorCodeName(asset.Error()));
            }
        }
    }

    nodes_->Flush();
    ShowRetyped();
}

Result<void> GraphDetails::ShowSelection() noexcept {
    if (placed_) {
        const auto shown = ShowPlacedNode();
        if (!shown || shown.Value()) {
            return shown ? Result<void>::Success() : Result<void>::Failure(shown.Error());
        }

        placed_ = {};
    }

    const GraphCanvas& canvas = *args_.canvas;
    Array<Guid> chosen(allocator_);
    for (const Guid node : canvas.Selection()) {
        if (auto added = chosen.TryPushBack(node); !added) {
            return added;
        }
    }

    const bool empty = chosen.IsEmpty() && canvas.SelectedComments().IsEmpty();
    if (!chosen.IsEmpty() && args_.showsNode.IsBound()) {
        const SharedPtr<GraphViewModel>& model = canvas.Model();
        if (!model) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto read = model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const nodegraph::Graph* graph = view.FindGraph(canvas.Graph());
        for (const Guid node : chosen) {
            const nodegraph::GraphNode* found =
                graph != nullptr ? view.FindNode(*graph, node) : nullptr;
            if (found != nullptr && !args_.showsNode.Execute(*found)) {
                chosen.Clear();
                break;
            }
        }
    }

    // 노드 없이 주석만 골랐으면 주석이다(함께 골랐으면 노드 — NodeGraph 11.4.12절 GD-V100).
    const bool comments = canvas.Selection().IsEmpty() && !canvas.SelectedComments().IsEmpty();
    if (comments) {
        for (const Guid comment : canvas.SelectedComments()) {
            if (auto added = chosen.TryPushBack(comment); !added) {
                return added;
            }
        }
    }

    Result<void> shown = Result<void>::Success();
    const GraphDetailsNode fallback =
        empty && args_.fallback.IsBound() ? args_.fallback.Execute() : GraphDetailsNode{};
    if (fallback.node != Guid{}) {
        shown = nodes_->ShowProperties(fallback.graph, Span<const Guid>(&fallback.node, 1));
    } else if (!chosen.IsEmpty()) {
        shown = comments ? nodes_->ShowComments(canvas.Graph(), chosen.View())
                         : nodes_->Show(canvas.Graph(), chosen.View());
    } else {
        shown = ShowAsset();
        if (shown) {
            Reveal();
        }

        return shown;
    }

    if (!shown) {
        return shown;
    }

    // 앞 대리 객체는 이미 사라졌다. 대상 바꾸기가 실패해도 다음에는 에셋으로 돌아가야 한다.
    showingNodes_ = true;
    if (nodes_->Targets().IsEmpty()) {
        return ShowAsset();
    }

    shown = ShowTargets();
    if (shown) {
        Reveal();
    }

    return shown;
}

Result<bool> GraphDetails::ShowPlacedNode() noexcept {
    const Guid nodes[] = {placed_->node};
    if (auto shown = nodes_->Show(placed_->graph, nodes); !shown) {
        return Result<bool>::Failure(shown.Error());
    }

    // 앞 대리 객체는 이미 사라졌다. 대상 바꾸기가 실패해도 다음에는 에셋으로 돌아가야 한다.
    showingNodes_ = true;
    if (nodes_->Targets().IsEmpty()) {
        const Result<void> asset = ShowAsset();
        return asset ? Result<bool>::Success(false) : Result<bool>::Failure(asset.Error());
    }

    const Result<void> shown = ShowTargets();
    return shown ? Result<bool>::Success(true) : Result<bool>::Failure(shown.Error());
}

Result<void> GraphDetails::ShowTargets() noexcept {
    auto shown = args_.content->retarget.Execute({.document = &nodes_->Document(),
                                                  .commands = &nodes_->Commands(),
                                                  .objects = nodes_->Targets(),
                                                  .defaults = nodes_.Get()});
    if (shown) {
        shownTypes_ = nodes_->TypeRevision();
    }

    return shown;
}

void GraphDetails::ShowRetyped() noexcept {
    if (!showingNodes_ || shownTypes_ == nodes_->TypeRevision()) {
        return;
    }

    if (auto shown = ShowTargets(); !shown) {
        // 같은 실패를 프레임마다 되풀이하지 않는다.
        shownTypes_ = nodes_->TypeRevision();
        Log::Error(LogGraphView, "The changed nodes could not be shown in Details ({Error})",
                   ErrorCodeName(shown.Error()));
    }
}

Result<void> GraphDetails::ShowAsset() noexcept {
    if (!showingNodes_) {
        return Result<void>::Success();
    }

    if (auto shown = args_.content->retarget.Execute({}); !shown) {
        return shown;
    }

    showingNodes_ = false;
    // Inspector가 손을 뗀 뒤 대리 객체를 놓는다.
    return nodes_->Show(args_.canvas->Graph(), {});
}

void GraphDetails::Reveal() noexcept {
    // 닫힌 탭은 열지 않는다. 키보드 초점은 그래프에 둔다(UE FocusDetailsPanel). 접어 둔 탭의 서랍은
    // 깜빡임이 연다.
    ui::DockManager& docks = *args_.docks;
    if (!docks.IsOpenInGroup(args_.tab) || docks.IsActiveInGroup(args_.tab)) {
        return;
    }

    if (auto activated = docks.ShowInGroup(args_.tab); !activated) {
        Log::Warning(LogGraphView, "The Details tab could not be shown ({Error})",
                     ErrorCodeName(activated.Error()));
        return;
    }

    (void)docks.FlashInGroup(args_.tab);
}

void GraphDetails::NotifyRejected(const CommandResult& result) noexcept {
    if (args_.rejected.IsBound()) {
        args_.rejected.Execute(result);
        return;
    }

    if (args_.window == nullptr) {
        return;
    }

    Text reason = args_.rejectReason.IsBound() ? args_.rejectReason.Execute(result) : Text();
    if (reason.IsEmpty()) {
        reason = Text::FromValue(result.issue != CommandIssue::None ? CommandIssueName(result.issue)
                                                                    : ErrorCodeName(result.error));
    }

    ui::NotificationInfo notice(allocator_);
    notice.text = Text(NodeEditRejectedText);
    notice.subText = Move(reason);
    notice.defaultState = ui::NotificationCompletionState::Fail;
    args_.window->Notify(Move(notice), true);
}

} // namespace rocks::editor
