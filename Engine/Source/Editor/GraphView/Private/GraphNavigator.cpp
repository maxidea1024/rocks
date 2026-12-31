#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDisplayName.h>
#include <GraphView/GraphNavigator.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <Localization/TextSort.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 그래프 사이를 옮기는 일이다(Docs/Design/NodeGraph 11.4.20절 GD-V155·GD-V157).
namespace rocks::editor {

namespace {

// UE NavigateToChildGraph의 문구다.
constexpr TextLiteral GraphChildMenuHeading =
    Loc("GraphView.Navigate.ChildHeading", "Navigate to Graph", {.note = "Menu section heading"});
constexpr TextLiteral GraphChildMenuToolTip =
    Loc("GraphView.Navigate.ChildToolTip", "Pick the graph to enter");

// 도구 창의 입력은 첫 사용자의 것이다.
constexpr uint32 GraphNavigatorUser = 0;

// graph의 주인 노드가 있는 그래프다. 주 그래프거나 문서에 없으면 nullptr이다.
const nodegraph::Graph* ParentGraph(const nodegraph::GraphReadView& view, Guid graph) noexcept {
    const nodegraph::Graph* found = view.FindGraph(graph);
    return found != nullptr ? nodegraph::FindOwnerGraph(view.Document(), *found) : nullptr;
}

Result<void> AppendPlaceKey(const GraphPlace& place, ShownTextKey& key) noexcept {
    return key.Append(place.name.View());
}

// graph의 이름으로 out에 한 줄을 더한다.
Result<void> AppendPlace(const GraphViewRead& read, const nodegraph::Graph& graph,
                         const GraphCanvas& canvas, Allocator& allocator, usize entry,
                         Array<GraphPlace>& out) noexcept {
    GraphPlace place(allocator);
    place.graph = graph.id;
    place.entry = entry;
    if (auto named = ReadGraphDisplayName(read.View(), read.Layout(), graph,
                                          canvas.PinPresenter().Get(), allocator, place.name);
        !named) {
        return named;
    }

    return out.TryPushBack(Move(place));
}

} // namespace

GraphNavigator::GraphNavigator(Allocator& allocator) noexcept
    : allocator_(allocator), history_(allocator) {
}

GraphNavigator::~GraphNavigator() noexcept {
    Stop();
}

SharedPtr<GraphCanvas> GraphNavigator::Canvas() const noexcept {
    return canvas_.Lock();
}

Result<void> GraphNavigator::Follow(const SharedPtr<GraphViewModel>& model) noexcept {
    if (model_.Get() == model.Get()) {
        return Result<void>::Success();
    }

    if (model_) {
        model_->RemoveListener(*this);
        model_ = {};
    }

    isModelClosed_ = false;

    if (!model) {
        return Result<void>::Success();
    }

    if (auto added = model->AddListener(*this); !added) {
        return added;
    }

    model_ = model;
    return Result<void>::Success();
}

Result<void> GraphNavigator::Start(const SharedPtr<GraphCanvas>& canvas) noexcept {
    if (!canvas) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (isStarted_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto followed = Follow(canvas->Model()); !followed) {
        return followed;
    }

    if (!(canvas->Graph() == Guid{})) {
        if (auto opened = history_.Open(canvas->Graph()); !opened) {
            (void)Follow({});
            return opened;
        }
    }

    canvas_ = WeakPtr<GraphCanvas>(canvas);
    canvas->SetOnGraphSwitched(
        GraphCanvas::GraphSwitchedHandler::CreateRaw(this, &GraphNavigator::OnGraphSwitched));
    canvas->SetOnNavigate(
        GraphCanvas::NavigateHandler::CreateRaw(this, &GraphNavigator::OnNavigate),
        GraphCanvas::CanNavigateHandler::CreateRaw(this, &GraphNavigator::CanNavigate));
    canvas->SetOnPresentationChanged(
        Delegate<void()>::CreateLambda([this]() noexcept { ++revision_; }));
    isStarted_ = true;
    ++revision_;
    return Result<void>::Success();
}

void GraphNavigator::Stop() noexcept {
    if (!isStarted_) {
        return;
    }

    isStarted_ = false;
    if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
        canvas->SetOnGraphSwitched({});
        canvas->SetOnNavigate({});
        canvas->SetOnPresentationChanged({});
        if (isMenuOpen_) {
            canvas->ClosePopup();
        }
    }

