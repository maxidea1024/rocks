#include <GraphView/GraphPalette.h>

#include "GraphActionDragOperation.h"
#include "GraphActionTree.h"
#include "GraphActionTreeKeys.h"
#include "GraphActionTreeRow.h"
#include "GraphViewClipboard.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 노드 팔레트다(Docs/Design/NodeGraph 11.4.13절 GD-V102–GD-V105·GD-V148).
namespace rocks::editor {

namespace {

// 검색 상자와 분류 트리 사이 간격이다(논리 px — 노드 메뉴와 같다).
constexpr float GraphPaletteSearchGap = 4.0f;
constexpr float GraphPaletteRowHeight = 20.0f;
constexpr float GraphPaletteRowGap = 4.0f;
// 빈 목록 글의 둘레 여백이다.
constexpr float GraphPaletteEmptyPadding = 8.0f;
// 호스트가 자리를 정하지 않을 때의 크기다.
constexpr Vec2 GraphPaletteDesiredSize{240.0f, 320.0f};

const nodegraph::GraphActionEntry GraphPaletteEmptyEntry{};

} // namespace

GraphPalette::GraphPalette(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), search_(allocator) {
}

GraphPalette::~GraphPalette() noexcept {
    // 메뉴 함수가 this를 잡았다.
    if (entryMenu_) {
        entryMenu_->DisconnectMenu();
    }
}

Result<void> GraphPalette::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (shaper_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto actions = SharedPtr<GraphActionTree>::TryMake(allocator_, allocator_, shaper_);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, GraphViewClipboard());
    if (!actions || !search) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *actions.Value());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    // 검색은 바로 거른다(노드 메뉴와 같다).
    ui::SearchBox::Args args;
    args.delayChanges = false;
    args.onTextChanged =
        Delegate<void(StringView)>::CreateRaw(this, &GraphPalette::OnSearchChanged);
    if (auto ready = search.Value()->Initialize(Move(args)); !ready) {
        return ready;
    }

    actions.Value()->SetRowMetrics(GraphPaletteRowHeight, GraphPaletteRowGap, ui::NormalFontSize);
    tree.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    tree.Value()->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateRaw(this, &GraphPalette::OnItemDoubleClicked));
    tree.Value()->SetOnRowDragDetected(
        ui::ListView::RowDragHandler::CreateRaw(this, &GraphPalette::OnRowDrag));
    if (auto height = tree.Value()->SetRowHeight(GraphPaletteRowHeight); !height) {
        return height;
    }

    auto empty = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!empty || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    empty.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    empty.Value()->SetVisibility(ui::Visibility::Collapsed);
    if (auto wrapped = empty.Value()->SetLayoutOptions(0, text::TextAlignment::Left, true);
        !wrapped) {
        return wrapped;
    }

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &GraphPalette::MakeEntryMenu));

    auto added = TryAddChild(search.Value());
    if (added) {
        added = TryAddChild(tree.Value());
    }

    if (added) {
        added = TryAddChild(empty.Value());
    }

    if (added) {
        added = TryAddChild(menu.Value());
    }

    if (!added) {
        return added;
    }

    actions_ = actions.Value();
    searchBox_ = search.Value();
    tree_ = tree.Value();
    empty_ = empty.Value();
    entryMenu_ = menu.Value();
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> GraphPalette::SetEntries(Span<const nodegraph::GraphActionEntry> entries) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (entries.IsEmpty()) {
        return ClearEntries();
    }

    // 마디 번호는 바뀌므로 접은 분류와 고른 것을 경로와 항목으로 적어 둔다.
    Array<String> collapsed(allocator_);
    String selectedCategory(allocator_);
    String selectedEntryCategory(allocator_);
    Optional<nodegraph::GraphActionEntry> selectedEntry;
    Result<void> kept = Result<void>::Success();
    for (uint64 key = 1; kept && key < actions_->KeyCount(); ++key) {
        if (!actions_->IsCategoryKey(key) || tree_->IsExpanded(key)) {
            continue;
        }

        String path(allocator_);
        kept = actions_->CategoryPath(key, path);
        if (kept) {
            kept = collapsed.TryPushBack(Move(path));
        }
    }

    if (const Optional<uint64> selected = tree_->SelectedKey(); kept && selected) {
        if (const Optional<usize> entry = actions_->EntryOfKey(*selected)) {
            selectedEntry = actions_->EntryAt(*entry);
            kept = selectedEntryCategory.TryAppend(selectedEntry->category);
            selectedEntry->category = selectedEntryCategory.View();
        } else if (actions_->IsCategoryKey(*selected)) {
            kept = actions_->CategoryPath(*selected, selectedCategory);
        }
    }

    if (!kept) {
        // 앞 항목의 글은 곧 사라질 수 있으므로 남기지 않는다.
        (void)ClearEntries();
        return kept;
    }

    const double offset = tree_->ScrollOffset();
    const Result<void> set = actions_->SetEntries(entries);
    // 항목을 바꾸지 못했으면 빈 목록을 보인다.
    if (auto rebuilt = Rebuild(); !set || !rebuilt) {
        return Result<void>::Failure(!set ? set.Error() : rebuilt.Error());
    }

    for (const String& path : collapsed) {
        if (const uint64 key = actions_->FindCategoryKey(path.View()); key != 0) {
            (void)tree_->SetExpanded(key, false);
        }
    }

    const uint64 key = selectedEntry ? actions_->FindEntryKey(*selectedEntry)
                                     : actions_->FindCategoryKey(selectedCategory.View());
    if (key != 0) {
        if (auto selected = tree_->SetItemSelection(key, true); !selected) {
            return selected;
        }
    }

    return tree_->SetScrollOffset(offset);
}

