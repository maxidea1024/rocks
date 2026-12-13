#include <GraphView/GraphActionMenu.h>

#include "GraphActionMenuSource.h"
#include "GraphViewLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Input/InputTypes.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::editor {

namespace {

// 분류 경로 조각 구분자다(UE FEdGraphSchemaAction 분류 "A|B").
constexpr StringView GraphActionMenuCategorySeparator = "|";

constexpr char GraphActionMenuLowerAscii(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

bool IsGraphActionMenuSpace(char value) noexcept {
    return value == ' ' || value == '\t';
}

StringView TrimGraphActionMenuPiece(StringView piece) noexcept {
    usize begin = 0;
    usize end = piece.ByteCount();
    while (begin < end && IsGraphActionMenuSpace(piece.Data()[begin])) {
        ++begin;
    }

    while (end > begin && IsGraphActionMenuSpace(piece.Data()[end - 1])) {
        --end;
    }

    return piece.SliceBytes(begin, end - begin);
}

// label 안 at 자리부터 term(소문자 접힘)이 ASCII 대소문자 무시로 맞는지다.
bool GraphActionMenuMatchesAt(StringView label, usize at, StringView term) noexcept {
    for (usize index = 0; index < term.ByteCount(); ++index) {
        if (GraphActionMenuLowerAscii(label.Data()[at + index]) != term.Data()[index]) {
            return false;
        }
    }

    return true;
}

const nodegraph::GraphActionEntry GraphActionMenuEmptyEntry{};

} // namespace

GraphActionMenu::GraphActionMenu(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                 ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      menuStyle_(ui::DefaultMenuStyle()), entries_(allocator), texts_(allocator), terms_(allocator),
      search_(allocator), nodes_(allocator), children_(allocator), entryNodes_(allocator) {
}

GraphActionMenu::~GraphActionMenu() noexcept = default;

Result<void> GraphActionMenu::Initialize(Span<const nodegraph::GraphActionEntry> entries,
                                         ChooseHandler&& onChoose) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (shaper_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = entries_.TryAppend(entries); !copied) {
        return copied;
    }

    nodegraph::SortGraphActions(entries_.View());
    if (auto reserved = texts_.TryReserve(entries_.Size()); !reserved) {
        return reserved;
    }

    for (const nodegraph::GraphActionEntry& entry : entries_) {
        nodegraph::GraphActionSearchText text(allocator_);
        if (auto built = text.Build(entry); !built) {
            return built;
        }

        if (auto pushed = texts_.TryPushBack(Move(text)); !pushed) {
            return pushed;
        }
    }

    if (auto parts = BuildParts(); !parts) {
        return parts;
    }

    onChoose_ = Move(onChoose);
    initialized_ = true;
    return Rebuild();
}

Result<void> GraphActionMenu::BuildParts() noexcept {
    auto source = SharedPtr<GraphActionMenuSource>::TryMake(allocator_, *this);
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!source || !search) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *source_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    // 검색은 바로 거른다(UE SGraphActionMenu OnFilterTextChanged — 늦춤 없음).
    ui::SearchBox::Args args;
    args.delayChanges = false;
    args.onTextChanged =
        Delegate<void(StringView)>::CreateRaw(this, &GraphActionMenu::OnSearchChanged);
    args.onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateRaw(
        this, &GraphActionMenu::OnSearchCommitted);
    if (auto ready = search.Value()->Initialize(Move(args)); !ready) {
        return ready;
    }

    tree.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    tree.Value()->SetOnItemClicked(
        Delegate<void(uint64)>::CreateRaw(this, &GraphActionMenu::OnItemClicked));
    if (auto height = tree.Value()->SetRowHeight(style_.rowHeight); !height) {
        return height;
    }

    auto added = TryAddChild(search.Value());
    if (added) {
        added = TryAddChild(tree.Value());
    }

    if (!added) {
        return added;
    }

    searchBox_ = search.Value();
    tree_ = tree.Value();
    return Result<void>::Success();
}

Result<void> GraphActionMenu::SetSearch(StringView text) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto set = searchBox_->SetText(text); !set) {
        return set;
    }

    search_.Clear();
    if (auto copied = search_.TryAppend(text); !copied) {
        return copied;
    }

    return Rebuild();
}

const nodegraph::GraphActionEntry& GraphActionMenu::EntryAt(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index] : GraphActionMenuEmptyEntry;
}

