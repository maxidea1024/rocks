#include <UiCore/InputMetrics.h>
#include "../Scrolling/TouchPan.h"
#include <Base/NumericLimits.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollBar.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogList{"UiFramework.ListView"};

// 따로 정하지 않은 목록의 행 스타일 이름이다(UE와 같은 이름).
constexpr StringView TableViewRowStyleKey = "TableView.Row";

// 두 번 누르기 횟수다(PointerEvent::clickCount).
constexpr uint8 DoubleClickCount = 2;
// Measured 배치에서 잰 높이를 반영해 다시 맞추는 최대 횟수다.
constexpr uint32 MeasuredArrangePasses = 3;
// 맨 아래에서 이만큼 안이면 맨 아래를 보는 것으로 친다(논리 픽셀).
constexpr double FollowEndDistance = 4;
// 위로 올린 뒤에는 이만큼이다. 조금씩 올리는 스크롤이 맨 아래에 다시 붙지 않게 한다.
constexpr double FollowEndTolerance = 0.5;

// 행 기록 배열의 from 원소를 to로 옮기고 사이를 한 칸씩 민다(Element::MoveChildWithin과 같은
// 순서 — 붙은 행과 행 기록이 같이 움직인다).
template <class T>
void RotateRowRecord(Array<T>& records, usize from, usize to) noexcept {
    T held = Move(records[from]);
    while (from != to) {
        const usize next = from < to ? from + 1 : from - 1;
        records[from] = Move(records[next]);
        from = next;
    }

    records[to] = Move(held);
}

} // namespace

ListView::ListView(Allocator& allocator, TableRowSource& source) noexcept
    : Element(allocator), source_(source), allocator_(allocator), items_(allocator),
      rows_(allocator), spare_(allocator), spareRecords_(allocator), measured_(allocator),
      heightTree_(allocator), countTree_(allocator), keptIndices_(allocator),
      keepIndexOfKey_(allocator), glide_(allocator), selected_(allocator), presses_(allocator) {
    SetClipToBounds(true);
}

ListView::ListView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept
    : ListView(allocator, *source) {
    retainedSource_ = source.AsSharedPtr();
}

// 행 원본(사용자 코드)을 부르지 않는다 — 명시 해제는 ReleaseAllRows다(21.4절). 바깥 막대는 이
// 목록보다 오래 살 수 있어 끌기 연결을 끊는다(38.1절).
ListView::~ListView() noexcept {
    if (externalBar_) {
        externalBar_->SetOnScrolled({});
    }
}

void ListView::ReleaseAllRows() noexcept {
    // 행 해제 통지(원본 ReleaseRow — 사용자 코드)가 다시 부르면 바깥 반복의 번호가 어긋난다.
    if (releasingAll_) {
        Log::Warning(LogList, "ReleaseAllRows was called again while it was releasing rows");
        return;
    }

    releasingAll_ = true;
    for (usize i = items_.Size(); i > 0; --i) {
        if (i - 1 < items_.Size()) {
            RecycleRow(i - 1);
        }
    }

    releasingAll_ = false;

    // 명시 해제는 반납 보관 행도 원본에 돌려준다(행에 붙인 엔트리 Widget을 놓게 — 53.7.1절 3항).
    DiscardSpareRows(spare_.Size());
    InvalidateLayout();
}