    isMenuOpen_ = false;
    canvas_ = {};
    (void)Follow({});
    history_.Clear();
    ++revision_;
}

void GraphNavigator::OnModelChanged(const nodegraph::GraphChangeBatch&, bool) noexcept {
    // 이름은 노드 속성에서도 온다. 읽기는 통지 밖에서 한다(보이는 쪽이 다음 프레임에 견준다).
    ++revision_;
}

void GraphNavigator::OnModelClosed() noexcept {
    isModelClosed_ = true;
    ++revision_;
}

void GraphNavigator::OnGraphSwitched(const GraphSwitch& change) noexcept {
    ++revision_;
    Result<void> recorded = Result<void>::Success();
    if (change.cause == GraphSwitchCause::ModelChanged) {
        history_.Clear();
        if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
            recorded = Follow(canvas->Model());
        }
    }

    if (change.fromView) {
        history_.StoreView(change.from, *change.fromView);
    }

    if (moving_) {
        (void)history_.MoveTo(*moving_);
        return;
    }

    if (recorded && !(change.to == Guid{})) {
        recorded = change.cause == GraphSwitchCause::Removed ? history_.ReplaceCurrent(change.to)
                                                             : history_.Open(change.to);
    }

    if (!recorded) {
        Log::Warning(LogGraphView, "A graph navigator could not record a graph change ({Error})",
                     ErrorCodeName(recorded.Error()));
    }
}

bool GraphNavigator::OnNavigate(GraphNavigation where) noexcept {
    switch (where) {
    case GraphNavigation::Back:
        return GoBack();
    case GraphNavigation::Forward:
        return GoForward();
    case GraphNavigation::Parent:
        return GoToParent();
    case GraphNavigation::Child:
        return OpenChildMenu();
    }

    return false;
}

bool GraphNavigator::CanNavigate(GraphNavigation where) const noexcept {
    switch (where) {
    case GraphNavigation::Back:
        return CanGoBack();
    case GraphNavigation::Forward:
        return CanGoForward();
    case GraphNavigation::Parent:
        return CanGoToParent();
    case GraphNavigation::Child:
        return HasChildren();
    }

    return false;
}

bool GraphNavigator::HasModel() const noexcept {
    return model_ && !isModelClosed_;
}

bool GraphNavigator::CanGo(GraphHistoryDirection direction) const noexcept {
    if (!HasModel()) {
        return false;
    }

    const auto read = model_->Read();
    return read && history_.Find(read.Value().Document(), direction).HasValue();
}

bool GraphNavigator::CanGoBack() const noexcept {
    return CanGo(GraphHistoryDirection::Back);
}

bool GraphNavigator::CanGoForward() const noexcept {
    return CanGo(GraphHistoryDirection::Forward);
}

bool GraphNavigator::Go(GraphHistoryDirection direction) noexcept {
    if (!HasModel()) {
        return false;
    }

    Optional<usize> next;
    {
        const auto read = model_->Read();
        if (read) {
            next = history_.Find(read.Value().Document(), direction);
        }
    }

    return next && GoTo(*next);
}

bool GraphNavigator::GoBack() noexcept {
    return Go(GraphHistoryDirection::Back);
}

bool GraphNavigator::GoForward() noexcept {
    return Go(GraphHistoryDirection::Forward);
}