Optional<usize> GraphActionMenu::SelectedEntry() const noexcept {
    if (tree_.Get() == nullptr) {
        return {};
    }

    const Optional<uint64> key = tree_->SelectedKey();
    if (!key || *key == 0 || *key >= nodes_.Size() || nodes_[*key].entry == NoEntry) {
        return {};
    }

    return static_cast<usize>(nodes_[*key].entry);
}

Result<void> GraphActionMenu::VisibleEntries(Array<usize>& out) const noexcept {
    out.Clear();
    Array<uint64> leaves(allocator_);
    if (auto collected = CollectVisibleLeaves(0, leaves); !collected) {
        return collected;
    }

    if (auto reserved = out.TryReserve(leaves.Size()); !reserved) {
        return reserved;
    }

    for (const uint64 key : leaves) {
        (void)out.TryPushBack(static_cast<usize>(nodes_[key].entry));
    }

    return Result<void>::Success();
}

void GraphActionMenu::SelectNext(int32 step) noexcept {
    Array<uint64> leaves(allocator_);
    if (auto collected = CollectVisibleLeaves(0, leaves); !collected) {
        Log::Warning(LogGraphView, "A node creation menu could not move its selection ({Error})",
                     ErrorCodeName(collected.Error()));
        return;
    }

    if (leaves.IsEmpty()) {
        return;
    }

    const Optional<uint64> selected = tree_->SelectedKey();
    usize at = 0;
    bool found = false;
    for (usize index = 0; selected && index < leaves.Size(); ++index) {
        if (leaves[index] == *selected) {
            at = index;
            found = true;
            break;
        }
    }

    if (found) {
        // 끝에서 멈춘다(UE SelectNextAction — 돌아가지 않는다).
        if (step > 0 && at + 1 < leaves.Size()) {
            ++at;
        } else if (step < 0 && at > 0) {
            --at;
        }
    }

    SelectKey(leaves[at]);
}

bool GraphActionMenu::Confirm() noexcept {
    if (const Optional<usize> selected = SelectedEntry()) {
        Run(static_cast<uint32>(*selected));
        return true;
    }

    // 고른 것이 없으면 보이는 항목이 하나일 때 그것이다(UE TryToSpawnActiveSuggestion).
    if (shownCount_ != 1) {
        return false;
    }

    for (usize index = 0; index < entryNodes_.Size(); ++index) {
        if (entryNodes_[index] != 0) {
            Run(static_cast<uint32>(index));
            return true;
        }
    }

    return false;
}

bool GraphActionMenu::ChooseEntry(usize index) noexcept {
    if (index >= entries_.Size()) {
        return false;
    }

    Run(static_cast<uint32>(index));
    return true;
}

void GraphActionMenu::SetStyle(const GraphActionMenuStyle& style) noexcept {
    if (style_ == style) {
        return;
    }

    style_ = style;
    if (tree_.Get() != nullptr) {
        if (auto height = tree_->SetRowHeight(style_.rowHeight); !height) {
            Log::Warning(LogGraphView,
                         "A node creation menu could not use row height {Height} ({Error})",
                         style_.rowHeight, ErrorCodeName(height.Error()));
        }
    }

    InvalidateLayout();
    InvalidatePaint();
}

ui::SearchBox* GraphActionMenu::SearchField() const noexcept {
    return searchBox_.Get();
}

ui::TreeView* GraphActionMenu::Tree() const noexcept {
    return tree_.Get();
}

SharedPtr<ui::Element> GraphActionMenu::FocusDelegate() const noexcept {
    return searchBox_.Get() != nullptr ? SharedPtr<ui::Element>(searchBox_)
                                       : SharedPtr<ui::Element>();
}

bool GraphActionMenu::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                        ui::KeyChord chord) noexcept {
    // 검색 상자 초점의 위·아래는 고른 항목 이동이다(UE SGraphActionMenu OnKeyDown — 한 줄 편집기는
    // 위·아래를 초점 이동으로 바꾸므로 본 이벤트 전에 받는다). 나무 초점이면 나무가 처리한다.
    const bool vertical = event.key == input::Key::Up || event.key == input::Key::Down;
    if (initialized_ && vertical && event.type == input::InputEventType::KeyDown &&
        !chord.control && !chord.alt && !chord.shift) {
        ui::Application* app = ui::Application::Find(*this);
        const SharedPtr<ui::Element> focus =
            app != nullptr ? app->GetFocus(user) : SharedPtr<ui::Element>();
        if (focus.Get() != nullptr && focus->IsWithin(*searchBox_)) {
            SelectNext(event.key == input::Key::Up ? -1 : 1);
            return true;
        }
    }

    return Element::OnPreviewKeyChord(user, event, chord);
}

