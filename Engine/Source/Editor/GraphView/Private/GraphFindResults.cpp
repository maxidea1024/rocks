#include <GraphView/GraphFindResults.h>

#include "GraphFindTree.h"
#include "GraphViewClipboard.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 그래프 찾기 화면이다(Docs/Design/NodeGraph 11.4.14절 GD-V112–GD-V118).
namespace rocks::editor {

namespace {

// 검색 칸과 결과 사이 간격이다(논리 px — UE SFindInMaterial 4).
constexpr float GraphFindSearchGap = 4.0f;
constexpr float GraphFindListRowHeight = 20.0f;
// "No Results found"의 왼쪽 위 여백이다.
constexpr Vec2 GraphFindNoResultsOffset{8.0f, 4.0f};
// 호스트가 자리를 정하지 않을 때의 크기다.
constexpr Vec2 GraphFindDesiredSize{320.0f, 200.0f};

constexpr uint32 GraphFindUser = 0;

constexpr TextLiteral GraphFindNoResultsText = Loc("GraphView.Find.NoResults", "No Results found");

// 통지가 결과에서 없앨 수 있는 것이다.
enum class GraphFindLoss : uint8 {
    None,
    // 노드나 주석이다.
    Items,
    // 핀까지다. 노드 내용을 다시 만들어 봐야 안다.
    Pins
};

// 끌기와 값 편집은 프레임마다 통지를 내므로 아무것도 없애지 않는 것을 거른다.
GraphFindLoss LossOf(const nodegraph::GraphChangeBatch& batch) noexcept {
    using nodegraph::GraphChangeKind;
    GraphFindLoss loss = GraphFindLoss::None;
    for (const nodegraph::GraphChange& change : batch.changes) {
        switch (change.kind) {
        case GraphChangeKind::NodeAdded:
        case GraphChangeKind::InputDefaultChanged:
        case GraphChangeKind::EdgeAdded:
        case GraphChangeKind::EdgeOrderChanged:
        case GraphChangeKind::NodeLayoutChanged:
        case GraphChangeKind::BookmarkChanged:
        case GraphChangeKind::NodeEnableStateChanged:
        case GraphChangeKind::GraphAdded:
        case GraphChangeKind::GraphRenamed:
            break;
        case GraphChangeKind::NodeRemoved:
        case GraphChangeKind::CommentChanged:
        case GraphChangeKind::GraphRemoved:
            loss = GraphFindLoss::Items;
            break;
        default:
            return GraphFindLoss::Pins;
        }
    }

    return loss;
}

} // namespace

GraphFindResults::GraphFindResults(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

GraphFindResults::~GraphFindResults() noexcept {
    if (const SharedPtr<GraphViewModel> model = model_.Lock()) {
        model->RemoveListener(*this);
    }
}

Result<void> GraphFindResults::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (shaper_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = SharedPtr<GraphFindTree>::TryMake(allocator_, allocator_, shaper_);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, GraphViewClipboard());
    if (!found || !search) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *found.Value());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto noResults =
        ui::MakePlainLabel(allocator_, shaper_, Text(GraphFindNoResultsText), ui::NormalFontSize);
    if (!noResults) {
        return Result<void>::Failure(noResults.Error());
    }

    ui::SearchBox::Args args;
    args.onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateRaw(
        this, &GraphFindResults::OnSearchCommitted);
    if (auto ready = search.Value()->Initialize(Move(args)); !ready) {
        return ready;
    }

    tree.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    tree.Value()->SetOnItemClicked(
        Delegate<void(uint64)>::CreateRaw(this, &GraphFindResults::OnItemClicked));
    tree.Value()->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateRaw(this, &GraphFindResults::OnItemsSelected));
    auto ready = tree.Value()->SetRowHeight(GraphFindListRowHeight);
    if (ready) {
        ready = TryAddChild(search.Value());
    }

    if (ready) {
        ready = TryAddChild(tree.Value());
    }

    if (ready) {
        ready = TryAddChild(noResults.Value());
    }

    if (!ready) {
        return ready;
    }

    found_ = found.Value();
    searchBox_ = search.Value();
    tree_ = tree.Value();
    noResults_ = noResults.Value();
    noResults_->SetVisibility(ui::Visibility::Collapsed);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> GraphFindResults::Connect(const SharedPtr<GraphCanvas>& canvas) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const SharedPtr<GraphViewModel> model =
        canvas.Get() != nullptr ? canvas->Model() : SharedPtr<GraphViewModel>();
    canvas_ = canvas;
    const SharedPtr<GraphViewModel> current = model_.Lock();
    if (current.Get() != nullptr && current.Get() == model.Get()) {
        return Result<void>::Success();
    }

    Disconnect();
    Clear();
    if (model.Get() == nullptr) {
        return Result<void>::Success();
    }

    if (auto added = model->AddListener(*this); !added) {
        canvas_ = {};
        return added;
    }

    model_ = model;
    return Result<void>::Success();
}