Result<void> ListView::SetRowHeight(float height) noexcept {
    if (!math::IsFinite(height) || height <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (rowHeight_ != height) {
        rowHeight_ = height;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

void ListView::SetRowHeightMode(ListRowHeightMode mode) noexcept {
    if (heightMode_ != mode) {
        heightMode_ = mode;
        treeDirty_ = true;
        InvalidateLayout();
    }
}

ListRowHeightMode ListView::RowHeightMode() const noexcept {
    return heightMode_;
}

float ListView::EstimatedRowHeight() const noexcept {
    const usize count = measured_.Count();
    return count == 0 ? math::Max(rowHeight_, estimatedHeight_.ValueOr(rowHeight_))
                      : static_cast<float>(measuredSum_ / static_cast<double>(count));
}

Result<void> ListView::SetEstimatedRowHeight(Optional<float> height) noexcept {
    if (height && (!math::IsFinite(*height) || *height <= 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(estimatedHeight_ == height)) {
        estimatedHeight_ = height;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

void ListView::InvalidateRowHeights() noexcept {
    measured_.Clear();
    measuredSum_ = 0;
    treeDirty_ = true;
    InvalidateLayout();
}

Result<void> ListView::SetScrollOffset(double offset) noexcept {
    StopGlide();
    auto moved = MoveScrollOffset(offset);
    if (moved && offset == 0) {
        // 맨 위로 가라는 뜻이다. 위의 행이 추정보다 높아도 첫 행에 닿는다.
        anchorKey_.Reset();
    }

    return moved;
}

Result<void> ListView::MoveScrollOffset(double offset) noexcept {
    if (!math::IsFinite(offset) || offset < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    requestedIndex_.Reset();
    requestedKey_.Reset();
    focusUser_.Reset();
    if (offset_ == offset) {
        return Result<void>::Success();
    }

    // 조금 옮길 때는 보던 행을 기준으로 옮긴다. 위에서 새로 나온 행이 추정과 다른 높이여도 보던
    // 글이 옮긴 만큼만 움직인다. 멀리 옮기면 놓인 자리의 행이 새 기준이다.
    if (math::Abs(offset - offset_) < GetGeometry().size.y) {
        anchorDelta_ += offset - offset_;
    } else {
        anchorKey_.Reset();
    }

    scrolledUp_ = offset < offset_;
    following_ = false;
    offset_ = offset;
    InvalidateArrangement();
    return Result<void>::Success();
}

void ListView::SetFollowsEnd(bool follows) noexcept {
    followsEnd_ = follows;
    following_ = follows && ScrollDistanceRemaining() <= FollowEndDistance;
    toldFollowing_ = following_;
}

bool ListView::IsFollowingEnd() const noexcept {
    return following_;
}

void ListView::SetOnFollowingEndChanged(Delegate<void(bool)>&& callback) noexcept {
    followingChanged_ = Move(callback);
}

void ListView::HoldPlace() noexcept {
    holdsPlace_ = true;
}

bool ListView::IsPinnedToEnd() const noexcept {
    return followsEnd_ && following_ && !holdsPlace_ && !requestedIndex_;
}

void ListView::SettleFollowing() noexcept {
    const double limit = scrolledUp_ ? FollowEndTolerance : FollowEndDistance;
    following_ = followsEnd_ && ScrollDistanceRemaining() <= limit;
    holdsPlace_ = false;
    // 조금 올린 뒤에는 아래로 옮기거나 끝에 닿을 때까지 다시 붙지 않는다.
    scrolledUp_ = scrolledUp_ && !following_;
}

ListPlace ListView::GetPlace() const noexcept {
    return anchorKey_ ? ListPlace{.key = anchorKey_, .offset = anchorDelta_} : ListPlace{};
}

void ListView::SetPlace(const ListPlace& place) noexcept {
    CancelScrollIntoView();
    following_ = false;
    anchorKey_ = place.key;
    anchorIndex_ = 0;
    anchorDelta_ = place.offset;
    offset_ = place.key ? offset_ : 0.0;
    InvalidateArrangement();
}

double ListView::ScrollOffset() const noexcept {
    return offset_;
}

double ListView::MaxScrollOffset() const noexcept {
    return maxOffset_;
}

double ListView::ScrollDistanceRemaining() const noexcept {
    // SetScrollOffset은 다음 배치에서 잘리므로 그 전에는 끝을 넘어 있을 수 있다.
    return math::Max(0.0, maxOffset_ - offset_);
}

void ListView::SetPointerScrolling(bool enabled) noexcept {
    pointerScrolling_ = enabled;
}

void ListView::SetWrapHorizontalNavigation(bool enabled) noexcept {
    wrapHorizontalNavigation_ = enabled;
}

void ListView::SetSelectOnNavigation(bool enabled) noexcept {
    selectOnNavigation_ = enabled;
}

void ListView::SetSelectOnSpace(bool enabled) noexcept {
    selectOnSpace_ = enabled;
}

bool ListView::IsSelectOnSpace() const noexcept {
    return selectOnSpace_;
}

Result<void> ListView::SetWheelMultiplier(float multiplier) noexcept {
    if (!math::IsFinite(multiplier) || multiplier < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    wheelMultiplier_ = multiplier;
    return Result<void>::Success();
}

Result<void> ListView::SetWheelStep(Optional<float> step) noexcept {
    if (step && (!math::IsFinite(*step) || *step <= 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    wheelStep_ = step;
    return Result<void>::Success();
}

Optional<uint64> ListView::SelectedKey() const noexcept {
    return selected_.IsEmpty() ? Optional<uint64>{}
                               : Optional<uint64>(selected_[selected_.Size() - 1]);
}

Span<const uint64> ListView::SelectedKeys() const noexcept {
    return selected_.View();
}

bool ListView::IsSelected(uint64 key) const noexcept {
    for (auto value : selected_) {
        if (value == key) {
            return true;
        }
    }

    return false;
}

bool ListView::IsItemVisible(uint64 key) const noexcept {
    for (auto item : items_) {
        if (item.key == key) {
            return true;
        }
    }

    return false;
}

Result<uint32> ListView::FindIndex(uint64 key) noexcept {
    auto ready = PrepareItems();
    if (!ready) {
        return Result<uint32>::Failure(ready.Error());
    }

    const Optional<uint32> index = LocateItem(key);
    return index ? Result<uint32>::Success(*index) : Result<uint32>::Failure(ErrorCode::NotFound);
}

Optional<uint32> ListView::LocateItem(uint64 key) const noexcept {
    return source_.FindRootIndex(key);
}

void ListView::SetRangeAnchor(uint32 index, uint64 key) noexcept {
    rangeAnchor_ = index;
    rangeAnchorKey_ = key;
}

void ListView::SetNavigationIndex(uint32 index, uint64 key) noexcept {
    navigationIndex_ = index;
    navigationKey_ = key;
}

void ListView::ResetIndexState() noexcept {
    requestedIndex_.Reset();
    requestedKey_.Reset();
    focusUser_.Reset();
    navigationIndex_.Reset();
    navigationKey_.Reset();
    rangeAnchor_.Reset();
    rangeAnchorKey_.Reset();
    reanchor_ = false;
}

void ListView::ReanchorIndices() noexcept {
    if (!reanchor_ || !PrepareItems()) {
        return;
    }

    reanchor_ = false;
    const auto relocate = [this](Optional<uint32>& index, Optional<uint64>& key) noexcept {
        const Optional<uint32> found = index && key ? LocateItem(*key) : Optional<uint32>{};
        if (found) {
            index = found;
        } else {
            index.Reset();
            key.Reset();
        }
    };

    relocate(rangeAnchor_, rangeAnchorKey_);
    relocate(navigationIndex_, navigationKey_);
    relocate(requestedIndex_, requestedKey_);
    if (!requestedIndex_) {
        focusUser_.Reset();
    }
}

Optional<uint32> ListView::RowIndex(usize row) noexcept {
    // 다시 채움이 걸려 있으면 붙은 행·first_가 옛 항목 목록 기준이다 — 키로 지금 번호를 찾는다
    // (항목 목록에서 빠졌으면 빈 값).
    if (!refresh_ && !refreshItems_) {
        return first_ + static_cast<uint32>(row);
    }

    if (!PrepareItems()) {
        return {};
    }

    return LocateItem(items_[row].key);
}

void ListView::KeepTopItemInPlace(uint32 columns) noexcept {
    if (requestedIndex_) {
        return;
    }

    // 맨 위 행부터 남은 첫 항목을 찾아 그 줄이 옮긴 만큼 스크롤 위치를 옮긴다(넘침은 뒤에서
    // 막는다). 찾기는 옛 창 앞뒤로 붙은 행 수만큼 넓힌 범위에서 하고(보통 덧붙이기·앞 버림은 그
    // 안이다), 없으면 마지막 붙은 행 하나만 키로 찾는다(LocateItem — 기본 원본은 항목 수 비례).
    if (items_.IsEmpty()) {
        return;
    }

    const auto shift = [this, columns](usize row, uint32 found) noexcept {
        const uint32 before = (first_ + static_cast<uint32>(row)) / arrangedColumns_;
        const uint32 after = found / columns;
        offset_ += (static_cast<double>(after) - static_cast<double>(before)) * rowHeight_;
    };
    const auto rows = static_cast<uint32>(items_.Size());
    const uint32 count = ItemCount();
    const uint32 low = first_ > rows ? first_ - rows : 0;
    const uint32 high = first_ < count && count - first_ > 2 * rows ? first_ + 2 * rows : count;
    for (usize row = 0; row < items_.Size(); ++row) {
        if (const Optional<uint32> found = FindKeyFrom(items_[row].key, low, high)) {
            shift(row, *found);
            return;
        }
    }

    const usize last = items_.Size() - 1;
    if (const Optional<uint32> found = LocateItem(items_[last].key)) {
        shift(last, *found);
    }
}

void ListView::SelectionChanged(SelectionCause cause) noexcept {
    ++selectionVersion_;
    OnSelectionUpdated();
    InvalidatePaint();
    for (usize i = 0; i < items_.Size(); ++i) {
        SyncRowSelection(i);
        source_.SetRowSelected(*ChildAt(i), items_[i], rows_[i].selected);
    }

    selectionChanged_.ExecuteIfBound(cause);
}

void ListView::SetOnItemClicked(Delegate<void(uint64)>&& callback) noexcept {
    if (!callback) {
        itemClicked_.Unbind();
        presses_.Clear();
    } else {
        itemClicked_ = Move(callback);
    }
}

void ListView::SetOnItemDoubleClicked(Delegate<void(uint64)>&& callback) noexcept {
    itemDoubleClicked_ = Move(callback);
}

void ListView::SetOnRowDragDetected(RowDragHandler&& handler) noexcept {
    rowDrag_ = Move(handler);
    if (!rowDrag_) {
        dragPress_.Reset();
    }
}

void ListView::SetOnSelectionChanged(Delegate<void(SelectionCause)>&& callback) noexcept {
    if (!callback) {
        selectionChanged_.Unbind();
    } else {
        selectionChanged_ = Move(callback);
    }
}

void ListView::SetOnItemScrolledIntoView(Delegate<void(uint64)>&& callback) noexcept {
    if (!callback) {
        itemScrolled_.Unbind();
    } else {
        itemScrolled_ = Move(callback);
    }
}

void ListView::ClearSelection() noexcept {
    rangeAnchor_.Reset();
    rangeAnchorKey_.Reset();
    if (!selected_.IsEmpty()) {
        selected_.Clear();
        SelectionChanged(SelectionCause::Direct);
    }
}

void ListView::SetSelectionMode(ListSelectionMode mode) noexcept {
    if (selectionMode_ != mode) {
        selectionMode_ = mode;
        // 고를 수 없는 목록은 올린 행을 칠하지 않는다.
        InvalidatePaint();
    }

    if (mode == ListSelectionMode::None) {
        ClearSelection();
    } else if (mode != ListSelectionMode::Multi && selected_.Size() > 1) {
        // 마지막 키만 남긴다(고를 수 있는지는 다시 묻지 않는다 — 이미 고른 키를 줄이는 일이다).
        selected_[0] = selected_[selected_.Size() - 1];
        (void)selected_.TryRemoveAt(1, selected_.Size() - 1);
        SelectionChanged(SelectionCause::Direct);
    }
}

Result<void> ListView::ReplaceSelection(uint64 key, SelectionCause cause) noexcept {
    // 고를 수 없는 항목은 고르지 않는다(UE Private_SetItemSelection — 53.7.1절 8항).
    if (selectionMode_ == ListSelectionMode::None ||
        (selected_.Size() == 1 && selected_[0] == key) || !IsKeySelectable(key)) {
        return Result<void>::Success();
    }

    if (selected_.IsEmpty()) {
        auto added = selected_.TryPushBack(key);
        if (!added) {
            return added;
        }
    } else {
        selected_[0] = key;
        (void)selected_.TryRemoveAt(1, selected_.Size() - 1);
    }

    SelectionChanged(cause);
    return Result<void>::Success();
}

Result<void> ListView::SetItemSelection(uint64 key, bool selected) noexcept {
    return ChangeItemSelection(key, selected, SelectionCause::Direct);
}

Result<void> ListView::ChangeItemSelection(uint64 key, bool selected,
                                           SelectionCause cause) noexcept {
    if (selected) {
        auto index = FindIndex(key);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        if (!source_.IsItemSelectable(ItemAt(index.Value()))) {
            return Result<void>::Success();
        }

        if (selectionMode_ != ListSelectionMode::Multi) {
            return ReplaceSelection(key, cause);
        }

        if (!IsSelected(key)) {
            auto added = selected_.TryPushBack(key);
            if (!added) {
                return added;
            }

            SelectionChanged(cause);
        }
    } else {
        for (usize i = 0; i < selected_.Size(); ++i) {
            if (selected_[i] == key) {
                (void)selected_.TryRemoveAt(i);
                SelectionChanged(cause);
                break;
            }
        }
    }

    return Result<void>::Success();
}

Optional<uint64> ListView::RangeAnchorKey() const noexcept {
    return rangeAnchor_ ? rangeAnchorKey_ : Optional<uint64>{};
}

Result<void> ListView::SetRangeAnchorKey(uint64 key) noexcept {
    auto index = FindIndex(key);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    SetRangeAnchor(index.Value(), key);
    return Result<void>::Success();
}

Result<void> ListView::SelectAll() noexcept {
    if (selectionMode_ != ListSelectionMode::Multi) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 count = ItemCount();
    return count == 0 ? Result<void>::Success() : SelectRange(0, count - 1, SelectionCause::Direct);
}

Result<void> ListView::SelectRange(uint32 first, uint32 last, SelectionCause cause) noexcept {
    const uint32 count = ItemCount();
    if (first >= count || last >= count) {
        // 부르는 쪽이 낡은 번호를 넘겼다(계약 위반 — 조용히 줄이지 않는다).
        Log::Error(LogList, "The list range {First}..{Last} is outside its {Count} items", first,
                   last, count);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 begin = first < last ? first : last;
    const uint32 end = first < last ? last : first;
    Array<uint64> range(allocator_);
    auto reserved = range.TryEnsureCapacity(static_cast<usize>(end) - begin + 1);
    if (!reserved) {
        return reserved;
    }

    // 고를 수 없는 항목은 범위에서 뺀다(UE SelectRangeFromCurrentTo).
    for (uint32 i = begin;; ++i) {
        const TableItem item = ItemAt(i);
        if (source_.IsItemSelectable(item)) {
            (void)range.TryPushBack(item.key);
        }

        if (i == end) {
            break;
        }
    }

    selected_ = Move(range);
    SelectionChanged(cause);
    return Result<void>::Success();
}

Result<void> ListView::SelectIndex(uint32 index) noexcept {
    auto ready = PrepareItems();
    if (!ready) {
        return ready;
    }

    if (index >= ItemCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 key = ItemAt(index).key;
    SetRangeAnchor(index, key);
    return ReplaceSelection(key, SelectionCause::Direct);
}

void ListView::CancelScrollIntoView() noexcept {
    requestedIndex_.Reset();
    requestedKey_.Reset();
    focusUser_.Reset();
}

bool ListView::IsRefreshPending() const noexcept {
    return refresh_ || refreshItems_;
}

void ListView::SetScrollIntoViewAlignment(ScrollIntoViewAlignment alignment) noexcept {
    scrollAlignment_ = alignment;
}

Result<void> ListView::RequestIndex(uint32 index, Optional<uint32> focusUser,
                                    bool updateSelection) noexcept {
    auto ready = PrepareItems();
    if (!ready) {
        return ready;
    }

    if (index >= ItemCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StopGlide();
    const uint64 key = ItemAt(index).key;
    requestedIndex_ = index;
    requestedKey_ = key;
    requestedAlignment_.Reset();
    focusUser_ = focusUser;
    if (focusUser) {
        SetNavigationIndex(index, key);
        if (updateSelection && selectOnNavigation_) {
            // 키 이동·NavigateToIndex가 옮기며 고른 것이다(UE NavigationSelect — OnNavigation).
            auto changed = ReplaceSelection(key, SelectionCause::Navigation);
            if (!changed) {
                CancelScrollIntoView();
                return changed;
            }
        }
    }

    following_ = false;
    InvalidateArrangement();
    return Result<void>::Success();
}

Result<void> ListView::ScrollToEnd() noexcept {
    if (followsEnd_) {
        StopGlide();
        CancelScrollIntoView();
        following_ = true;
        holdsPlace_ = false;
        scrolledUp_ = false;
        InvalidateArrangement();
        return Result<void>::Success();
    }

    auto ready = PrepareItems();
    if (!ready) {
        return ready;
    }

    return ItemCount() == 0 ? SetScrollOffset(0) : ScrollIndexIntoView(ItemCount() - 1);
}

Result<void> ListView::ScrollIndexIntoView(uint32 index) noexcept {
    return RequestIndex(index, {});
}

Result<void> ListView::ScrollIndexIntoView(uint32 index,
                                           ScrollIntoViewAlignment alignment) noexcept {
    auto requested = RequestIndex(index, {});
    if (requested) {
        requestedAlignment_ = alignment;
    }

    return requested;
}

Result<void> ListView::NavigateToIndex(uint32 index, uint32 user) noexcept {
    return RequestIndex(index, user);
}

void ListView::Refresh() noexcept {
    ++stats_.refreshes;
    if (arranging_) {
        refreshDeferred_ = true;
        return;
    }

    presses_.Clear();
    ResetIndexState();
    treeDirty_ = true;
    refresh_ = true;
    refreshItems_ = false;
    InvalidateLayout();
}

void ListView::RefreshItems() noexcept {
    ++stats_.itemRefreshes;
    if (arranging_) {
        refreshItemsDeferred_ = true;
        return;
    }

    // 번호로 쥔 상태는 키로 다시 찾는다(ReanchorIndices — 누름 기록은 키라 그대로 두고, 반납하는
    // 행의 것만 RecycleRow가 지운다).
    if (!refresh_) {
        refreshItems_ = true;
        reanchor_ = true;
    }

    treeDirty_ = true;

    InvalidateLayout();
}

Vec2 ListView::ComputeDesiredSize(float) const noexcept {
    return {0, rowHeight_};
}

uint32 ListView::Columns(float) const noexcept {
    return 1;
}

float ListView::ColumnWidth(float availableWidth, uint32 columns) const noexcept {
    return availableWidth / static_cast<float>(columns);
}

Result<void> ListView::PrepareItems() noexcept {
    return Result<void>::Success();
}

uint32 ListView::ItemCount() const noexcept {
    return source_.RootCount();
}

TableItem ListView::ItemAt(uint32 index) const noexcept {
    return {.key = source_.RootKey(index), .listIndex = index};
}

const ListViewStats& ListView::Stats() const noexcept {
    return stats_;
}

void ListView::NoteHierarchyRebuild() noexcept {
    ++stats_.hierarchyRebuilds;
}

void ListView::ResetStats() noexcept {
    stats_ = {};
}

usize ListView::RowCount() const noexcept {
    return items_.Size();
}

TableItem ListView::ItemAtRow(usize row) const noexcept {
    return items_[row];
}

Result<void> ListView::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

bool ListView::RemoveChild(Element&) noexcept {
    return false;
}

void ListView::RecycleRow(usize index) noexcept {
    auto row = ChildRefAt(index);
    for (usize i = presses_.Size(); i > 0; --i) {
        if (presses_[i - 1].key == items_[index].key) {
            (void)presses_.TryRemoveAt(i - 1);
        }
    }

    // 트리에서 떨어진 목록은 행이 입력을 쥐고 있을 수 없다.
    if (Application* app = Application::Find(*this)) {
        app->ReleaseInputForSubtree(*row);
    }

    const TableItem item = items_[index];
    const uint32 kind = rows_[index].kind;
    (void)Element::RemoveChild(*row);
    // 목록이 물려준 글자색을 거둔다(원본이 행을 다른 곳에 쓸 수 있다). 기본값은 실패하지 않는다.
    (void)row->SetInheritedForeground(ColorRef{ColorSource::Foreground});
    NoteListRow(false);
    (void)items_.TryRemoveAt(index);
    (void)rows_.TryRemoveAt(index);
    // 목록 기록을 먼저 지운 뒤 알린다(통지 처리기가 목록을 바꿔도 번호가 어긋나지 않는다).
    source_.ReleaseRow(*row, item);
    ReturnRow(Move(row), kind, item.key);
}

void ListView::ReturnRow(SharedPtr<Element> row, uint32 kind, uint64 key) noexcept {
    // 풀 할당에 실패하면 행의 소유권을 여기서 놓는다(다음에 새로 만든다 — 원본에 버림을 알린다).
    bool kept = false;
    if (spareRecords_.TryPushBack({.key = key, .kind = kind})) {
        kept = static_cast<bool>(spare_.TryPushBack(row));
        if (!kept) {
            (void)spareRecords_.TryPopBack();
        }
    }

    if (!kept) {
        source_.DiscardRow(*row);
    }
}

usize ListView::FindSpare(uint32 kind) const noexcept {
    for (usize i = spare_.Size(); i > 0; --i) {
        if (spareRecords_[i - 1].kind == kind) {
            return i - 1;
        }
    }

    return spare_.Size();
}

Result<void> ListView::AttachRow(uint32 index, bool prepend) noexcept {
    auto attached = AttachRowAt(index, prepend ? 0 : items_.Size());
    if (attached && (prepend || items_.Size() == 1)) {
        first_ = index;
    }

    return attached;
}

Result<void> ListView::AttachRowAt(uint32 index, usize position) noexcept {
    auto item = ItemAt(index);
    const uint32 kind = source_.RowKind(item);
    SharedPtr<Element> row;
    if (const usize spare = FindSpare(kind); spare == spare_.Size()) {
        auto made = source_.CreateRowOfKind(kind, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ++stats_.rowsCreated;
        row = Move(made.Value());
        if (!row || row->Parent()) {
            Log::Error(LogList, "The row source made a row that is null or already has a parent");
            if (row) {
                source_.DiscardRow(*row);
            }

            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    } else {
        ++stats_.rowsReused;
        row = Move(spare_[spare]);
        const bool moved = spareRecords_[spare].key != item.key;
        (void)spare_.TryRemoveAt(spare);
        (void)spareRecords_.TryRemoveAt(spare);
        // 다른 항목이 된 행은 앞 자리에서 받은 올림을 잃는다. 같은 항목이면(모두 다시 묶기) 지켜
        // 깜박이지 않는다.
        if (Application* app = moved ? Application::Find(*this) : nullptr) {
            app->ReleaseHoverForSubtree(*row);
        }
    }

    // 아래 실패 경로는 행을 반납 보관으로 돌린다(원본의 행 기록이 낡은 Element를 가리키지 않게).
    auto bound = source_.BindRow(*row, item);
    if (!bound) {
        source_.ReleaseRow(*row, item);
        ReturnRow(Move(row), kind, item.key);
        return bound;
    }

    auto stored = items_.TryInsert(item, position);
    if (stored) {
        stored = rows_.TryInsert(RowRecord{.kind = kind}, position);
        if (!stored) {
            (void)items_.TryRemoveAt(position);
        }
    }

    if (!stored) {
        source_.ReleaseRow(*row, item);
        ReturnRow(Move(row), kind, item.key);
        return stored;
    }

    auto attached = TryInsertChild(position, row);
    if (!attached) {
        (void)items_.TryRemoveAt(position);
        (void)rows_.TryRemoveAt(position);
        source_.ReleaseRow(*row, item);
        ReturnRow(Move(row), kind, item.key);
        return attached;
    }

    NoteListRow(true);

    // 붙는 행이 고를 수 없는 항목인데 선택돼 있으면 선택 기록에서만 지운다(UE SObjectTableRow
    // 755행 — ensure 뒤 Private_SetItemSelection(false, false), 선택 바뀜 신호 없음).
    if (IsSelected(item.key) && !source_.IsRowSelectable(*row, item)) {
        Log::Warning(LogList, "A selected item became unselectable; it is deselected silently");
        for (usize i = 0; i < selected_.Size(); ++i) {
            if (selected_[i] == item.key) {
                (void)selected_.TryRemoveAt(i);
                break;
            }
        }
    }

    SyncRowSelection(position);
    source_.SetRowSelected(*row, item, rows_[position].selected);
    row->UpdateBoundAttributes();
    return Result<void>::Success();
}

Optional<uint32> ListView::FindKeyFrom(uint64 key, uint32 from, uint32 end) const noexcept {
    for (uint32 i = from; i < end; ++i) {
        if (ItemAt(i).key == key) {
            return i;
        }
    }

    return {};
}

Result<void> ListView::KeepRows(uint32 start, uint32 end) noexcept {
    // UE STableViewBase::ReGenerateItems처럼 보일 항목마다 붙은 행을 키로 찾는다(UE도 항목 → 행
    // map이라 순서와 무관하다). 남긴 행은 새 번호 순서로 자식 자리를 옮긴다(MoveChildWithin — 떼지
    // 않으므로 초점·포인터 캡처와 행 상태가 남는다).
    keptIndices_.Clear();
    keepIndexOfKey_.Clear();
    const usize capacity = math::Max(items_.Size(), static_cast<usize>(end - start));
    if (auto reserved = keptIndices_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    for (uint32 i = start; i < end; ++i) {
        if (auto inserted = keepIndexOfKey_.InsertOrAssign(ItemAt(i).key, i); !inserted) {
            // 행이 옛 번호의 항목을 보이고 있으니 다음 배치가 모두 다시 묶게 한다.
            refresh_ = true;
            InvalidateLayout();
            return Result<void>::Failure(inserted.Error());
        }
    }

    usize row = 0;
    while (row < items_.Size()) {
        const uint64 key = items_[row].key;
        const uint32* found = keepIndexOfKey_.Find(key);
        const Optional<uint32> index =
            found != nullptr ? Optional<uint32>(*found) : Optional<uint32>{};
        if (!index || source_.RowKind(ItemAt(*index)) != rows_[row].kind) {
            RecycleRow(row);
            continue;
        }

        // 한 키에는 행 하나만 남긴다(같은 키의 둘째 행은 반납 — 키가 유일하지 않은 원본도 행
        // 자리가 어긋나지 않는다). 자리는 위에서 잡아 두어 실패하지 않는다.
        (void)keepIndexOfKey_.Erase(key);
        (void)keptIndices_.TryPushBack(*index);
        ++row;
    }

    // position 앞은 맞춘 행이고 뒤는 아직 맞추지 않은 남긴 행이다. 번호 i의 남긴 행을 뒤에서 찾아
    // 옮기고(순서를 지킨 행은 바로 그 자리다) 바뀐 항목 값만 알린다. 없으면 새로 붙인다. 도중에
    // 실패하면 행 자리가 번호와 어긋나므로 다음 배치가 모두 다시 묶게 한다.
    first_ = start;
    usize position = 0;
    for (uint32 i = start; i < end; ++i) {
        Result<void> done = Result<void>::Success();
        usize found = position;
        while (found < keptIndices_.Size() && keptIndices_[found] != i) {
            ++found;
        }

        if (found < keptIndices_.Size()) {
            if (found != position) {
                MoveRow(found, position);
                ++stats_.rowsMoved;
            }

            const TableItem item = ItemAt(i);
            Element& child = *ChildAt(position);
            if (!(items_[position] == item)) {
                const TableItem previous = items_[position];
                items_[position] = item;
                done = source_.UpdateRow(child, previous, item);
                if (done) {
                    child.UpdateBoundAttributes();
                }
            }

            if (done) {
                SyncRowSelection(position);
                source_.SetRowSelected(child, item, rows_[position].selected);
                ++stats_.rowsKept;
            }
        } else {
            done = AttachRowAt(i, position);
            if (done) {
                // 남긴 행 수 + 새 행 수 ≤ 보일 범위라 위에서 잡은 자리 안이다.
                (void)keptIndices_.TryInsert(i, position);
            }
        }

        if (!done) {
            refresh_ = true;
            InvalidateLayout();
            return done;
        }

        ++position;
    }

    return Result<void>::Success();
}

void ListView::MoveRow(usize from, usize to) noexcept {
    MoveChildWithin(from, to);
    RotateRowRecord(items_, from, to);
    RotateRowRecord(rows_, from, to);
    RotateRowRecord(keptIndices_, from, to);
}

bool ListView::IsArranging() const noexcept {
    return arranging_;
}

void ListView::SetShowScrollbar(bool show) noexcept {
    if (showBar_ != show) {
        showBar_ = show;
        InvalidateLayout();
    }
}

bool ListView::IsScrollbarShown() const noexcept {
    return showBar_;
}

Result<void> ListView::SetScrollBarVisibility(ScrollBarVisibility visibility) noexcept {
    // 흐려짐 정책은 ScrollView 전용이다(38.1절 — 조용히 Auto로 바꾸지 않는다).
    if (visibility != ScrollBarVisibility::Auto && visibility != ScrollBarVisibility::Always) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (barVisibility_ != visibility) {
        barVisibility_ = visibility;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

ScrollBarVisibility ListView::GetScrollBarVisibility() const noexcept {
    return barVisibility_;
}

void ListView::SetScrollBarPlacement(ScrollBarPlacement placement) noexcept {
    if (barPlacement_ != placement) {
        barPlacement_ = placement;
        InvalidateLayout();
    }
}

ScrollBarPlacement ListView::GetScrollBarPlacement() const noexcept {
    return barPlacement_;
}

Result<void> ListView::SetScrollbarThickness(float value) noexcept {
    if (!math::IsFinite(value) || value < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!barThickness_ || *barThickness_ != value) {
        barThickness_ = value;
        // Reserve 칸이 바뀐다.
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Vec4 ListView::GetScrollbarPadding() const noexcept {
    return barPadding_;
}

void ListView::SetHeaderRow(const SharedPtr<HeaderRow>& header) noexcept {
    if (auto old = header_.Lock(); old && old.Get() != header.Get()) {
        if (auto reset = old->SetScrollBarReserve(0); !reset) {
            Log::Warning(LogList, "The old header row could not drop its scroll bar space: {Error}",
                         ErrorCodeName(reset.Error()));
        }
    }

    header_ = WeakPtr<HeaderRow>(header);
    headerReserve_ = 0;
    SyncHeaderReserve();
}

void ListView::SyncHeaderReserve() noexcept {
    auto header = header_.Lock();
    if (!header || headerReserve_ == reservedWidth_) {
        return;
    }

    headerReserve_ = reservedWidth_;
    if (auto reserved = header->SetScrollBarReserve(reservedWidth_); !reserved) {
        Log::Warning(LogList, "The header row could not follow the list scroll bar: {Error}",
                     ErrorCodeName(reserved.Error()));
    }
}

bool ListView::IsOverInnerBar(Vec2 position) const noexcept {
    return bar_ && bar_->GetVisibility() == Visibility::Visible &&
           bar_->GetGeometry().Contains(position);
}

void ListView::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (!rowStyleExplicit_) {
        const TableRowStyle* found = host.FindStyle<TableRowStyle>(TableViewRowStyleKey);
        const TableRowStyle& next = found ? *found : DefaultTableRowStyle();
        if (!(rowStyle_ == next)) {
            rowStyle_ = next;
            RowLookChanged();
        }
    }

    if (barPaddingExplicit_) {
        return;
    }

    const Vec4 padding = UniformMetricPadding(host.Metric(ScrollBarPaddingMetric));
    if (padding != barPadding_) {
        barPadding_ = padding;
        InvalidateLayout();
    }
}

Result<void> ListView::SetScrollbarPadding(Optional<Vec4> padding) noexcept {
    if (padding && !IsValidMetricPadding(*padding)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    barPaddingExplicit_ = static_cast<bool>(padding);
    const Vec4 value =
        padding ? *padding : UniformMetricPadding(FindMetric(ScrollBarPaddingMetric));
    if (barPadding_ != value) {
        barPadding_ = value;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

void ListView::SetExternalScrollBar(SharedPtr<ScrollBar> bar) noexcept {
    if (externalBar_.Get() == bar.Get()) {
        return;
    }

    if (externalBar_) {
        externalBar_->SetOnScrolled({});
    }

    externalBar_ = Move(bar);
    if (externalBar_) {
        externalBar_->SetOnScrolled(Delegate<void(float)>::CreateLambda(
            [this](float offset) noexcept { ScrollToFraction(offset); }));
    }

    InvalidateLayout();
}

ScrollBar* ListView::GetScrollBar() const noexcept {
    return externalBar_ ? externalBar_.Get() : bar_.Get();
}

bool ListView::IsScrollbarVisible() const noexcept {
    return barVisible_;
}

float ListView::RowAreaWidth() const noexcept {
    return math::Max(0.0f, GetGeometry().size.x - reservedWidth_);
}

uint32 ListView::ItemsPerLine() const noexcept {
    const uint32 columns = Columns(RowAreaWidth());
    return columns != 0 ? columns : 1;
}

void ListView::ScrollToFraction(float fraction) noexcept {
    // 막대 위치(전체 길이를 1로 둔 비율)를 목록 위치로 바꾼다.
    const double extent = maxOffset_ + GetGeometry().size.y;
    if (auto scrolled = SetScrollOffset(static_cast<double>(fraction) * extent); !scrolled) {
        Log::Warning(LogList, "The list could not scroll from its scroll bar: {Error}",
                     ErrorCodeName(scrolled.Error()));
    }
}

Result<void> ListView::EnsureScrollBar(float scale) noexcept {
    if (bar_) {
        return bar_->Prepass(scale);
    }

    auto bar = SharedPtr<ScrollBar>::TryMake(allocator_, allocator_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    // 늘 마지막 자식이다 — 행은 행 수 이하 자리에 끼워지므로 막대 앞에 들어간다.
    if (auto attached = TryInsertChild(ChildCount(), bar.Value()); !attached) {
        return attached;
    }

    bar_ = bar.Value();
    bar_->SetVisibility(Visibility::Hidden);
    bar_->SetOnScrolled(Delegate<void(float)>::CreateLambda(
        [this](float offset) noexcept { ScrollToFraction(offset); }));
    return bar_->Prepass(scale);
}

void ListView::SyncScrollBar(const Geometry& geometry) noexcept {
    const double viewport = geometry.size.y;
    const double extent = maxOffset_ + viewport;
    const float thumb = extent > 0 ? static_cast<float>(viewport / extent) : 1.0f;
    const float offset = extent > 0 ? static_cast<float>(offset_ / extent) : 0.0f;
    ScrollBar* bar = GetScrollBar();
    if (!bar) {
        return;
    }

    if (auto state = bar->SetState(offset, thumb); !state) {
        Log::Warning(LogList, "The list scroll bar could not update: {Error}",
                     ErrorCodeName(state.Error()));
    }
}

Result<void> ListView::Arrange(const Geometry& geometry) noexcept {
    // 행 묶기·배치가 부르는 콜백이 다시 채우기를 요청하면 이 배치가 끝난 뒤에 적용한다(26.10절).
    // InvalidateLayout이 다음 프레임 Prepass에서 이 뷰를 다시 배치하게 한다.
    arranging_ = true;
    const bool inner = showBar_ && !externalBar_;
    const float scale = MeasuredLayoutScale() > 0 ? MeasuredLayoutScale() : 1.0f;
    Result<void> arranged = inner ? EnsureScrollBar(scale) : Result<void>::Success();
    if (!inner) {
        if (bar_) {
            bar_->SetVisibility(Visibility::Hidden);
        }

        barVisible_ = false;
        reservedWidth_ = 0;
    }

    const float thickness =
        barThickness_ ? *barThickness_ : (bar_ ? bar_->GetStyle().thickness : 0.0f);
    if (arranged) {
        arranged = ArrangeRows(geometry);
    }

    // 넘침으로 막대를 보일지 정하고, Reserve 칸이 바뀌었으면 행을 한 번 더 놓는다(행 폭이 바뀌면
    // 잰 행 높이도 바뀔 수 있다 — 한 번이면 멈춘다).
    if (arranged && inner) {
        const bool visible = barVisibility_ == ScrollBarVisibility::Always || maxOffset_ > 0;
        const float reserve = visible && barPlacement_ == ScrollBarPlacement::Reserve
                                  ? thickness + barPadding_.x + barPadding_.z
                                  : 0.0f;
        if (reserve != reservedWidth_) {
            reservedWidth_ = reserve;
            arranged = ArrangeRows(geometry);
            // 다시 놓은 행으로 넘침이 또 바뀌면 다음 배치에서 다시 본다(한 배치 안에서 오가지
            // 않게).
            const bool next = barVisibility_ == ScrollBarVisibility::Always || maxOffset_ > 0;
            if (arranged && next != visible) {
                InvalidateLayout();
            }
        }

        barVisible_ = visible;
        bar_->SetVisibility(visible ? Visibility::Visible : Visibility::Hidden);
        if (arranged) {
            // 막대는 여백 안쪽 오른쪽 끝이다(ScrollView GetTrack과 같은 규칙).
            const float width = math::Max(
                0.0f, math::Min(thickness, geometry.size.x - barPadding_.x - barPadding_.z));
            const float height = math::Max(0.0f, geometry.size.y - barPadding_.y - barPadding_.w);
            arranged = bar_->ArrangeIfNeeded(geometry.MakeChild(
                {width, height},
                {1, 0, 0, 1, geometry.size.x - barPadding_.z - width, barPadding_.y}, {}, {}));
        }
    } else if (arranged && externalBar_ && showBar_) {
        barVisible_ = barVisibility_ == ScrollBarVisibility::Always || maxOffset_ > 0;
    }

    // 마무리(요청 항목 알림·초점)는 마지막 행 배치 뒤 한 번이다 — Reserve 칸이 바뀌어 다시 놓았으면
    // 그 배치 기준으로 요청 항목을 맞춘다.
    if (arranged) {
        SettleFollowing();
        arranged = FinishArrangement();
    }

    if (arranged) {
        SyncScrollBar(geometry);
        SyncHeaderReserve();
    }

    arranging_ = false;
    if (refreshDeferred_) {
        refreshDeferred_ = false;
        refreshItemsDeferred_ = false;
        Refresh();
    } else if (refreshItemsDeferred_) {
        refreshItemsDeferred_ = false;
        RefreshItems();
    }

    if (arranged && following_ != toldFollowing_) {
        toldFollowing_ = following_;
        followingChanged_.ExecuteIfBound(following_);
    }

    return arranged;
}

Result<void> ListView::ArrangeRows(const Geometry& geometry) noexcept {
    if (!geometry.size.IsFinite() || geometry.size.x < 0 || geometry.size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto ready = PrepareItems();
    if (!ready) {
        return ready;
    }

    ReanchorIndices();
    SetGeometry(geometry);
    // 행 영역 폭이다(막대 칸을 뺀다 — 38장).
    const float rowWidth = math::Max(0.0f, geometry.size.x - reservedWidth_);
    const uint32 columns = Columns(rowWidth);
    const uint32 count = ItemCount();

    const uint32 lines = count / columns + (count % columns != 0);
    const double height = rowHeight_;
    maxOffset_ = math::Max(0.0, lines * height - geometry.size.y);
    if ((refresh_ || refreshItems_) && !selected_.IsEmpty()) {
        HashSet<uint64> missing(allocator_);
        for (uint64 key : selected_) {
            auto added = missing.Add(key);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (uint32 i = 0; i < count && !missing.IsEmpty(); ++i) {
            missing.Erase(ItemAt(i).key);
        }

        if (!missing.IsEmpty()) {
            for (usize i = selected_.Size(); i > 0; --i) {
                if (missing.Contains(selected_[i - 1])) {
                    (void)selected_.TryRemoveAt(i - 1);
                }
            }

            // 사용자가 고른 것이 아니다(UE UpdateSelectionSet — ESelectInfo::Direct).
            SelectionChanged(SelectionCause::Direct);
        }
    }

    if (heightMode_ == ListRowHeightMode::Measured) {
        if (columns != 1) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ArrangeMeasured(geometry, count);
    }

    if (refreshItems_ && !refresh_) {
        KeepTopItemInPlace(columns);
    }

    if (requestedIndex_ && *requestedIndex_ < count && geometry.size.y > 0) {
        const double top = (*requestedIndex_ / columns) * height;
        AlignRequested(top, top + height, geometry.size.y);
    }

    offset_ = IsPinnedToEnd() ? maxOffset_ : math::Clamp(offset_, 0.0, maxOffset_);
    const auto startLine =
        static_cast<uint32>(math::Min(static_cast<double>(lines), offset_ / height));
    const auto endLine = static_cast<uint32>(
        math::Min(static_cast<double>(lines), math::Ceil((offset_ + geometry.size.y) / height)));
    const auto indexAt = [&](uint32 line) noexcept -> uint32 {
        return line == lines ? count : line * columns;
    };
    const uint32 start = indexAt(startLine);
    const uint32 end = rowWidth > 0 && geometry.size.y > 0 ? indexAt(endLine) : start;
    if (auto synced = SyncRows(start, end); !synced) {
        return synced;
    }

    arrangedColumns_ = columns;
    const float cellWidth = ColumnWidth(rowWidth, columns);
    for (usize i = 0; i < items_.Size(); ++i) {
        const auto index = first_ + static_cast<uint32>(i);
        const float x = static_cast<float>(index % columns) * cellWidth;
        const float y = static_cast<float>((index / columns) * height - offset_);
        auto* row = ChildAt(i);
        auto placed = row->Prepass(MeasuredLayoutScale() > 0 ? MeasuredLayoutScale() : 1.0f);
        if (placed) {
            placed = row->ArrangeIfNeeded(
                GetGeometry().MakeChild({cellWidth, rowHeight_}, {1, 0, 0, 1, x, y}, {}, {}));
        }

        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> ListView::SyncRows(uint32 start, uint32 end) noexcept {
    if (refreshItems_ && !refresh_) {
        refreshItems_ = false;
        if (auto kept = KeepRows(start, math::Min(end, ItemCount())); !kept) {
            return kept;
        }

        TrimSpareRows();
        return Result<void>::Success();
    }

    refreshItems_ = false;
    // 양 끝의 바깥 행만 빼므로 한 줄 스크롤할 때 가운데 행의 인스턴스와 입력 상태가 유지된다.
    while (!items_.IsEmpty() && (refresh_ || first_ + items_.Size() > end)) {
        RecycleRow(items_.Size() - 1);
    }
    while (!items_.IsEmpty() && first_ < start) {
        RecycleRow(0);
        ++first_;
    }

    refresh_ = false;
    if (items_.IsEmpty()) {
        first_ = start;
    }

    // 행 묶기 콜백이 모델을 바꿔 항목 수가 줄었을 수 있어 늘 지금 수로 막는다(26.10절 — 다시
    // 채우기는 배치 뒤로 미뤄진다).
    while (first_ > start && first_ <= ItemCount()) {
        auto added = AttachRow(first_ - 1, true);
        if (!added) {
            return added;
        }
    }
    while (first_ + items_.Size() < end && first_ + items_.Size() < ItemCount()) {
        auto added = AttachRow(first_ + static_cast<uint32>(items_.Size()), false);
        if (!added) {
            return added;
        }
    }

    TrimSpareRows();
    return Result<void>::Success();
}

void ListView::TrimSpareRows() noexcept {
    // 반납 행은 다음 배치를 위해 남기되 보이는 행 수만큼만 둔다(종류가 섞여도 스크롤마다 새로
    // 만들지 않게 — 오래된 것부터 놓는다).
    if (spare_.Size() > items_.Size()) {
        DiscardSpareRows(spare_.Size() - items_.Size());
    }
}

void ListView::DiscardSpareRows(usize count) noexcept {
    for (usize i = 0; i < count; ++i) {
        source_.DiscardRow(*spare_[i]);
    }

    (void)spare_.TryRemoveAt(0, count);
    (void)spareRecords_.TryRemoveAt(0, count);
}

bool ListView::IsKeySelectable(uint64 key) noexcept {
    auto index = FindIndex(key);
    return !index || source_.IsItemSelectable(ItemAt(index.Value()));
}

Optional<uint32> ListView::FindSelectableFrom(int64 index, int64 step) const noexcept {
    const int64 count = ItemCount();
    for (int64 i = index; i >= 0 && i < count; i += step) {
        if (source_.IsItemSelectable(ItemAt(static_cast<uint32>(i)))) {
            return static_cast<uint32>(i);
        }
    }

    return {};
}

Result<void> ListView::FinishArrangement() noexcept {
    // 행 바탕은 목록이 그리므로 행 자리가 바뀌면 다시 그린다.
    if (rowPainting_ == ListRowPainting::Styled) {
        InvalidatePaint();
    }

    if (requestedIndex_ && *requestedIndex_ >= first_ &&
        *requestedIndex_ - first_ < items_.Size()) {
        const uint64 key = items_[*requestedIndex_ - first_].key;
        auto target = ChildRefAt(*requestedIndex_ - first_);
        const auto user = focusUser_;
        requestedIndex_.Reset();
        requestedKey_.Reset();
        focusUser_.Reset();
        itemScrolled_.ExecuteIfBound(key);
        Application* app = user ? Application::Find(*this) : nullptr;
        if (user && !app) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (user) {
            auto current = app->GetFocus(*user);
            if (!current || !current->IsWithin(*target)) {
                // 목록 안 이동(방향키·NavigateToIndex)은 늘 Navigation이다(UE
                // STableViewBase::NavigateToWidget, STableViewBase.cpp 1277행).
                auto focused =
                    app->MoveFocusWithin(*user, target, true, false, FocusCause::Navigation);
                if (!focused) {
                    return Result<void>::Failure(focused.Error());
                }

                if (!focused.Value()) {
                    return app->SetFocus(*user, *this, FocusCause::Navigation);
                }
            }
        }
    }

    return Result<void>::Success();
}

void ListView::SetRevealInsets(float top, float bottom) noexcept {
    revealTop_ = math::IsFinite(top) ? math::Max(0.0f, top) : 0.0f;
    revealBottom_ = math::IsFinite(bottom) ? math::Max(0.0f, bottom) : 0.0f;
}

void ListView::AlignRequested(double top, double bottom, float viewHeight) noexcept {
    // 가려진 띠를 뺀 자리에 맞춘다. 띠가 목록보다 높으면 없는 것으로 본다.
    const float covered = revealTop_ + revealBottom_;
    const float skipped = covered < viewHeight ? revealTop_ : 0.0f;
    viewHeight -= covered < viewHeight ? covered : 0.0f;
    offset_ += skipped;
    AlignInView(top, bottom, viewHeight);
    offset_ -= skipped;
}

void ListView::AlignInView(double top, double bottom, float viewHeight) noexcept {
    const double height = bottom - top;
    const ScrollIntoViewAlignment alignment =
        requestedAlignment_ ? *requestedAlignment_ : scrollAlignment_;
    if (alignment == ScrollIntoViewAlignment::Center) {
        offset_ = top + (height - viewHeight) * 0.5;
    } else if (alignment == ScrollIntoViewAlignment::End) {
        offset_ = bottom - viewHeight;
    } else if (alignment == ScrollIntoViewAlignment::Start || top < offset_ ||
               height >= viewHeight) {
        offset_ = top;
    } else if (bottom > offset_ + viewHeight) {
        offset_ = bottom - viewHeight;
    }
}

float ListView::MeasuredHeight(uint64 key, float estimate) const noexcept {
    const float* height = measured_.Find(key);
    return height ? *height : estimate;
}

Result<void> ListView::RebuildTops(uint32 count) noexcept {
    ++stats_.topRebuilds;
    const usize size = static_cast<usize>(count) + 1;
    if (auto sized = heightTree_.TryResize(size); !sized) {
        return sized;
    }

    if (auto sized = countTree_.TryResize(size); !sized) {
        return sized;
    }

    // 칸마다 그 항목 값을 둔 뒤 부모 칸으로 더해 올린다(O(N) Fenwick 만들기).
    heightTree_[0] = 0;
    countTree_[0] = 0;
    for (uint32 i = 0; i < count; ++i) {
        const float* height = measured_.Find(ItemAt(i).key);
        heightTree_[i + 1] = height ? *height : 0.0;
        countTree_[i + 1] = height ? 1u : 0u;
    }

    for (usize i = 1; i < size; ++i) {
        const usize parent = i + (i & (~i + 1));
        if (parent < size) {
            heightTree_[parent] += heightTree_[i];
            countTree_[parent] += countTree_[i];
        }
    }

    treeCount_ = count;
    treeDirty_ = false;
    return Result<void>::Success();
}

void ListView::UpdateTop(uint32 index, double heightDelta, bool newlyMeasured) noexcept {
    for (usize i = static_cast<usize>(index) + 1; i <= treeCount_; i += i & (~i + 1)) {
        heightTree_[i] += heightDelta;
        countTree_[i] += newlyMeasured ? 1u : 0u;
    }
}

double ListView::TopOf(uint32 index, float estimate) const noexcept {
    double height = 0;
    uint32 measuredCount = 0;
    for (usize i = index; i > 0; i -= i & (~i + 1)) {
        height += heightTree_[i];
        measuredCount += countTree_[i];
    }

    return height + static_cast<double>(estimate) * static_cast<double>(index - measuredCount);
}

uint32 ListView::CountWithinTop(double limit, float estimate, bool strict) const noexcept {
    // 큰 칸부터 내려가며 더해도 한계를 넘지 않는 칸을 받는다(칸 높이 = 잰 합 + 추정 × 안 잰 수 —
    // 높이가 모두 0보다 커 합이 단조 증가한다).
    usize step = 1;
    while (step * 2 <= treeCount_) {
        step *= 2;
    }

    usize position = 0;
    double sum = 0;
    for (; step > 0; step /= 2) {
        const usize next = position + step;
        if (next > treeCount_) {
            continue;
        }

        const double candidate =
            sum + heightTree_[next] +
            static_cast<double>(estimate) * static_cast<double>(step - countTree_[next]);
        if (strict ? candidate < limit : candidate <= limit) {
            position = next;
            sum = candidate;
        }
    }

    return static_cast<uint32>(position);
}

Result<void> ListView::ArrangeMeasured(const Geometry& geometry, uint32 count) noexcept {
    const float viewHeight = geometry.size.y;
    const float rowWidth = math::Max(0.0f, geometry.size.x - reservedWidth_);
    const bool visible = rowWidth > 0 && viewHeight > 0;
    const float scale = MeasuredLayoutScale() > 0 ? MeasuredLayoutScale() : 1.0f;
    // 항목 목록이 바뀌었을 때만 트리를 다시 만든다(O(N)). 스크롤·새로 잰 높이는 트리를 고친다.
    if (treeDirty_ || treeCount_ != count) {
        if (auto built = RebuildTops(count); !built) {
            return built;
        }
    }

    // 잰 높이가 추정과 다르면 위치가 바뀌어 보이는 행이 달라진다 — 몇 번만 다시 맞춘다(행 높이가
    // 행 폭에만 달렸으므로 보통 한 번이면 멈춘다). 앞 기준 항목은 지난 번호의 키가 같으면 그대로
    // 쓰고, 아니면(항목 목록이 바뀜) 키로 찾는다.
    Optional<uint32> anchor;
    double anchorDelta = 0;
    if (anchorKey_ && !requestedIndex_) {
        anchor = anchorIndex_ < count && ItemAt(anchorIndex_).key == *anchorKey_
                     ? Optional<uint32>(anchorIndex_)
                     : LocateItem(*anchorKey_);
        anchorDelta = anchorDelta_;
    }

    // 추정과 잰 높이로 지금 자리와 끝을 다시 낸다.
    const double asked = offset_;
    const auto place = [&](float estimate) noexcept {
        if (requestedIndex_ && requestedKey_ && *requestedIndex_ < count && viewHeight > 0) {
            const double top = TopOf(*requestedIndex_, estimate);
            AlignRequested(top, top + MeasuredHeight(*requestedKey_, estimate), viewHeight);
        } else if (anchor && *anchor < count) {
            // 앞 행의 높이가 바뀌어도 보던 행이 화면에서 움직이지 않게 한다.
            offset_ = TopOf(*anchor, estimate) + anchorDelta;
        }

        maxOffset_ = math::Max(0.0, TopOf(count, estimate) - viewHeight);
        offset_ = IsPinnedToEnd() ? maxOffset_ : math::Clamp(offset_, 0.0, maxOffset_);
    };

    bool settled = false;
    for (uint32 pass = 0; !settled && pass < MeasuredArrangePasses; ++pass) {
        const float estimate = EstimatedRowHeight();
        place(estimate);
        uint32 start = 0;
        uint32 end = 0;
        if (count > 0) {
            const uint32 above = CountWithinTop(offset_, estimate, false);
            start = above < count ? above : count - 1;
            const uint32 before = CountWithinTop(offset_ + viewHeight, estimate, true);
            end = !visible ? start : (before < count ? before + 1 : count);
        }

        if (!anchor && count > 0) {
            anchor = start;
            anchorDelta = offset_ - TopOf(start, estimate);
        }

        if (auto synced = SyncRows(start, end); !synced) {
            return synced;
        }

        settled = true;
        for (usize i = 0; i < items_.Size(); ++i) {
            auto* row = ChildAt(i);
            if (auto measured = row->Prepass(scale); !measured) {
                return measured;
            }

            const float height = math::Max(rowHeight_, row->MeasureToPlace(rowWidth, true).y);
            const uint64 key = items_[i].key;
            const float* known = measured_.Find(key);
            if (known && *known == height) {
                continue;
            }

            // 보던 행의 줄 수가 폭 때문에 바뀌었으면 같은 글을 비율로 찾는다. 행이 낮아졌으면 그
            // 끝이다.
            if (known && anchor && *anchor == first_ + static_cast<uint32>(i)) {
                anchorDelta = rowWidth != measuredWidth_ && *known > 0
                                  ? anchorDelta * height / *known
                                  : math::Min(anchorDelta, static_cast<double>(height));
            }

            const double previous = known ? *known : 0.0;
            const bool newlyMeasured = known == nullptr;
            const usize capacity = measured_.Capacity();
            auto stored = measured_.InsertOrAssign(key, height);
            if (!stored) {
                return Result<void>::Failure(stored.Error());
            }

            if (measured_.Capacity() != capacity) {
                ++stats_.heightCacheGrowths;
            }

            measuredSum_ += height - previous;
            UpdateTop(first_ + static_cast<uint32>(i), height - previous, newlyMeasured);
            settled = false;
        }
    }

    measuredWidth_ = rowWidth;
    const float estimate = EstimatedRowHeight();
    if (!settled) {
        // 마지막으로 잰 높이까지 넣은 자리에 놓고, 모자란 행은 다음 배치가 채운다.
        place(estimate);
        InvalidateLayout();
    }

    // 손가락이 끄는 중이면 끌기의 기준도 함께 옮긴다.
    panOffset_ += panning_ ? offset_ - asked : 0.0;
    double y = first_ < count ? TopOf(first_, estimate) : 0.0;
    if (!items_.IsEmpty() && first_ < count) {
        anchorKey_ = items_[0].key;
        anchorIndex_ = first_;
        anchorDelta_ = offset_ - y;
    }

    for (usize i = 0; i < items_.Size(); ++i) {
        const float height = MeasuredHeight(items_[i].key, estimate);
        auto placed = ChildAt(i)->ArrangeIfNeeded(GetGeometry().MakeChild(
            {rowWidth, height}, {1, 0, 0, 1, 0, static_cast<float>(y - offset_)}, {}, {}));
        if (!placed) {
            return placed;
        }

        y += height;
    }

    return Result<void>::Success();
}

bool ListView::SupportsKeyboardFocus() const noexcept {
    return true;
}

void ListView::OnPointerReleaseInPath(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Up && event.button != input::MouseButton::Left) {
        return;
    }

    // 끌기 없이 놓았다: 미룬 선택 바꾸기를 한다(Cancel이면 버린다).
    if (dragPress_ && dragPress_->user == event.userId && dragPress_->pointer == event.pointerId) {
        const DragPress press = *dragPress_;
        dragPress_.Reset();
        if (press.deferred && event.type == PointerEventType::Up) {
            if (auto index = FindIndex(press.key)) {
                SelectFromPointer(index.Value(), press.key, event.userId);
            }
        }
    }

    for (usize i = 0; i < presses_.Size(); ++i) {
        auto press = presses_[i];
        if (press.user != event.userId || press.pointer != event.pointerId ||
            press.source != event.source) {
            continue;
        }

        (void)presses_.TryRemoveAt(i);
        if (event.type == PointerEventType::Up && GetGeometry().Contains(event.position)) {
            for (usize row = 0; row < items_.Size(); ++row) {
                if (items_[row].key == press.key &&
                    ChildAt(row)->GetGeometry().Contains(event.position)) {
                    if (event.source == PointerSource::Touch) {
                        if (const Optional<uint32> index = RowIndex(row)) {
                            SelectFromPointer(*index, press.key, event.userId);
                        }
                    }

                    itemClicked_.ExecuteIfBound(press.key);
                    break;
                }
            }
        }

        return;
    }
}

bool ListView::IsShiftDown(uint32 user) const noexcept {
    const Application* app = Application::Find(*this);
    return app && app->IsShiftDown(user);
}

bool ListView::IsControlDown(uint32 user) const noexcept {
    const Application* app = Application::Find(*this);
    return app && app->IsControlDown(user);
}

void ListView::SetClearsSelectionOnEmptyPress(bool clears) noexcept {
    clearsSelectionOnEmptyPress_ = clears;
}

bool ListView::ClearSelectionFromEmptyPress(const PointerEvent& event) noexcept {
    if (!clearsSelectionOnEmptyPress_ || selectionMode_ == ListSelectionMode::None ||
        event.type != PointerEventType::Down || event.source != PointerSource::Mouse ||
        event.button != input::MouseButton::Left || IsOverInnerBar(event.position) ||
        IsShiftDown(event.userId) || IsControlDown(event.userId)) {
        return false;
    }

    // 행 위의 누름은 행이 맡는다(고를 수 없는 행과 항목 목록에서 막 빠진 행도 비우지 않는다).
    for (usize row = 0; row < items_.Size(); ++row) {
        if (ChildAt(row)->GetGeometry().Contains(event.position)) {
            return false;
        }
    }

    rangeAnchor_.Reset();
    rangeAnchorKey_.Reset();
    if (!selected_.IsEmpty()) {
        selected_.Clear();
        SelectionChanged(SelectionCause::Pointer);
    }

    return true;
}

void ListView::OnItemDoubleClicked(const TableItem&) noexcept {
}

void ListView::OnSelectionUpdated() noexcept {
}

bool ListView::IsItemHighlighted(uint64) const noexcept {
    return false;
}

void ListView::SelectFromPointer(uint32 index, uint64 key, uint32 user) noexcept {
    ReanchorIndices();
    // 고를 수 없는 행의 클릭은 선택을 바꾸지 않는다(UE SObjectTableRow 328행).
    for (usize row = 0; row < items_.Size(); ++row) {
        if (items_[row].key == key && !source_.IsRowSelectable(*ChildAt(row), items_[row])) {
            return;
        }
    }

    if (selectionMode_ == ListSelectionMode::Multi && IsShiftDown(user) && rangeAnchor_) {
        (void)SelectRange(*rangeAnchor_, index, SelectionCause::Pointer);
    } else {
        SetRangeAnchor(index, key);
        if (selectionMode_ == ListSelectionMode::SingleToggle ||
            (selectionMode_ == ListSelectionMode::Multi && IsControlDown(user))) {
            (void)ChangeItemSelection(key, !IsSelected(key), SelectionCause::Pointer);
        } else {
            (void)ReplaceSelection(key, SelectionCause::Pointer);
        }
    }
}

KeyReply ListView::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    // Alt가 눌린 키는 목록이 처리하지 않는다(UE SListView::OnKeyDown_Internal 593행).
    if (event.type != input::InputEventType::KeyDown || ItemCount() == 0 || key.chord.alt) {
        return Element::OnKeyEvent(key);
    }

    // 방향키는 navigation으로 오고(OnNavigation), 여기서는 Home·End·PageUp·PageDown·Ctrl+A·Space만
    // 본다.
    if (event.key == input::Key::Home || event.key == input::Key::End ||
        event.key == input::Key::PageUp || event.key == input::Key::PageDown ||
        event.key == input::Key::A) {
        if (const auto moved = ApplyNavigationKey(key.user, event.key)) {
            return KeyReply::FromHandled(*moved);
        }
    }

    if (event.key == input::Key::Space && selectOnSpace_ &&
        ApplySpaceSelection(key.user, key.chord.control)) {
        return KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

NavigationBoundary ListView::OnNavigation(uint32 user, FocusDirection direction) noexcept {
    // 목록 안의 방향 이동은 목록이 처리한다(UE STableViewBase::OnNavigation). 다음·이전(Tab)은
    // 목록을 떠난다.
    input::Key mapped = input::Key::None;
    switch (direction) {
    case FocusDirection::Up:
        mapped = input::Key::Up;
        break;
    case FocusDirection::Down:
        mapped = input::Key::Down;
        break;
    case FocusDirection::Left:
        mapped = input::Key::Left;
        break;
    case FocusDirection::Right:
        mapped = input::Key::Right;
        break;
    default:
        break;
    }

    if (mapped != input::Key::None && ItemCount() != 0) {
        if (const auto moved = ApplyNavigationKey(user, mapped)) {
            return NavigationBoundary::Handled();
        }
    }

    return Element::OnNavigation(user, direction);
}

Optional<bool> ListView::ApplyNavigationKey(uint32 user, input::Key pressed) noexcept {
    ReanchorIndices();
    const uint32 columns = Columns(RowAreaWidth());
    const Optional<uint32> keyboard = KeyboardAnchor(user);
    const Optional<uint32> top = items_.IsEmpty() ? Optional<uint32>{} : RowIndex(0);
    int64 index = keyboard ? static_cast<int64>(*keyboard) : static_cast<int64>(top.ValueOr(0));
    const bool hasAnchor = keyboard.HasValue();
    const bool multi = selectionMode_ == ListSelectionMode::Multi;
    if (multi && pressed == input::Key::A && IsControlDown(user)) {
        return Optional<bool>(
            static_cast<bool>(SelectRange(0, ItemCount() - 1, SelectionCause::Key)));
    }

    const uint32 anchor = rangeAnchor_.ValueOr(static_cast<uint32>(index));
    const int64 count = static_cast<int64>(ItemCount());
    // 목표가 범위 밖이면 처리하지 않아 초점이 목록 밖으로 나간다(UE SListView·STileView
    // OnNavigation의 경계 탈출 — 끝에 붙잡지 않는다).
    switch (pressed) {
    case input::Key::Up:
        if (hasAnchor) {
            index -= columns;
            if (index < 0) {
                return {};
            }
        }
        break;
    case input::Key::Down:
        if (hasAnchor) {
            const int64 line = index / columns;
            index += columns;
            if (index >= count) {
                // 들쭉날쭉한 마지막 줄: 지금 줄이 마지막 줄이 아니면 마지막 항목으로 간다(UE).
                const int64 lines = (count + columns - 1) / columns;
                if (line + 1 >= lines) {
                    return {};
                }

                index = count - 1;
            }
        }
        break;
    case input::Key::Left:
    case input::Key::Right:
        if (columns == 1) {
            return {};
        }

        if (hasAnchor) {
            const bool right = pressed == input::Key::Right;
            const int64 column = index % columns;
            // 타일 좌우는 같은 줄 안에서만 움직인다(UE UTileView bWrapHorizontalNavigation 기본
            // 거짓). wrap이면 앞뒤 줄로 넘어간다.
            const bool edge = right ? column == static_cast<int64>(columns) - 1 : column == 0;
            if (edge && !wrapHorizontalNavigation_) {
                return {};
            }

            index += right ? 1 : -1;
            if (index < 0 || index >= count) {
                return {};
            }
        }
        break;
    case input::Key::Home:
        index = 0;
        break;
    case input::Key::End:
        index = ItemCount() - 1;
        break;
    case input::Key::PageUp:
    case input::Key::PageDown: {
        // 지금 보이는 줄 수만큼 옮기고 끝에서 멈춘다(UE SListView::OnKeyDown_Internal — 타일은 줄
        // 단위로 자른다).
        const int64 shown = static_cast<int64>(items_.Size());
        const int64 page = math::Max<int64>(shown - shown % columns, columns);
        index += pressed == input::Key::PageUp ? -page : page;
        break;
    }
    default:
        return {};
    }

    if (index < 0) {
        index = 0;
    } else if (index >= ItemCount()) {
        index = ItemCount() - 1;
    }

    // 고를 수 없는 항목은 목표에서 한 칸씩 건너뛴다 — 목표가 지금 자리 뒤면 앞으로, 앞이면
    // 뒤로(UE Private_FindNextSelectableOrNavigableWithIndexAndDirection — 타일도 한 칸씩).
    // 그 방향에 없으면 처리하지 않아 초점이 목록 밖으로 나간다(UE 경계 탈출).
    const int64 current = keyboard ? static_cast<int64>(*keyboard) : index;
    const bool forward =
        pressed == input::Key::End || (pressed == input::Key::PageDown && index == count - 1)
            ? false
        : pressed == input::Key::Home || (pressed == input::Key::PageUp && index == 0)
            ? true
            : index >= current;
    const Optional<uint32> selectable = FindSelectableFrom(index, forward ? 1 : -1);
    if (!selectable) {
        return {};
    }

    const uint32 target = *selectable;
    // 건너뛰기가 타일 좌우를 다른 줄로 데려가면 wrap이 아닐 때 처리하지 않는다(줄 안 규칙 유지).
    const bool horizontal = pressed == input::Key::Left || pressed == input::Key::Right;
    if (horizontal && columns > 1 && !wrapHorizontalNavigation_ &&
        static_cast<int64>(target) / columns != current / columns) {
        return {};
    }

    if (multi && selectOnNavigation_ && IsShiftDown(user)) {
        SetRangeAnchor(anchor, ItemAt(anchor).key);
        auto range = SelectRange(anchor, target, SelectionCause::Navigation);
        return Optional<bool>(range && RequestIndex(target, user, false));
    }

    SetRangeAnchor(target, ItemAt(target).key);
    return Optional<bool>(
        static_cast<bool>(RequestIndex(target, user, !multi || !IsControlDown(user))));
}

bool ListView::ApplySpaceSelection(uint32 user, bool control) noexcept {
    if (selectionMode_ == ListSelectionMode::None) {
        return false;
    }

    const Optional<uint32> selector = KeyboardAnchor(user);
    if (!selector || *selector >= ItemCount()) {
        return false;
    }

    // UE SListView::OnKeyDown_Internal 668–702행: Ctrl·SingleToggle은 뒤집고, 그 밖에는 고르지 않은
    // 항목만 고른다. 어느 쪽이든 범위 기준을 그 항목으로 두고 행이 없으면 보이게 한다.
    const uint64 key = ItemAt(*selector).key;
    const bool toggle = control || selectionMode_ == ListSelectionMode::SingleToggle;
    const bool handled = toggle || !IsSelected(key);
    SetRangeAnchor(*selector, key);
    if (handled) {
        const auto changed =
            ChangeItemSelection(key, toggle ? !IsSelected(key) : true, SelectionCause::Key);
        if (!changed) {
            Log::Warning(LogList, "The list could not change the selection from Space: {Error}",
                         ErrorCodeName(changed.Error()));
        }
    }

    if (!IsItemVisible(key)) {
        const auto scrolled = ScrollIndexIntoView(*selector);
        if (!scrolled) {
            Log::Warning(LogList, "The list could not scroll the Space item into view: {Error}",
                         ErrorCodeName(scrolled.Error()));
        }
    }

    return handled;
}

PointerReply ListView::OnTouchPan(const PointerEvent& move, Vec2 origin) noexcept {
    if (panning_ || !pointerScrolling_) {
        return {};
    }

    float start = 0, current = 0;
    if (!TryTouchPan(GetGeometry(), true, origin, move.position, offset_, maxOffset_, start,
                     current)) {
        return {};
    }

    panning_ = true;
    panUser_ = move.userId;
    panPointer_ = move.pointerId;
    panStart_ = start;
    panOffset_ = offset_;
    (void)MoveScrollOffset(math::Clamp(panOffset_ + start - current, 0., maxOffset_));
    return {.handled = true, .capture = true};
}

void ListView::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (source == PointerSource::Touch && panning_ && user == panUser_ && pointer == panPointer_) {
        panning_ = false;
    }

    if (grabbing_ && source == PointerSource::Mouse && user == grabUser_ &&
        pointer == grabPointer_) {
        ResetGrab();
        StopGlide();
        InvalidatePaint();
    }

    // 놓지 못한 누름은 버린다(미룬 선택·클릭 알림이 다음 누름에 섞이지 않게 — ST8a5c 리뷰 권장 1).
    if (dragPress_ && dragPress_->user == user && dragPress_->pointer == pointer) {
        dragPress_.Reset();
    }

    for (usize i = presses_.Size(); i > 0; --i) {
        if (presses_[i - 1].user == user && presses_[i - 1].pointer == pointer &&
            presses_[i - 1].source == source) {
            (void)presses_.TryRemoveAt(i - 1);
        }
    }
}

bool ListView::PressRow(const PointerEvent& event) noexcept {
    // 막대 위 누름은 행으로 가지 않는다(Overlay 배치·손잡이가 트랙 전체여서 막대가 받지 않을 때).
    if (IsOverInnerBar(event.position)) {
        return false;
    }

    for (usize i = 0; i < items_.Size(); ++i) {
        if (!ChildAt(i)->GetGeometry().Contains(event.position)) {
            continue;
        }

        // 항목 목록에서 빠진 행(배치 전 다시 채움)의 누름은 무시한다.
        const Optional<uint32> located = RowIndex(i);
        if (!located) {
            return false;
        }

        const uint32 index = *located;
        const uint64 key = items_[i].key;
        SetNavigationIndex(index, key);
        if (itemClicked_ || event.source == PointerSource::Touch) {
            for (usize j = 0; j < presses_.Size(); ++j) {
                if (presses_[j].user == event.userId && presses_[j].pointer == event.pointerId &&
                    presses_[j].source == event.source) {
                    (void)presses_.TryRemoveAt(j);
                    break;
                }
            }

            (void)presses_.TryPushBack({event.userId, event.pointerId, event.source, key});
        }

        // 끌 수 있는 목록의 마우스 누름은 감지를 기억한다. 여럿 고른 중 고른 항목을 수식 키 없이
        // 누르면 선택 바꾸기를 놓을 때로 미룬다(끌면 고른 것을 그대로 끈다 — UE STableRow).
        dragPress_.Reset();
        bool deferred = false;
        if (rowDrag_ && event.source == PointerSource::Mouse) {
            deferred = selectionMode_ == ListSelectionMode::Multi && selected_.Size() > 1 &&
                       IsSelected(key) && !IsShiftDown(event.userId) &&
                       !IsControlDown(event.userId);
            dragPress_ = DragPress{event.userId, event.pointerId, key, deferred};
        }

        // 터치는 놓을 때(팬이 아니었으면) 고른다.
        if (event.source != PointerSource::Touch && !deferred) {
            SelectFromPointer(index, key, event.userId);
        }

        // 두 번 누르기는 고른 뒤 알린다(UE OnMouseButtonDoubleClick).
        if (event.clickCount >= DoubleClickCount) {
            if (itemDoubleClicked_) {
                itemDoubleClicked_.Execute(key);
            } else if (!itemClicked_) {
                OnItemDoubleClicked(items_[i]);
            }
        }

        return true;
    }

    return false;
}

Result<void> ListView::FocusIndex(uint32 index, uint32 user) noexcept {
    return RequestIndex(index, user, false);
}

Optional<uint32> ListView::KeyboardAnchor(uint32 user) noexcept {
    ReanchorIndices();
    if (!requestedIndex_) {
        const Application* app = Application::Find(*this);
        if (auto focus = app ? app->GetFocus(user) : SharedPtr<Element>{}) {
            for (usize i = 0; i < items_.Size(); ++i) {
                if (focus->IsWithin(*ChildAt(i))) {
                    return RowIndex(i);
                }
            }
        }
    }

    if (navigationIndex_) {
        return navigationIndex_;
    }

    if (const Optional<uint64> key = SelectedKey()) {
        if (auto found = FindIndex(*key)) {
            return found.Value();
        }
    }

    return {};
}

PointerReply ListView::OnPointerEvent(const PointerEvent& event) noexcept {
    if (panning_ && event.source == PointerSource::Touch && event.userId == panUser_ &&
        event.pointerId == panPointer_) {
        if (event.type == PointerEventType::Move || event.type == PointerEventType::Up) {
            AffineTransform2D inverse;
            if (GetGeometry().render.TryInverse(inverse)) {
                const float current = inverse.Apply(event.position).y;
                (void)MoveScrollOffset(
                    math::Clamp(panOffset_ + panStart_ - current, 0., maxOffset_));
            }
        }

        if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
            panning_ = false;
            return {.handled = true, .releaseCapture = true};
        }

        return {.handled = true};
    }

    if (const PointerReply dragged = DragScroll(event); dragged.handled) {
        return dragged;
    }

    // 행 누름은 행 안 요소(펼침 화살표·보이기 눈 같은 단추·편집기)가 처리하지 않고 올라온 것만
    // 받는다 — 단추 누름은 선택을 바꾸지 않는다(UE STableRow::OnMouseButtonDown이 올라오는 단계에서
    // 고르는 것과 같다, Docs/Design/UiToolkit 26.10절).
    const bool pressedRow = event.type == PointerEventType::Down &&
                            event.button == input::MouseButton::Left && PressRow(event);
    // 끌 수 있는 행 누름은 감지를 원한다(문턱을 넘으면 OnDragDetected).
    if (pressedRow && dragPress_ && dragPress_->user == event.userId &&
        dragPress_->pointer == event.pointerId) {
        return {.handled = true, .capture = true, .detectDrag = true};
    }

    if (pressedRow && (itemClicked_ || event.source == PointerSource::Touch)) {
        for (const auto& press : presses_) {
            if (press.source == event.source && press.user == event.userId &&
                press.pointer == event.pointerId) {
                return {.handled = true,
                        .capture = true,
                        .allowTouchPan = event.source == PointerSource::Touch};
            }
        }
    }

    // 행을 고른 누름은 처리했다(UE STableRow::OnMouseButtonDown이 Handled를 돌려준다).
    if (pressedRow) {
        return {.handled = true};
    }

    if (ClearSelectionFromEmptyPress(event)) {
        return {.handled = true};
    }

    if (!pointerScrolling_ || event.type != PointerEventType::Wheel ||
        !math::IsFinite(event.wheel)) {
        return {};
    }

    // Ctrl+휠은 바깥(타일 크기·확대)의 것이다(UE STableViewBase::OnMouseWheel).
    if (const Application* app = Application::Find(*this);
        app != nullptr && app->IsControlDown(event.userId)) {
        return {};
    }

    const float step = wheelStep_.ValueOr(WheelScrollStep);
    const double next = math::Clamp(
        offset_ - static_cast<double>(event.wheel) * step * wheelMultiplier_, 0.0, maxOffset_);
    if (offset_ == next) {
        return {};
    }

    StopGlide();
    (void)MoveScrollOffset(next);
    return {.handled = true};
}

PointerReply ListView::OnDragDetected(const PointerEvent& event) noexcept {
    if (!rowDrag_ || !dragPress_ || dragPress_->user != event.userId ||
        dragPress_->pointer != event.pointerId) {
        return Element::OnDragDetected(event);
    }

    const uint64 key = dragPress_->key;
    PointerReply reply = rowDrag_.Execute(key, event);
    if (reply.beginDrag) {
        // 끌기가 시작됐다: 미룬 선택 바꾸기와 클릭 알림을 버린다(고른 것을 그대로 끈다).
        dragPress_.Reset();
        for (usize i = 0; i < presses_.Size(); ++i) {
            if (presses_[i].user == event.userId && presses_[i].pointer == event.pointerId &&
                presses_[i].source == event.source) {
                (void)presses_.TryRemoveAt(i);
                break;
            }
        }
    }

    return reply;
}

} // namespace rocks::ui