bool GraphNavigator::GoTo(usize entry) noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas || entry >= history_.Entries().Size()) {
        return false;
    }

    // 알림이 목록을 바꾸므로 먼저 복사한다.
    const GraphHistoryEntry target = history_.Entries()[entry];
    if (target.graph == canvas->Graph()) {
        // 그래프가 그대로면 알림이 오지 않는다. 떠나는 자리의 보기는 여기서 적는다.
        if (canvas->IsViewSettled()) {
            history_.StoreView(target.graph, canvas->View());
        }

        (void)history_.MoveTo(entry);
        ++revision_;
    } else {
        moving_ = entry;
        const Result<void> shown = canvas->SetGraph(target.graph);
        moving_.Reset();
        if (!shown) {
            Log::Warning(LogGraphView,
                         "A graph navigator could not return to graph {Graph} ({Error})",
                         target.graph, ErrorCodeName(shown.Error()));
            return false;
        }
    }

    if (target.view) {
        canvas->SetView(*target.view);
    }

    return true;
}

bool GraphNavigator::Open(Guid graph) noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas || !HasModel()) {
        return false;
    }

    const Result<void> shown = canvas->SetGraph(graph);
    if (!shown) {
        Log::Warning(LogGraphView, "A graph navigator could not open graph {Graph} ({Error})",
                     graph, ErrorCodeName(shown.Error()));
    }

    return shown.IsOk();
}

void GraphNavigator::SetOnOpenInNewTab(OpenInNewTabHandler&& handler) noexcept {
    onOpenInNewTab_ = Move(handler);
}

bool GraphNavigator::OpenByInput(Guid graph) noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    const ui::Application* const app = canvas ? ui::Application::Find(*canvas) : nullptr;
    if (onOpenInNewTab_.IsBound() && app != nullptr && app->IsShiftDown(GraphNavigatorUser)) {
        return onOpenInNewTab_.Execute(graph);
    }

    return Open(graph);
}

Guid GraphNavigator::Parent() const noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas || !HasModel()) {
        return {};
    }

    const auto read = model_->Read();
    const nodegraph::Graph* found =
        read ? ParentGraph(read.Value().View(), canvas->Graph()) : nullptr;
    return found != nullptr ? found->id : Guid{};
}

bool GraphNavigator::CanGoToParent() const noexcept {
    return !(Parent() == Guid{});
}

bool GraphNavigator::GoToParent() noexcept {
    const Guid parent = Parent();
    return !(parent == Guid{}) && Open(parent);
}

bool GraphNavigator::HasChildren() const noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas || !HasModel()) {
        return false;
    }

    const auto read = model_->Read();
    if (!read) {
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* shown = view.FindGraph(canvas->Graph());
    for (usize index = 0; shown != nullptr && index < view.Document().graphs.Size(); ++index) {
        const Guid owner = view.Document().graphs[index].ownerNode;
        if (!(owner == Guid{}) && view.FindNode(*shown, owner) != nullptr) {
            return true;
        }
    }

    return false;
}

bool GraphNavigator::Enter(Guid node) noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas || !HasModel()) {
        return false;
    }

    Guid child;
    {
        const auto read = model_->Read();
        if (!read) {
            return false;
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const nodegraph::Graph* graph = view.FindGraph(canvas->Graph());
        const nodegraph::GraphNode* owner =
            graph != nullptr ? view.FindNode(*graph, node) : nullptr;
        if (owner == nullptr) {
            return false;
        }

        // 종류가 적은 차례로 찾는다. 접힌 그래프와 등록되지 않은 종류는 역할이 없으므로 처음 있는
        // 것이다.
        const nodegraph::RegisteredNodeType* type =
            view.Registry().FindNodeType(view.Document().domain, owner->type);
        if (type != nullptr) {
            for (const nodegraph::OwnedGraphRole& role : type->descriptor.ownedGraphs) {
                const nodegraph::Graph* owned =
                    nodegraph::FindOwnedGraph(view.Document(), node, role.domainRole);
                if (owned != nullptr) {
                    child = owned->id;
                    break;
                }
            }
        }

        if (child == Guid{}) {
            for (const nodegraph::Graph& candidate : view.Document().graphs) {
                if (candidate.ownerNode == node) {
                    child = candidate.id;
                    break;
                }
            }
        }
    }

    return !(child == Guid{}) && OpenByInput(child);
}