void GraphFindResults::Disconnect() noexcept {
    if (const SharedPtr<GraphViewModel> model = model_.Lock()) {
        model->RemoveListener(*this);
    }

    model_ = {};
}

Result<void> GraphFindResults::Search(StringView text) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (searchBox_->GetText() != text) {
        if (auto set = searchBox_->SetText(text); !set) {
            return set;
        }
    }

    if (auto parsed = found_->Terms().Parse(text); !parsed) {
        Clear();
        return parsed;
    }

    if (found_->Terms().IsEmpty()) {
        Clear();
        return Result<void>::Success();
    }

    return Collect({});
}

Result<void> GraphFindResults::ShowNodes(Span<const Guid> nodes) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (nodes.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto cleared = searchBox_->SetText({}); !cleared) {
        return cleared;
    }

    // 강조할 낱말이 없다.
    (void)found_->Terms().Parse({});
    return Collect(nodes);
}

Result<void> GraphFindResults::Collect(Optional<Span<const Guid>> nodes) noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    const SharedPtr<GraphViewModel> model = model_.Lock();
    if (canvas.Get() == nullptr || model.Get() == nullptr) {
        Clear();
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<GraphFindItem> items(allocator_);
    {
        auto read = model->Read();
        if (!read) {
            Clear();
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const GraphFindTextResolver resolve = GraphFindTextResolver::CreateLambda(
            [this](const Text& text, String& out) noexcept { return ResolveShownText(text, out); });
        const GraphFindInput input{.view = view,
                                   .layout = read.Value().Layout(),
                                   .visuals = canvas->Visuals(),
                                   .resolve = resolve,
                                   .presenter = canvas->PinPresenter().Get(),
                                   .source = source_};
        auto collected = nodes ? DescribeGraphNodes(allocator_, input, *nodes, items)
                               : FindInGraphs(allocator_, input, found_->Terms(), items);
        if (!collected) {
            Clear();
            return collected;
        }
    }

    return Show(Move(items), true);
}

Result<void> GraphFindResults::ResolveShownText(const Text& text, String& out) const noexcept {
    if (text.IsEmpty()) {
        out.Clear();
        return Result<void>::Success();
    }

    return ResolveDisplayText(text, out);
}

Result<void> GraphFindResults::Show(Array<GraphFindItem>&& items, bool searched) noexcept {
    prunePending_ = false;
    noResults_->SetVisibility(searched && items.IsEmpty() ? ui::Visibility::HitTestInvisible
                                                          : ui::Visibility::Collapsed);
    found_->SetItems(Move(items));
    tree_->ClearSelection();
    tree_->Refresh();
    tree_->CollapseAll();
    InvalidateLayout();
    if (auto top = tree_->SetScrollOffset(0); !top) {
        return top;
    }

    return tree_->ExpandAll();
}

void GraphFindResults::Clear() noexcept {
    if (!initialized_) {
        return;
    }

    if (auto cleared = Show(Array<GraphFindItem>(allocator_), false); !cleared) {
        Log::Warning(LogGraphView, "The graph find results could not be cleared ({Error})",
                     ErrorCodeName(cleared.Error()));
    }
}

void GraphFindResults::FocusSearch() noexcept {
    if (!initialized_ || TryFocusSearch()) {
        return;
    }

    focusPending_ = true;
    InvalidateLayout();
}

bool GraphFindResults::TryFocusSearch() noexcept {
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr || !app->SetFocus(GraphFindUser, *searchBox_)) {
        return false;
    }

    // 이미 초점이 있었으면 저절로 고르지 않는다.
    searchBox_->Box()->Editor().SelectAllText();
    return true;
}

Span<const GraphFindItem> GraphFindResults::Items() const noexcept {
    if (!initialized_) {
        return {};
    }

    const GraphFindTree& found = *found_;
    return found.Items().View();
}

bool GraphFindResults::ShowsNoResults() const noexcept {
    return initialized_ && noResults_->GetVisibility() != ui::Visibility::Collapsed;
}

ui::SearchBox* GraphFindResults::SearchField() const noexcept {
    return searchBox_.Get();
}

ui::TreeView* GraphFindResults::Tree() const noexcept {
    return tree_.Get();
}

SharedPtr<ui::Element> GraphFindResults::FocusDelegate() const noexcept {
    return searchBox_.Get() != nullptr ? SharedPtr<ui::Element>(searchBox_)
                                       : SharedPtr<ui::Element>();
}

Vec2 GraphFindResults::ComputeDesiredSize(float) const noexcept {
    return GraphFindDesiredSize;
}