ui::KeyReply GraphActionMenu::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 나무 초점에서 올라온 Enter는 고른 항목 실행이다(검색 상자의 Enter는 확정 알림으로 온다).
    if (initialized_ && key.input.type == input::InputEventType::KeyDown &&
        (key.input.key == input::Key::Enter || key.input.key == input::Key::NumpadEnter)) {
        if (!key.input.repeat) {
            (void)Confirm();
        }

        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

Vec2 GraphActionMenu::ComputeDesiredSize(float) const noexcept {
    return style_.size;
}

Result<void> GraphActionMenu::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const float padding = style_.padding;
    const float width = math::Max(0.0f, geometry.size.x - padding * 2.0f);
    const float searchHeight = searchBox_->GetDesiredSize().y;
    auto arranged = searchBox_->ArrangeIfNeeded(
        geometry.MakeChild({width, searchHeight}, {1, 0, 0, 1, padding, padding}, {}, {}));
    if (!arranged) {
        return arranged;
    }

    const float treeTop = padding + searchHeight + style_.searchGap;
    const float treeHeight = math::Max(0.0f, geometry.size.y - treeTop - padding);
    return tree_->ArrangeIfNeeded(
        geometry.MakeChild({width, treeHeight}, {1, 0, 0, 1, padding, treeTop}, {}, {}));
}