Result<void> GraphPalette::ClearEntries() noexcept {
    const Result<void> cleared = actions_->SetEntries({});
    const Result<uint64> rebuilt = Rebuild();
    return !cleared  ? Result<void>::Failure(cleared.Error())
           : rebuilt ? Result<void>::Success()
                     : Result<void>::Failure(rebuilt.Error());
}

Result<void> GraphPalette::SetSearch(StringView text) noexcept {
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

    auto best = Rebuild();
    if (!best) {
        return Result<void>::Failure(best.Error());
    }

    SelectGraphActionKey(*tree_, best.Value());
    return Result<void>::Success();
}

void GraphPalette::SetKeyTextSource(GraphActionKeyText&& source) noexcept {
    if (initialized_) {
        actions_->SetKeyTextSource(Move(source));
    }
}

void GraphPalette::RefreshKeyTexts() noexcept {
    if (initialized_) {
        // 항목은 그대로고 글만 바뀌므로 행을 다시 묶는다(RefreshItems는 같은 항목의 행을 그대로
        // 둔다).
        tree_->Refresh();
    }
}

void GraphPalette::SetSwatchSource(SwatchSource&& source) noexcept {
    if (initialized_) {
        actions_->SetSwatchSource(Move(source));
    }
}

void GraphPalette::SetOnEntryActivated(EntryHandler&& handler) noexcept {
    activated_ = Move(handler);
}

void GraphPalette::SetOnExtendEntryMenu(EntryMenuHandler&& handler) noexcept {
    extendMenu_ = Move(handler);
}

Result<void> GraphPalette::SetEmptyText(const Text& text) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto bound = empty_->BindText(ui::BlankIfEmpty(text), shaper_,
                                      ui::FontStyle{.size = ui::NormalFontSize});
        !bound) {
        return bound;
    }

    hasEmptyText_ = !text.IsEmpty();
    UpdateEmptyText();
    return Result<void>::Success();
}

void GraphPalette::UpdateEmptyText() noexcept {
    empty_->SetVisibility(hasEmptyText_ && actions_->EntryCount() == 0
                              ? ui::Visibility::HitTestInvisible
                              : ui::Visibility::Collapsed);
}

ui::MenuAnchor* GraphPalette::EntryMenu() const noexcept {
    return entryMenu_.Get();
}

