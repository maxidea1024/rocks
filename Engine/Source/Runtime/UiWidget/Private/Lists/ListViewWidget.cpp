#include "../Core/MakeWidgetElement.h"
#include "ObjectListRowSource.h"
#include "WidgetEntryRowSource.h"
#include <UiWidget/Lists/ListViewWidget.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Lists/ListView.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTemplate.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogListViewWidget{"UiWidget.List"};

} // namespace

ListViewWidget::ListViewWidget(Allocator& allocator) noexcept
    : ListViewBaseWidget(allocator), items_(allocator), entryWidgetAsset_(allocator),
      entryViewModel_(allocator), entryWidgets_(allocator), entryGenerated_(allocator),
      entryReleased_(allocator), itemIndex_(allocator) {
}

Result<void> ListViewWidget::UseObjectItems(ObjectRegistry& objects, CreateEntry&& create,
                                            BindEntry&& bind) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // Element delegate와 엔트리 Widget은 함께 쓰지 않는다(53.7.1절 2항).
    if (!create || !bind || UsesEntryWidgets()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto source = SharedRef<ObjectListRowSource>::TryMake(objects.ObjectAllocator(), objects,
                                                          Handle(), Move(create), Move(bind));
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    auto set = SetSource(source.Value());
    if (set) {
        entrySource_.Reset();
    }

    return set;
}

Result<void> ListViewWidget::SetEntryWidgetClass(ClassRef<UserWidget> type) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (HasForeignSource() || (!type.IsNull() && (entryTemplate_ || !entryWidgetAsset_.IsNull()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    entryWidgetClass_ = type;
    entrySource_.Reset();
    return ResetSource();
}

ClassRef<UserWidget> ListViewWidget::EntryWidgetClass() const noexcept {
    return entryWidgetClass_;
}

Result<void> ListViewWidget::SetEntryTemplate(SharedPtr<const WidgetTemplate> entry) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (HasForeignSource() || (entry && !entryWidgetClass_.IsNull())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    entryTemplate_ = Move(entry);
    entrySource_.Reset();
    return ResetSource();
}

Result<void> ListViewWidget::SetEntryWidgetAsset(AssetId asset) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!asset.IsNull() && !entryWidgetClass_.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return entryWidgetAsset_.TryAssign(asset, {});
}

AssetId ListViewWidget::EntryWidgetAsset() const noexcept {
    return entryWidgetAsset_.asset;
}

const SoftObjectRef<WidgetAsset>& ListViewWidget::EntryWidgetAssetRef() const noexcept {
    return entryWidgetAsset_;
}

Result<void> ListViewWidget::SetEntryViewModel(StringView name) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return entryViewModel_.TryAssign(name);
}

StringView ListViewWidget::EntryViewModel() const noexcept {
    return entryViewModel_.View();
}

Event<WeakObjectRef<UserWidget>>& ListViewWidget::OnEntryWidgetGenerated() noexcept {
    return entryGenerated_;
}

Event<WeakObjectRef<UserWidget>>& ListViewWidget::OnEntryWidgetReleased() noexcept {
    return entryReleased_;
}

// 붙은 Element가 없으면(ReleaseElements 없이 사라진 경우 포함) 보이는 엔트리도 없다.
ObjectHandle ListViewWidget::EntryWidgetFromItem(ObjectHandle item) const noexcept {
    return entrySource_ && CachedElement() ? entrySource_->EntryOfItem(item) : ObjectHandle{};
}

ObjectHandle ListViewWidget::ItemFromEntryWidget(ObjectHandle entry) const noexcept {
    return entrySource_ && CachedElement() ? entrySource_->ItemOfEntry(entry) : ObjectHandle{};
}

Result<void> ListViewWidget::DisplayedEntryWidgets(Array<ObjectHandle>& out) const noexcept {
    auto live = CachedElement();
    if (!entrySource_ || !live) {
        return Result<void>::Success();
    }

    const auto& view = StaticElementCast<ListView>(*live);
    const usize start = out.Size();
    for (usize row = 0; row < view.RowCount(); ++row) {
        const ObjectHandle entry = entrySource_->EntryOfRow(*view.ChildAt(row));
        if (entry.IsNull()) {
            continue;
        }

        if (auto added = out.TryPushBack(entry); !added) {
            (void)out.TryRemoveAt(start, out.Size() - start);
            return added;
        }
    }

    return Result<void>::Success();
}