Result<void> GraphFindResults::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    if (prunePending_) {
        Prune();
    }

    const float width = geometry.size.x;
    const float searchHeight = searchBox_->GetDesiredSize().y;
    if (auto placed = searchBox_->ArrangeIfNeeded(
            geometry.MakeChild({width, searchHeight}, {1, 0, 0, 1, 0, 0}, {}, {}));
        !placed) {
        return placed;
    }

    const float top = searchHeight + GraphFindSearchGap;
    if (ShowsNoResults()) {
        const Vec2 size = noResults_->GetDesiredSize();
        if (auto placed = noResults_->ArrangeIfNeeded(geometry.MakeChild(
                {math::Min(size.x, math::Max(0.0f, width - GraphFindNoResultsOffset.x)), size.y},
                {1, 0, 0, 1, GraphFindNoResultsOffset.x, top + GraphFindNoResultsOffset.y}, {},
                {}));
            !placed) {
            return placed;
        }
    }

    if (auto placed = tree_->ArrangeIfNeeded(geometry.MakeChild(
            {width, math::Max(0.0f, geometry.size.y - top)}, {1, 0, 0, 1, 0, top}, {}, {}));
        !placed) {
        return placed;
    }

    // 한 번만 해 본다. 보이지 않는 탭이면 배치도 오지 않는다.
    if (focusPending_) {
        focusPending_ = false;
        if (!TryFocusSearch()) {
            Log::Info(LogGraphView, "The graph find search box could not take the focus");
        }
    }

    return Result<void>::Success();
}

void GraphFindResults::OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool) noexcept {
    if (Items().IsEmpty() || (prunePending_ && prunePins_)) {
        return;
    }

    const GraphFindLoss loss = LossOf(batch);
    if (loss == GraphFindLoss::None) {
        return;
    }

    prunePins_ = prunePins_ || loss == GraphFindLoss::Pins;
    prunePending_ = true;
    InvalidateLayout();
}

void GraphFindResults::OnModelClosed() noexcept {
    Clear();
}

void GraphFindResults::Prune() noexcept {
    const bool pins = prunePins_;
    prunePending_ = false;
    prunePins_ = false;
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    const SharedPtr<GraphViewModel> model = model_.Lock();
    if (canvas.Get() == nullptr || model.Get() == nullptr) {
        return;
    }

    auto read = model->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "The graph find results could not be checked against the document ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const GraphFindTextResolver resolve = GraphFindTextResolver::CreateLambda(
        [this](const Text& text, String& out) noexcept { return ResolveShownText(text, out); });
    auto pruned = PruneGraphFindItems(allocator_,
                                      {.view = view,
                                       .layout = read.Value().Layout(),
                                       .visuals = canvas->Visuals(),
                                       .resolve = resolve,
                                       .presenter = canvas->PinPresenter().Get(),
                                       .source = nullptr},
                                      pins, found_->Items());
    if (!pruned) {
        Log::Warning(LogGraphView,
                     "The graph find results could not be checked against the document ({Error})",
                     ErrorCodeName(pruned.Error()));
    }

    // 실패해도 일부는 빠졌을 수 있다.
    if (!pruned || pruned.Value()) {
        tree_->RefreshItems();
    }
}

void GraphFindResults::OnSearchCommitted(StringView text, ui::TextCommitReason reason) noexcept {
    if (reason != ui::TextCommitReason::Enter) {
        return;
    }

    if (auto searched = Search(text); !searched) {
        Log::Warning(LogGraphView, "The graph could not be searched ({Error})",
                     ErrorCodeName(searched.Error()));
    }
}

void GraphFindResults::OnItemClicked(uint64 key) noexcept {
    Reveal(key);
}

void GraphFindResults::OnItemsSelected(ui::SelectionCause cause) noexcept {
    // 이미 고른 줄을 다시 누르면 이 통지가 없다. 그때는 OnItemClicked가 옮긴다.
    if (cause == ui::SelectionCause::Direct) {
        return;
    }

    if (const Optional<uint64> key = tree_->SelectedKey()) {
        Reveal(*key);
    }
}

void GraphFindResults::SetReveal(Delegate<SharedPtr<GraphCanvas>(Guid)>&& reveal) noexcept {
    reveal_ = Move(reveal);
}

void GraphFindResults::Reveal(uint64 key) noexcept {
    SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    const GraphFindTree::Entry entry = found_->EntryOfKey(key);
    if (canvas.Get() == nullptr || entry.item == nullptr) {
        return;
    }

    // 캔버스가 선택을 알리는 동안 결과가 바뀔 수 있어 id를 먼저 꺼낸다. 없는 것이면 캔버스가
    // Warning을 남긴다.
    const Guid graph = entry.item->graph;
    const Guid id = entry.item->id;
    const bool isComment = entry.item->kind == GraphFindItemKind::Comment;
    if (reveal_.IsBound()) {
        // 탭을 바꾸면 Connect가 다시 불린다.
        if (SharedPtr<GraphCanvas> chosen = reveal_.Execute(graph)) {
            canvas = Move(chosen);
        }
    }

    if (isComment) {
        (void)canvas->ShowComment(graph, id);
        return;
    }

    const Guid nodes[] = {id};
    (void)canvas->ShowNodes(graph, nodes);
}

} // namespace rocks::editor