bool GraphPalette::OpenEntryMenu(usize index, Vec2 window, uint32 user) noexcept {
    ui::AffineTransform2D inverse;
    if (index >= EntryCount() || !extendMenu_.IsBound() ||
        !GetGeometry().render.TryInverse(inverse)) {
        return false;
    }

    menuEntry_ = index;
    if (auto opened = entryMenu_->OpenAt(inverse.Apply(window), user, ui::FocusCause::Pointer);
        !opened) {
        Log::Warning(LogGraphView, "The menu of a graph palette entry could not open ({Error})",
                     ErrorCodeName(opened.Error()));
        return false;
    }

    return true;
}

Result<SharedPtr<ui::Element>> GraphPalette::MakeEntryMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (!extendMenu_.IsBound() || menuEntry_ >= EntryCount()) {
        return Made::Failure(ErrorCode::NotFound);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *entryMenu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), entryMenu_.Get());
    extendMenu_.ExecuteIfBound(actions_->EntryAt(menuEntry_), menu);
    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

Optional<usize> GraphPalette::EntryAtPoint(Vec2 window) const noexcept {
    if (!tree_->GetGeometry().Contains(window)) {
        return {};
    }

    for (usize child = 0; child < tree_->ChildCount(); ++child) {
        const auto* row = ui::ElementCast<GraphActionTreeRow>(tree_->ChildAt(child));
        if (row != nullptr && row->GetGeometry().Contains(window)) {
            return actions_->EntryOfKey(row->Key());
        }
    }

    return {};
}

ui::PointerReply GraphPalette::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!initialized_ || !extendMenu_.IsBound() || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    const Optional<usize> entry = EntryAtPoint(event.position);
    if (!entry) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        tree_->ClearSelection();
        if (auto selected = tree_->SetItemSelection(actions_->KeyOfEntry(*entry), true);
            !selected) {
            Log::Warning(LogGraphView, "A graph palette entry could not be selected ({Error})",
                         ErrorCodeName(selected.Error()));
        }

        (void)OpenEntryMenu(*entry, event.position, event.userId);
    }

    return {.handled = true};
}

usize GraphPalette::EntryCount() const noexcept {
    return initialized_ ? actions_->EntryCount() : 0;
}

const nodegraph::GraphActionEntry& GraphPalette::EntryAt(usize index) const noexcept {
    return initialized_ ? actions_->EntryAt(index) : GraphPaletteEmptyEntry;
}

usize GraphPalette::ShownEntryCount() const noexcept {
    return initialized_ ? actions_->ShownEntryCount() : 0;
}

Optional<usize> GraphPalette::SelectedEntry() const noexcept {
    if (!initialized_) {
        return {};
    }

    const Optional<uint64> key = tree_->SelectedKey();
    return key ? actions_->EntryOfKey(*key) : Optional<usize>();
}

Result<SharedPtr<ui::DragOperation>> GraphPalette::MakeDrag(usize index) noexcept {
    using Made = Result<SharedPtr<ui::DragOperation>>;
    if (index >= EntryCount()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto drag = SharedPtr<GraphActionDragOperation>::TryMake(allocator_, allocator_, shaper_);
    if (!drag) {
        return Made::Failure(drag.Error());
    }

    if (auto set = drag.Value()->SetEntry(actions_->EntryAt(index)); !set) {
        return Made::Failure(set.Error());
    }

    return Made::Success(drag.Value());
}

StringView GraphPalette::KeyLabel(uint64 key) const noexcept {
    return initialized_ ? actions_->KeyLabel(key) : StringView();
}

bool GraphPalette::IsCategoryKey(uint64 key) const noexcept {
    return initialized_ && actions_->IsCategoryKey(key);
}

ui::SearchBox* GraphPalette::SearchField() const noexcept {
    return searchBox_.Get();
}

ui::TreeView* GraphPalette::Tree() const noexcept {
    return tree_.Get();
}

SharedPtr<ui::Element> GraphPalette::FocusDelegate() const noexcept {
    return searchBox_.Get() != nullptr ? SharedPtr<ui::Element>(searchBox_)
                                       : SharedPtr<ui::Element>();
}

bool GraphPalette::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                     ui::KeyChord chord) noexcept {
    if (initialized_ && HandleGraphActionArrowKey(*this, user, event, chord, *searchBox_, *tree_,
                                                  *actions_, allocator_)) {
        return true;
    }

    return Element::OnPreviewKeyChord(user, event, chord);
}