Result<void> GraphNavigator::CollectTrail(Array<GraphPlace>& out) const noexcept {
    out.Clear();
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas || !HasModel()) {
        return Result<void>::Success();
    }

    const auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    Array<const nodegraph::Graph*> chain(allocator_);
    const nodegraph::Graph* at = view.FindGraph(canvas->Graph());
    if (at == nullptr && !(canvas->Graph() == Guid{})) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 문서의 그래프 수보다 깊은 사슬은 고리다(잘못된 문서).
    while (at != nullptr && chain.Size() < view.Document().graphs.Size()) {
        if (auto pushed = chain.TryPushBack(at); !pushed) {
            return pushed;
        }

        at = nodegraph::FindOwnerGraph(view.Document(), *at);
    }

    for (usize index = chain.Size(); index > 0; --index) {
        if (auto added = AppendPlace(read.Value(), *chain[index - 1], *canvas, allocator_, 0, out);
            !added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphNavigator::CollectHistory(GraphHistoryDirection direction,
                                            Array<GraphPlace>& out) const noexcept {
    out.Clear();
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas || !HasModel()) {
        return Result<void>::Success();
    }

    const auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    Array<usize> entries(allocator_);
    if (auto collected = history_.Collect(read.Value().Document(), direction, entries);
        !collected) {
        return collected;
    }

    for (const usize entry : entries) {
        const nodegraph::Graph* graph =
            read.Value().View().FindGraph(history_.Entries()[entry].graph);
        if (graph == nullptr) {
            continue;
        }

        if (auto added = AppendPlace(read.Value(), *graph, *canvas, allocator_, entry, out);
            !added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphNavigator::CollectChildren(Array<GraphPlace>& out) const noexcept {
    out.Clear();
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas || !HasModel()) {
        return Result<void>::Success();
    }

    const auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* current = view.FindGraph(canvas->Graph());
    if (current == nullptr) {
        return Result<void>::Success();
    }

    for (const nodegraph::Graph& graph : view.Document().graphs) {
        if (graph.ownerNode == Guid{} || view.FindNode(*current, graph.ownerNode) == nullptr) {
            continue;
        }

        if (auto added = AppendPlace(read.Value(), graph, *canvas, allocator_, 0, out); !added) {
            return added;
        }
    }

    return SortByShownText(out.View(), CurrentTextContext(), &AppendPlaceKey);
}

Result<void> GraphNavigator::FillChildMenu(ui::MenuBuilder& menu) noexcept {
    Array<GraphPlace> children(allocator_);
    if (auto collected = CollectChildren(children); !collected) {
        return collected;
    }

    menu.BeginSection(Text(GraphChildMenuHeading));
    for (const GraphPlace& child : children) {
        menu.AddEntry(Text::FromValue(child.name.View()),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, graph = child.graph]() noexcept { (void)OpenByInput(graph); }),
                       .toolTip = Text(GraphChildMenuToolTip)});
    }

    return Result<void>::Success();
}

bool GraphNavigator::OpenChildMenu() noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    Array<GraphPlace> children(allocator_);
    const Result<void> collected = CollectChildren(children);
    if (!collected) {
        Log::Warning(LogGraphView, "A graph navigator could not list the child graphs ({Error})",
                     ErrorCodeName(collected.Error()));
        return false;
    }

    if (!canvas || children.IsEmpty()) {
        return false;
    }

    // 키로 연 것이다. 캔버스가 앞 팝업을 닫으며 알리므로 연 뒤에 표시한다. 열지 못한 까닭은
    // 캔버스가 로그로 남긴다.
    const Result<void> opened = canvas->OpenMenu(
        canvas->PastePoint(),
        GraphCanvas::FillMenuHandler::CreateRaw(this, &GraphNavigator::FillChildMenu),
        Delegate<void()>::CreateLambda([this]() noexcept { isMenuOpen_ = false; }), 0,
        ui::FocusCause::Navigation);
    isMenuOpen_ = opened.IsOk();
    return isMenuOpen_;
}

} // namespace rocks::editor
