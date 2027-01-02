#include <GraphView/GraphActionMenu.h>

#include "GraphActionTree.h"
#include "GraphActionTreeKeys.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Input/InputTypes.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::editor {

GraphActionMenu::GraphActionMenu(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                 ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      menuStyle_(ui::DefaultMenuStyle()), search_(allocator) {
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

    if (auto parts = BuildParts(); !parts) {
        return parts;
    }

    if (auto set = actions_->SetEntries(entries); !set) {
        return set;
    }

    onChoose_ = Move(onChoose);
    initialized_ = true;
    return Rebuild();
}

Result<void> GraphActionMenu::BuildParts() noexcept {
    auto actions = SharedPtr<GraphActionTree>::TryMake(allocator_, allocator_, shaper_);
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!actions || !search) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    actions_ = actions.Value();
    actions_->SetRowMetrics(style_.rowHeight, style_.rowGap, style_.rowFontSize);
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *actions_);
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

    tree.Value()->SetHighlightsSelectionAncestors(true);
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

usize GraphActionMenu::EntryCount() const noexcept {
    return actions_.Get() != nullptr ? actions_->EntryCount() : 0;
}

const nodegraph::GraphActionEntry& GraphActionMenu::EntryAt(usize index) const noexcept {
    static const nodegraph::GraphActionEntry Empty{};
    return actions_.Get() != nullptr ? actions_->EntryAt(index) : Empty;
}

usize GraphActionMenu::ShownEntryCount() const noexcept {
    return actions_.Get() != nullptr ? actions_->ShownEntryCount() : 0;
}

Optional<usize> GraphActionMenu::SelectedEntry() const noexcept {
    if (tree_.Get() == nullptr) {
        return {};
    }

    const Optional<uint64> key = tree_->SelectedKey();
    return key ? actions_->EntryOfKey(*key) : Optional<usize>();
}

Result<void> GraphActionMenu::VisibleEntries(Array<usize>& out) const noexcept {
    out.Clear();
    Array<uint64> leaves(allocator_);
    if (auto collected = CollectVisibleGraphActions(*tree_, *actions_, 0, leaves); !collected) {
        return collected;
    }

    if (auto reserved = out.TryReserve(leaves.Size()); !reserved) {
        return reserved;
    }

    for (const uint64 key : leaves) {
        if (const Optional<usize> entry = actions_->EntryOfKey(key)) {
            (void)out.TryPushBack(*entry);
        }
    }

    return Result<void>::Success();
}

void GraphActionMenu::SelectNext(int32 step) noexcept {
    SelectNextGraphAction(*tree_, *actions_, allocator_, step);
}

bool GraphActionMenu::Confirm() noexcept {
    if (const Optional<usize> selected = SelectedEntry()) {
        Run(*selected);
        return true;
    }

    // 고른 것이 없으면 보이는 항목이 하나일 때 그것이다(UE TryToSpawnActiveSuggestion).
    if (ShownEntryCount() != 1) {
        return false;
    }

    for (usize index = 0; index < actions_->EntryCount(); ++index) {
        if (actions_->KeyOfEntry(index) != 0) {
            Run(index);
            return true;
        }
    }

    return false;
}

bool GraphActionMenu::ChooseEntry(usize index) noexcept {
    if (index >= EntryCount()) {
        return false;
    }

    Run(index);
    return true;
}

void GraphActionMenu::SetStyle(const GraphActionMenuStyle& style) noexcept {
    if (style_ == style) {
        return;
    }

    style_ = style;
    if (tree_.Get() != nullptr) {
        actions_->SetRowMetrics(style_.rowHeight, style_.rowGap, style_.rowFontSize);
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
    if (initialized_ && HandleGraphActionArrowKey(*this, user, event, chord, *searchBox_, *tree_,
                                                  *actions_, allocator_)) {
        return true;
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
    return actions_.Get() != nullptr ? actions_->ChildCount(key) : 0;
}

uint64 GraphActionMenu::ChildKey(uint64 key, uint32 index) const noexcept {
    return actions_.Get() != nullptr ? actions_->ChildKey(key, index) : 0;
}

bool GraphActionMenu::IsCategoryKey(uint64 key) const noexcept {
    return actions_.Get() != nullptr && actions_->IsCategoryKey(key);
}

StringView GraphActionMenu::KeyLabel(uint64 key) const noexcept {
    return actions_.Get() != nullptr ? actions_->KeyLabel(key) : StringView();
}

StringView GraphActionMenu::KeyToolTip(uint64 key) const noexcept {
    return actions_.Get() != nullptr ? actions_->KeyToolTip(key) : StringView();
}

Result<void> GraphActionMenu::KeyHighlights(uint64 key,
                                            Array<ui::TextByteRange>& out) const noexcept {
    if (actions_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return actions_->KeyHighlights(key, out);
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
    auto best = actions_->Filter(search_.View());
    tree_->ClearSelection();
    tree_->Refresh();
    tree_->CollapseAll();
    Result<void> shown = best ? Result<void>::Success() : Result<void>::Failure(best.Error());
    if (shown &&
        (actions_->Searching() || actions_->ShownEntryCount() < GraphActionMenuExpandAllBelow)) {
        shown = tree_->ExpandAll();
    }

    if (!shown) {
        Log::Warning(LogGraphView, "A node creation menu could not filter its entries ({Error})",
                     ErrorCodeName(shown.Error()));
        return shown;
    }

    SelectGraphActionKey(*tree_, best.Value());
    InvalidateLayout();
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
    if (IsCategoryKey(key)) {
        // 분류는 펼침을 바꾼다.
        if (auto toggled = tree_->SetExpanded(key, !tree_->IsExpanded(key)); !toggled) {
            Log::Warning(LogGraphView, "A node creation menu could not expand a category ({Error})",
                         ErrorCodeName(toggled.Error()));
        }

        return;
    }

    if (const Optional<usize> entry = actions_->EntryOfKey(key)) {
        Run(*entry);
    }
}

void GraphActionMenu::Run(usize entry) noexcept {
    // 처리기가 메뉴를 닫아 이 요소가 트리에서 떨어져도 호출 동안 산다(MenuRow::OnActivated와 같다).
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    const nodegraph::GraphActionEntry chosen = actions_->EntryAt(entry);
    onChoose_.ExecuteIfBound(chosen);
}

} // namespace rocks::editor