bool ListViewWidget::IsItemSelected(ObjectHandle item) const noexcept {
    const uint64 key = ObjectListRowKey(item);
    for (const uint64 selected : SelectedKeys()) {
        if (selected == key) {
            return true;
        }
    }

    return false;
}

void ListViewWidget::SetIsItemSelectable(Delegate<bool(ObjectHandle)>&& selectable) noexcept {
    isItemSelectable_ = Move(selectable);
}

Span<const uint64> ListViewWidget::ItemChildKeys(ObjectRegistry&, uint64) noexcept {
    return {};
}

void ListViewWidget::BeginItemChildren() noexcept {
}

void ListViewWidget::EndItemChildren(ObjectRegistry&, bool) noexcept {
}

bool ListViewWidget::HasForeignSource() const noexcept {
    // UseObjectItems나 바탕의 SetSource로 준 원본이다(엔트리 원본이 아닌 것).
    const TableRowSource* source = Source();
    return source != nullptr && source != entrySource_.Get();
}

bool ListViewWidget::UsesEntryWidgets() const noexcept {
    return !entryWidgetClass_.IsNull() || static_cast<bool>(entryTemplate_);
}

Result<SharedPtr<Element>> ListViewWidget::BuildElement(ObjectRegistry& objects) noexcept {
    // 앞 Element가 ReleaseElements 없이 사라졌으면 그 행의 엔트리가 원본에 남아 있다 — 반납
    // 통지와 함께 버리고 새 Element는 빈 원본으로 시작한다(생성·해제 사건 짝을 지킨다).
    if (entrySource_ && entrySource_->EntryCount() != 0) {
        entrySource_->DiscardAllRows();
    }

    // 엔트리 클래스·ViewModel 이름이 setter 없이(리플렉션 편집) 바뀌었으면 원본을 다시 만든다.
    if (entrySource_ && !entrySource_->Matches(entryWidgetClass_.Id(), entryTemplate_.Get(),
                                               entryViewModel_.View())) {
        entrySource_.Reset();
        if (auto reset = ResetSource(); !reset) {
            return Result<SharedPtr<Element>>::Failure(reset.Error());
        }
    }

    // 엔트리 클래스와 엔트리 에셋을 둘 다 두지 않는다(리플렉션 편집 — Compile은 RUI1020이다).
    if (!entryWidgetClass_.IsNull() && !entryWidgetAsset_.IsNull()) {
        Log::Error(LogListViewWidget,
                   "A list has both an entry widget class and an entry widget asset; pick one");
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    // 엔트리 에셋은 WidgetTemplateLibrary가 template으로 실어야 쓰인다(53.7.3절 2항 — 목록마다 한
    // 번 경고한다).
    if (!entryWidgetAsset_.IsNull() && !entryTemplate_ && !missingTemplateWarned_) {
        missingTemplateWarned_ = true;
        Log::Warning(LogListViewWidget,
                     "A list has an entry widget asset but no entry template; create the screen "
                     "through WidgetTemplateLibrary or call SetEntryTemplate");
    }

    // 엔트리 클래스와 다른 원본은 함께 쓰지 않는다(53.7.1절 2항 — 조용히 덮어쓰지 않는다).
    if (UsesEntryWidgets() && HasForeignSource()) {
        Log::Error(LogListViewWidget,
                   "A list has both an entry widget class and another row source; pick one");
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    // 저장된 엔트리 클래스(불러온 에셋)도 여기서 원본을 만든다.
    if (UsesEntryWidgets() && !entrySource_) {
        if (!entryTemplate_ && !entryWidgetClass_.IsNull()) {
            auto resolved = entryWidgetClass_.Resolve(objects.Types());
            if (!resolved) {
                return Result<SharedPtr<Element>>::Failure(resolved.Error());
            }
        }

        auto source = SharedRef<WidgetEntryRowSource>::TryMake(
            objects.ObjectAllocator(), objects, Handle(), entryWidgetClass_.Id(), entryTemplate_);
        if (!source) {
            return Result<SharedPtr<Element>>::Failure(source.Error());
        }

        if (auto named = source.Value()->AssignEntryViewModel(entryViewModel_.View()); !named) {
            Log::Error(LogListViewWidget,
                       "A list could not keep its entry ViewModel name ({Error})",
                       ErrorCodeName(named.Error()));
            return Result<SharedPtr<Element>>::Failure(named.Error());
        }

        if (auto set = SetSource(source.Value()); !set) {
            return Result<SharedPtr<Element>>::Failure(set.Error());
        }

        entrySource_ = source.Value().AsSharedPtr();
    }

    return ListViewBaseWidget::BuildElement(objects);
}

Span<const ObjectHandle> ListViewWidget::Items() const noexcept {
    return items_.View();
}

bool ListViewWidget::EnsureItemIndex() const noexcept {
    if (itemIndexValid_) {
        return true;
    }

    itemIndex_.Clear();
    const Span<const ObjectHandle> items = items_.View();
    for (uint32 i = 0; i < items.Size(); ++i) {
        // 불러온 배열의 중복은 앞 번호를 둔다(훑기와 같다).
        if (auto inserted = itemIndex_.Insert(items[i], i); !inserted) {
            Log::Warning(LogListViewWidget,
                         "A list could not index its {Count} items ({Error}); item lookups "
                         "scan the list",
                         items.Size(), ErrorCodeName(inserted.Error()));
            itemIndex_.Clear();
            return false;
        }
    }

    itemIndexValid_ = true;
    return true;
}

Optional<uint32> ListViewWidget::FindItem(ObjectHandle item) const noexcept {
    if (item.IsNull()) {
        return {};
    }

    const Span<const ObjectHandle> items = items_.View();
    if (EnsureItemIndex()) {
        const uint32* index = itemIndex_.Find(item);
        if (index != nullptr && *index < items.Size() && items[*index] == item) {
            return *index;
        }

        return {};
    }

    for (uint32 i = 0; i < items.Size(); ++i) {
        if (items[i] == item) {
            return i;
        }
    }

    return {};
}

Result<void> ListViewWidget::AddItem(ObjectRegistry& objects, ObjectHandle item) noexcept {
    return InsertItem(objects, items_.Size(), item);
}

Result<void> ListViewWidget::InsertItem(ObjectRegistry& objects, usize index,
                                        ObjectHandle item) noexcept {
    if (item.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindItem(item)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const bool appended = index == items_.Size();
    auto added = objects.InsertReferenceAt(objects.OwnerAccess(), Handle(), items_, index, item);
    if (!added) {
        return added;
    }

    // 끝에 더하면 색인에 하나만 더한다(AddItem을 거듭해도 항목 수에 비례하지 않는다).
    if (!appended || !itemIndexValid_ ||
        !itemIndex_.Insert(item, static_cast<uint32>(items_.Size() - 1))) {
        itemIndexValid_ = false;
    }

    RefreshItems();
    return added;
}

Result<void> ListViewWidget::RemoveItem(ObjectRegistry& objects, ObjectHandle item) noexcept {
    if (item.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto removed = objects.RemoveReference(objects.OwnerAccess(), Handle(), items_, item);
    if (removed) {
        itemIndexValid_ = false;
        RefreshItems();
    }

    return removed;
}

Result<void> ListViewWidget::ClearItems(ObjectRegistry& objects) noexcept {
    auto cleared = objects.ClearReferences(objects.OwnerAccess(), Handle(), items_);
    if (cleared) {
        itemIndex_.Clear();
        itemIndexValid_ = true;
        Refresh();
        ClearSelection();
    }

    return cleared;
}

Result<void> ListViewWidget::SetListItems(ObjectRegistry& objects,
                                          Span<const ObjectHandle> items) noexcept {
    if (items.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    // 빈 handle·중복은 새 색인을 만들며 거른다(실패하면 색인은 무효 — 다음 찾기가 옛 배열에서
    // 다시 만든다).
    itemIndexValid_ = false;
    itemIndex_.Clear();
    for (uint32 i = 0; i < items.Size(); ++i) {
        if (items[i].IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto inserted = itemIndex_.Insert(items[i], i);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto assigned = objects.AssignReferences(objects.OwnerAccess(), Handle(), items_, items);
    if (!assigned) {
        return assigned;
    }

    itemIndexValid_ = true;
    RefreshItems();
    return Result<void>::Success();
}

Result<void> ListViewWidget::SetSelectedItem(ObjectHandle item) noexcept {
    if (item.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 보이는 모델의 번호로 고른다 — 트리는 펼친 행 목록이라 뿌리 번호(FindItem)와 다르다. UE
    // SetSelectedItem처럼 선택 방식과 무관하게 그 항목 하나만 고르고 키보드 자리도 옮긴다.
    auto live = CachedElement();
    if (!live) {
        return Result<void>::Failure(FindItem(item) ? ErrorCode::NotReady : ErrorCode::NotFound);
    }

    auto& view = StaticElementCast<ListView>(*live);
    auto index = view.FindIndex(ObjectListRowKey(item));
    return index ? view.SelectIndex(index.Value()) : Result<void>::Failure(index.Error());
}

Result<void> ListViewWidget::SetItemSelection(ObjectHandle item, bool selected) noexcept {
    if (item.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ListViewBaseWidget::SetItemSelection(ObjectListRowKey(item), selected);
}

ObjectHandle ListViewWidget::SelectedItem() const noexcept {
    // 키가 곧 handle이다(슬롯·세대 — 53.7.2절 6항). UE GetSelectedItem처럼 빠진 항목도 다음
    // 배치가 선택을 지울 때까지 돌려준다.
    const Optional<uint64> key = SelectedKey();
    return key ? ObjectListRowItem(Handle().registry, *key) : ObjectHandle{};
}

Result<void> ListViewWidget::ScrollObjectIntoView(ObjectHandle item) noexcept {
    if (item.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 보이는 모델의 번호로 찾는다(트리 자식 포함 — 뿌리 번호와 다르다).
    if (!CachedElement()) {
        return Result<void>::Failure(FindItem(item) ? ErrorCode::NotReady : ErrorCode::NotFound);
    }

    return ScrollItemIntoView(ObjectListRowKey(item));
}

Result<SharedPtr<Element>>
ListViewWidget::CreateView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept {
    return MakeWidgetElement<ListView>(allocator, source);
}

Result<void> ListViewWidget::SetRowHeight(float height) noexcept {
    if (!math::IsFinite(height) || height <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    rowHeight_ = height;
    if (auto live = CachedElement()) {
        return StaticElementCast<ListView>(*live).SetRowHeight(height);
    }

    return Result<void>::Success();
}

Result<void> ListViewWidget::SetRowHeightMode(ListRowHeightMode mode) noexcept {
    if (mode != ListRowHeightMode::Fixed && mode != ListRowHeightMode::Measured) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (mode == ListRowHeightMode::Measured && !SupportsMeasuredRows()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    rowHeightMode_ = ToWidgetListRowHeightMode(mode);
    if (auto live = CachedElement()) {
        StaticElementCast<ListView>(*live).SetRowHeightMode(mode);
    }

    return Result<void>::Success();
}

bool ListViewWidget::SupportsMeasuredRows() const noexcept {
    return true;
}

ListRowHeightMode ListViewWidget::RowHeightMode() const noexcept {
    return ToElement(rowHeightMode_);
}

void ListViewWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    ListViewBaseWidget::ApplyProperties(element, report);
    // 리플렉션 편집·되돌리기가 항목 배열을 setter 없이 바꿨을 수 있다.
    itemIndexValid_ = false;
    auto& view = StaticElementCast<ListView>(element);
    // 직접 편집한 값(범위 밖, 여러 열 보기의 Measured)은 Fixed로 읽고 보고한다.
    const ListRowHeightMode mode = ToElement(rowHeightMode_);
    const bool supported = mode == ListRowHeightMode::Fixed ||
                           (mode == ListRowHeightMode::Measured && SupportsMeasuredRows());
    if (!supported) {
        report.Corrected("rowHeightMode");
    }

    view.SetRowHeightMode(supported ? mode : ListRowHeightMode::Fixed);
    report.Check("rowHeight", view.SetRowHeight(rowHeight_));
}

} // namespace rocks::ui