Vec2 GraphPalette::ComputeDesiredSize(float) const noexcept {
    return GraphPaletteDesiredSize;
}

Result<void> GraphPalette::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const float width = geometry.size.x;
    const float searchHeight = searchBox_->GetDesiredSize().y;
    if (auto placed = searchBox_->ArrangeIfNeeded(
            geometry.MakeChild({width, searchHeight}, {1, 0, 0, 1, 0, 0}, {}, {}));
        !placed) {
        return placed;
    }

    if (auto placed =
            entryMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
        !placed) {
        return placed;
    }

    const float top = searchHeight + GraphPaletteSearchGap;
    if (empty_->GetVisibility() != ui::Visibility::Collapsed) {
        const float textWidth = math::Max(0.0f, width - GraphPaletteEmptyPadding * 2.0f);
        const Vec2 size{textWidth, empty_->MeasureForWidth(textWidth).y};
        if (auto placed = empty_->ArrangeIfNeeded(geometry.MakeChild(
                size, {1, 0, 0, 1, GraphPaletteEmptyPadding, top + GraphPaletteEmptyPadding}, {},
                {}));
            !placed) {
            return placed;
        }
    }

    return tree_->ArrangeIfNeeded(geometry.MakeChild(
        {width, math::Max(0.0f, geometry.size.y - top)}, {1, 0, 0, 1, 0, top}, {}, {}));
}

void GraphPalette::OnSearchChanged(StringView text) noexcept {
    search_.Clear();
    if (auto copied = search_.TryAppend(text); !copied) {
        Log::Warning(LogGraphView, "A graph palette could not keep its search ({Error})",
                     ErrorCodeName(copied.Error()));
        return;
    }

    // 실패는 Rebuild가 Warning으로 남긴다.
    if (auto best = Rebuild()) {
        SelectGraphActionKey(*tree_, best.Value());
    }
}

void GraphPalette::OnItemDoubleClicked(uint64 key) noexcept {
    if (const Optional<usize> entry = actions_->EntryOfKey(key)) {
        activated_.ExecuteIfBound(actions_->EntryAt(*entry));
        return;
    }

    if (!actions_->IsCategoryKey(key)) {
        return;
    }

    if (auto toggled = tree_->SetExpanded(key, !tree_->IsExpanded(key)); !toggled) {
        Log::Warning(LogGraphView, "A graph palette could not expand a category ({Error})",
                     ErrorCodeName(toggled.Error()));
    }
}

ui::PointerReply GraphPalette::OnRowDrag(uint64 key, const ui::PointerEvent&) noexcept {
    const Optional<usize> entry = actions_->EntryOfKey(key);
    if (!entry) {
        return {};
    }

    auto drag = MakeDrag(*entry);
    if (!drag) {
        Log::Warning(LogGraphView, "A graph palette entry could not be dragged ({Error})",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
}

Result<uint64> GraphPalette::Rebuild() noexcept {
    auto best = actions_->Filter(search_.View());
    tree_->ClearSelection();
    tree_->Refresh();
    tree_->CollapseAll();
    UpdateEmptyText();
    const Result<void> expanded = best ? tree_->ExpandAll() : Result<void>::Failure(best.Error());
    if (!expanded) {
        Log::Warning(LogGraphView, "A graph palette could not list its entries ({Error})",
                     ErrorCodeName(expanded.Error()));
        return Result<uint64>::Failure(expanded.Error());
    }

    InvalidateLayout();
    return best;
}

} // namespace rocks::editor