Result<void> GraphActionMenu::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    // 다른 메뉴와 같은 바탕·외곽선이다(UE "Menu.Background" — 활성 테마 "Menu").
    const ui::StyleBrush* const brushes[] = {&menuStyle_.background, &menuStyle_.outline};
    for (const ui::StyleBrush* brush : brushes) {
        if (brush->mode == ui::BrushMode::None) {
            continue;
        }

        auto painted =
            list.TryAddBrush(GetGeometry(), brush->Resolve(list.Theme(), list.ColorContext()),
                             LinearColor{1, 1, 1, 1}, layer);
        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

uint32 GraphActionMenu::ChildCount(uint64 key) const noexcept {
    return key < nodes_.Size() ? nodes_[key].childCount : 0;
}

uint64 GraphActionMenu::ChildKey(uint64 key, uint32 index) const noexcept {
    if (key >= nodes_.Size() || index >= nodes_[key].childCount) {
        return 0;
    }

    return children_[nodes_[key].firstChild + index];
}

bool GraphActionMenu::IsCategoryKey(uint64 key) const noexcept {
    return key != 0 && key < nodes_.Size() && nodes_[key].entry == NoEntry;
}

StringView GraphActionMenu::KeyLabel(uint64 key) const noexcept {
    return key != 0 && key < nodes_.Size() ? nodes_[key].label : StringView();
}

StringView GraphActionMenu::KeyToolTip(uint64 key) const noexcept {
    if (key == 0 || key >= nodes_.Size() || nodes_[key].entry == NoEntry) {
        return {};
    }

    return entries_[nodes_[key].entry].tooltip;
}

Result<void> GraphActionMenu::KeyHighlights(uint64 key,
                                            Array<ui::TextByteRange>& out) const noexcept {
    out.Clear();
    const StringView label = KeyLabel(key);
    for (usize term = 0; term < terms_.Count(); ++term) {
        const StringView folded = terms_.Term(term);
        if (folded.IsEmpty() || folded.ByteCount() > label.ByteCount()) {
            continue;
        }

        for (usize at = 0; at + folded.ByteCount() <= label.ByteCount(); ++at) {
            if (!GraphActionMenuMatchesAt(label, at, folded)) {
                continue;
            }

            if (auto pushed = out.TryPushBack(ui::TextByteRange{at, at + folded.ByteCount()});
                !pushed) {
                out.Clear();
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void GraphActionMenu::ApplyStyles(const ui::UiHostServices& host) noexcept {
    const ui::MenuStyle* style = host.FindStyle<ui::MenuStyle>(ui::MenuStyleName);
    const ui::MenuStyle& next = style != nullptr ? *style : ui::DefaultMenuStyle();
    if (!(next == menuStyle_)) {
        menuStyle_ = next;
        InvalidatePaint();
    }
}

Result<void> GraphActionMenu::Rebuild() noexcept {
    const auto fail = [this](ErrorCode error) noexcept {
        nodes_.Clear();
        children_.Clear();
        entryNodes_.Clear();
        shownCount_ = 0;
        if (tree_.Get() != nullptr) {
            tree_->ClearSelection();
            tree_->Refresh();
        }

        Log::Warning(LogGraphView, "A node creation menu could not filter its entries ({Error})",
                     ErrorCodeName(error));
        return Result<void>::Failure(error);
    };

    if (auto parsed = terms_.Parse(search_.View()); !parsed) {
        return fail(parsed.Error());
    }

    Array<uint32> shown(allocator_);
    if (auto reserved = shown.TryReserve(entries_.Size()); !reserved) {
        return fail(reserved.Error());
    }

    // 가장 높은 점수 항목을 고른다 — 같으면 먼저(정렬 순서) 것이다(UE ScoreAndAddActions).
    Optional<uint32> best;
    int64 bestScore = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Optional<int64> score = nodegraph::ScoreGraphAction(texts_[index], terms_);
        if (!score) {
            continue;
        }

        (void)shown.TryPushBack(static_cast<uint32>(index));
        if (!terms_.IsEmpty() && (!best || *score > bestScore)) {
            best = static_cast<uint32>(index);
            bestScore = *score;
        }
    }

    if (auto built = BuildTree(shown.View()); !built) {
        return fail(built.Error());
    }

    shownCount_ = shown.Size();
    tree_->ClearSelection();
    tree_->Refresh();
    tree_->CollapseAll();
    if (!terms_.IsEmpty() || shownCount_ < GraphActionMenuExpandAllBelow) {
        if (auto expanded = tree_->ExpandAll(); !expanded) {
            return fail(expanded.Error());
        }
    }

    SelectKey(best ? KeyOfEntry(*best) : 0);
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> GraphActionMenu::BuildTree(Span<const uint32> shown) noexcept {
    nodes_.Clear();
    children_.Clear();
    entryNodes_.Clear();
    if (auto sized = entryNodes_.TryResize(entries_.Size()); !sized) {
        return sized;
    }

    for (uint32& node : entryNodes_) {
        node = 0;
    }

    MenuNode root;
    root.entry = NoEntry;
    if (auto pushed = nodes_.TryPushBack(root); !pushed) {
        return pushed;
    }

    for (const uint32 index : shown) {
        const nodegraph::GraphActionEntry& entry = entries_[index];
        uint32 parent = 0;
        StringView rest = entry.category;
        while (!rest.IsEmpty()) {
            const usize split =
                rest.Find(GraphActionMenuCategorySeparator, StringComparison::CaseSensitive);
            const bool last = split == StringView::NotFound;
            const StringView piece =
                TrimGraphActionMenuPiece(last ? rest : rest.SliceBytes(0, split));
            rest = last ? StringView() : rest.SliceBytes(split + 1, rest.ByteCount() - split - 1);
            if (piece.IsEmpty()) {
                continue;
            }

            auto category = FindOrAddCategory(parent, piece, entry.grouping);
            if (!category) {
                return Result<void>::Failure(category.Error());
            }

            parent = category.Value();
        }

        MenuNode leaf;
        leaf.label = entry.displayName;
        leaf.parent = parent;
        leaf.entry = index;
        leaf.grouping = entry.grouping;
        entryNodes_[index] = static_cast<uint32>(nodes_.Size());
        if (auto pushed = nodes_.TryPushBack(leaf); !pushed) {
            return pushed;
        }
    }

    // 자식 목록: 부모별로 모으고, 같은 부모 안은 분류 먼저 → grouping 큰 것 → 이름(대소문자 무시,
    // 그다음 byte) → 만든 순서다(UE GraphActionNode AlphabeticalNodeCompare).
    if (auto reserved = children_.TryReserve(nodes_.Size()); !reserved) {
        return reserved;
    }

    for (uint32 node = 1; node < nodes_.Size(); ++node) {
        (void)children_.TryPushBack(node);
    }

    const Array<MenuNode>& nodes = nodes_;
    algo::Sort(children_.View(), [&nodes](uint32 left, uint32 right) noexcept {
        const MenuNode& a = nodes[left];
        const MenuNode& b = nodes[right];
        if (a.parent != b.parent) {
            return a.parent < b.parent;
        }

        // UE AlphabeticalNodeCompare: grouping 큰 것 → 분류가 항목보다 먼저 → 이름.
        if (a.grouping != b.grouping) {
            return a.grouping > b.grouping;
        }

        const bool aCategory = a.entry == NoEntry;
        const bool bCategory = b.entry == NoEntry;
        if (aCategory != bCategory) {
            return aCategory;
        }

        if (const int folded = CompareIgnoringAsciiCase(a.label, b.label); folded != 0) {
            return folded < 0;
        }

        if (const int exact = StringView::CompareBytes(a.label, b.label); exact != 0) {
            return exact < 0;
        }

        return left < right;
    });

    for (usize at = 0; at < children_.Size();) {
        const uint32 parent = nodes_[children_[at]].parent;
        usize end = at;
        while (end < children_.Size() && nodes_[children_[end]].parent == parent) {
            ++end;
        }

        nodes_[parent].firstChild = static_cast<uint32>(at);
        nodes_[parent].childCount = static_cast<uint32>(end - at);
        at = end;
    }

    return Result<void>::Success();
}

Result<uint32> GraphActionMenu::FindOrAddCategory(uint32 parent, StringView label,
                                                  int32 grouping) noexcept {
    for (uint32 node = 1; node < nodes_.Size(); ++node) {
        MenuNode& existing = nodes_[node];
        if (existing.parent == parent && existing.entry == NoEntry && existing.label == label) {
            existing.grouping = math::Max(existing.grouping, grouping);
            return Result<uint32>::Success(node);
        }
    }

    MenuNode category;
    category.label = label;
    category.parent = parent;
    category.entry = NoEntry;
    category.grouping = grouping;
    const auto index = static_cast<uint32>(nodes_.Size());
    if (auto pushed = nodes_.TryPushBack(category); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(index);
}

uint64 GraphActionMenu::KeyOfEntry(uint32 entry) const noexcept {
    return entry < entryNodes_.Size() ? entryNodes_[entry] : 0;
}

void GraphActionMenu::SelectKey(uint64 key) noexcept {
    tree_->ClearSelection();
    if (key == 0) {
        return;
    }

    if (auto selected = tree_->SetItemSelection(key, true); !selected) {
        Log::Warning(LogGraphView, "A node creation menu could not select an entry ({Error})",
                     ErrorCodeName(selected.Error()));
        return;
    }

    if (auto index = tree_->FindIndex(key); index) {
        (void)tree_->ScrollIndexIntoView(index.Value());
    }
}

Result<void> GraphActionMenu::CollectVisibleLeaves(uint32 node, Array<uint64>& out) const noexcept {
    if (node >= nodes_.Size()) {
        return Result<void>::Success();
    }

    const MenuNode& parent = nodes_[node];
    for (uint32 index = 0; index < parent.childCount; ++index) {
        const uint32 child = children_[parent.firstChild + index];
        if (nodes_[child].entry != NoEntry) {
            if (auto pushed = out.TryPushBack(child); !pushed) {
                return pushed;
            }

            continue;
        }

        if (tree_->IsExpanded(child)) {
            if (auto nested = CollectVisibleLeaves(child, out); !nested) {
                return nested;
            }
        }
    }

    return Result<void>::Success();
}

void GraphActionMenu::OnSearchChanged(StringView text) noexcept {
    search_.Clear();
    if (auto copied = search_.TryAppend(text); !copied) {
        Log::Warning(LogGraphView, "A node creation menu could not keep its search ({Error})",
                     ErrorCodeName(copied.Error()));
        return;
    }

    // 실패는 Rebuild가 Warning으로 남긴다(목록은 빈 채다).
    (void)Rebuild();
}

void GraphActionMenu::OnSearchCommitted(StringView text, ui::TextCommitReason reason) noexcept {
    (void)text;
    if (reason == ui::TextCommitReason::Enter) {
        (void)Confirm();
    }
}

void GraphActionMenu::OnItemClicked(uint64 key) noexcept {
    if (key == 0 || key >= nodes_.Size()) {
        return;
    }

    if (nodes_[key].entry == NoEntry) {
        // 분류는 펼침을 바꾼다.
        if (auto toggled = tree_->SetExpanded(key, !tree_->IsExpanded(key)); !toggled) {
            Log::Warning(LogGraphView, "A node creation menu could not expand a category ({Error})",
                         ErrorCodeName(toggled.Error()));
        }

        return;
    }

    Run(nodes_[key].entry);
}

void GraphActionMenu::Run(uint32 entry) noexcept {
    if (entry >= entries_.Size()) {
        return;
    }

    // 처리기가 메뉴를 닫아 이 요소가 트리에서 떨어져도 호출 동안 산다(MenuRow::OnActivated와 같다).
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    const nodegraph::GraphActionEntry chosen = entries_[entry];
    onChoose_.ExecuteIfBound(chosen);
}

} // namespace rocks::editor
