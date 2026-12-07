#include <ToolElements/Controls/CheckBoxList.h>

#include "CheckBoxListRow.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCheckBoxList{"ToolElements.CheckBoxList"};
// 체크 열 폭이다(UE CheckBoxList::CheckBoxColumnWidth).
constexpr float CheckBoxColumnWidth = 23.0f;
constexpr StringView CheckColumnId = "CheckBox";
constexpr StringView ItemColumnId = "Item";
// 행 최소 높이다(체크 상자 한 줄 — 항목 요소가 더 높으면 잰 높이다).
constexpr float CheckBoxListMinRowHeight = 20.0f;

} // namespace

CheckBoxList::CheckBoxList(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Frame(allocator), allocator_(allocator), shaper_(Move(shaper)), items_(allocator) {
}

CheckBoxList::~CheckBoxList() noexcept = default;

Result<void> CheckBoxList::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String label(allocator_);
    if (args.itemHeaderLabel.IsValid()) {
        if (auto resolved = shaper_->Resolve(args.itemHeaderLabel, label); !resolved) {
            return resolved;
        }
    }

    auto header = SharedPtr<HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto check = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
    auto list =
        SharedPtr<ListView>::TryMake(allocator_, allocator_, static_cast<TableRowSource&>(*this));
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    if (!header || !check || !list || !column) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 머리 체크 상자는 모델 상태를 따른다(UE IsChecked 속성 — 누르면 바뀔 값만 알린다).
    check.Value()->BindState(
        Delegate<CheckState()>::CreateLambda([this]() noexcept { return headerState_; }));
    check.Value()->SetOnChanged(Delegate<void(CheckState)>::CreateLambda(
        [this](CheckState state) noexcept { HandleHeaderChanged(state); }));
    check.Value()->SetVisibility(args.includeGlobalCheckBoxInHeaderRow ? Visibility::Visible
                                                                       : Visibility::Hidden);

    auto built = header.Value()->Initialize(NormalFontSize);
    if (built) {
        auto added = header.Value()->AddColumn({.id = CheckColumnId,
                                                .sizing = HeaderColumnSizing::Fixed,
                                                .width = CheckBoxColumnWidth,
                                                .align = StackAlignment::Center,
                                                .sortable = false,
                                                .hideable = false,
                                                .content = check.Value()});
        built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (built) {
        auto added = header.Value()->AddColumn(
            {.id = ItemColumnId, .label = label.View(), .sortable = false, .hideable = false});
        built = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (built) {
        list.Value()->SetSelectionMode(ListSelectionMode::None);
        list.Value()->SetRowHeightMode(ListRowHeightMode::Measured);
        built = list.Value()->SetRowHeight(CheckBoxListMinRowHeight);
    }

    if (built) {
        list.Value()->SetHeaderRow(header.Value());
        built = column.Value()->TryAddSlot(header.Value(), {});
    }

    if (built) {
        built = column.Value()->TryAddSlot(list.Value(), {.rule = StackSizeRule::Fill});
    }

    // 바탕은 없다(UE SCheckBoxList는 테두리 없는 SCompoundWidget — 목록 행이 그린다).
    if (built) {
        built = SetStyleBrush(StyleBrush::None());
    }

    if (built) {
        built = TryAddChild(column.Value());
    }

    if (!built) {
        return built;
    }

    header_ = header.Value();
    headerCheck_ = check.Value();
    list_ = list.Value();
    onChanged_ = Move(args.onItemCheckStateChanged);
    initialized_ = true;
    UpdateHeaderState();
    return Result<void>::Success();
}

Result<usize> CheckBoxList::AddItem(const Text& text, bool checked) noexcept {
    if (!initialized_) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    String resolved(allocator_);
    if (text.IsValid()) {
        if (auto made = shaper_->Resolve(text, resolved); !made) {
            return Result<usize>::Failure(made.Error());
        }
    }

    // 글자 항목이다(UE STextBlock).
    auto label = MakePlainLabel(allocator_, *shaper_, resolved.View(), NormalFontSize);
    if (!label) {
        return Result<usize>::Failure(label.Error());
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    return AddItem(SharedPtr<Element>(label.Value()), checked);
}

Result<usize> CheckBoxList::AddItem(const SharedPtr<Element>& content, bool checked) noexcept {
    if (!initialized_) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    // 다른 트리에 있는 요소는 받지 않는다(조용히 떼어 오지 않는다).
    if (!content || content->Parent() || content->FindUiHostServices()) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = items_.Size();
    if (auto pushed = items_.TryPushBack({.key = nextKey_, .content = content, .checked = checked});
        !pushed) {
        return Result<usize>::Failure(pushed.Error());
    }

    ++nextKey_;
    UpdateHeaderState();
    list_->Refresh();
    return Result<usize>::Success(index);
}

Result<void> CheckBoxList::RemoveItem(usize index) noexcept {
    if (index >= items_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto removed = items_.TryRemoveAt(index); !removed) {
        return removed;
    }

    UpdateHeaderState();
    list_->Refresh();
    return Result<void>::Success();
}

void CheckBoxList::RemoveAll() noexcept {
    items_.Clear();
    UpdateHeaderState();
    if (list_) {
        list_->Refresh();
    }
}

bool CheckBoxList::IsItemChecked(usize index) const noexcept {
    return index < items_.Size() && items_[index].checked;
}

Result<void> CheckBoxList::SetItemChecked(usize index, bool checked) noexcept {
    if (index >= items_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    items_[index].checked = checked;
    UpdateHeaderState();
    return Result<void>::Success();
}

Result<void> CheckBoxList::Values(Array<bool>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(items_.Size()); !reserved) {
        return reserved;
    }

    for (const Item& item : items_) {
        (void)out.TryPushBack(item.checked);
    }

    return Result<void>::Success();
}

usize CheckBoxList::Count() const noexcept {
    return items_.Size();
}

CheckState CheckBoxList::HeaderState() const noexcept {
    return headerState_;
}

CheckBox* CheckBoxList::HeaderCheckBox() const noexcept {
    return headerCheck_.Get();
}

ListView* CheckBoxList::List() const noexcept {
    return list_.Get();
}

HeaderRow* CheckBoxList::Header() const noexcept {
    return header_.Get();
}

uint32 CheckBoxList::RootCount() const noexcept {
    return static_cast<uint32>(items_.Size());
}

uint64 CheckBoxList::RootKey(uint32 index) const noexcept {
    return index < items_.Size() ? items_[index].key : 0;
}

Result<SharedPtr<Element>> CheckBoxList::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<CheckBoxListRow>::TryMake(allocator, allocator, *header_);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<Element>>::Success(row.Value())
                 : Result<SharedPtr<Element>>::Failure(ready.Error());
}

Result<void> CheckBoxList::BindRow(Element& row, TableItem item) noexcept {
    const Optional<usize> index = IndexOfKey(item.key);
    if (!index) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto& line = StaticElementCast<CheckBoxListRow>(row);
    if (auto bound = line.Bind(items_[index.Value()].content); !bound) {
        return bound;
    }

    // 행 체크 상자는 항목 값을 따른다(UE SItemPair IsChecked — 키로 찾아 다시 쓴 행도 맞다).
    const uint64 key = item.key;
    line.Check().BindState(Delegate<CheckState()>::CreateLambda([this, key]() noexcept {
        const Optional<usize> found = IndexOfKey(key);
        return found && items_[found.Value()].checked ? CheckState::Checked : CheckState::Unchecked;
    }));
    line.Check().SetOnChanged(Delegate<void(CheckState)>::CreateLambda(
        [this, key](CheckState state) noexcept { HandleItemChanged(key, state); }));
    return Result<void>::Success();
}

void CheckBoxList::ReleaseRow(Element& row, TableItem) noexcept {
    auto& line = StaticElementCast<CheckBoxListRow>(row);
    line.Check().BindState({});
    line.Check().SetOnChanged({});
    line.Unbind();
}

Optional<usize> CheckBoxList::IndexOfKey(uint64 key) const noexcept {
    usize low = 0;
    usize high = items_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (items_[middle].key < key) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < items_.Size() && items_[low].key == key) {
        return low;
    }

    return {};
}

void CheckBoxList::HandleItemChanged(uint64 key, CheckState state) noexcept {
    const Optional<usize> index = IndexOfKey(key);
    if (!index) {
        Log::Warning(LogCheckBoxList, "A check box row has no item (key {Key})", key);
        return;
    }

    items_[index.Value()].checked = state == CheckState::Checked;
    UpdateHeaderState();
    onChanged_.ExecuteIfBound(static_cast<int32>(index.Value()));
}

void CheckBoxList::HandleHeaderChanged(CheckState state) noexcept {
    const bool checked = state == CheckState::Checked;
    for (Item& item : items_) {
        item.checked = checked;
    }

    headerState_ = checked ? CheckState::Checked : CheckState::Unchecked;
    onChanged_.ExecuteIfBound(-1);
}

void CheckBoxList::UpdateHeaderState() noexcept {
    bool anyChecked = false;
    bool anyUnchecked = false;
    for (const Item& item : items_) {
        anyChecked = anyChecked || item.checked;
        anyUnchecked = anyUnchecked || !item.checked;
    }

    headerState_ = anyChecked && anyUnchecked ? CheckState::Indeterminate
                   : anyChecked               ? CheckState::Checked
                                              : CheckState::Unchecked;
}

} // namespace rocks::ui
