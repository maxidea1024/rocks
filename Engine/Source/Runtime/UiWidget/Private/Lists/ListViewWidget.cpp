#include "../Core/MakeWidgetElement.h"
#include "ObjectListRowSource.h"
#include "WidgetEntryRowSource.h"
#include <UiWidget/Lists/ListViewWidget.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Lists/ListView.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTemplate.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogListViewWidget{"UiWidget.List"};

} // namespace

ListViewWidget::ListViewWidget(Allocator& allocator) noexcept
    : ListViewBaseWidget(allocator), items_(allocator), entryWidgets_(allocator),
      entryGenerated_(allocator), entryReleased_(allocator) {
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

    if (HasForeignSource() || (!type.IsNull() && entryTemplate_)) {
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

    // 엔트리 클래스가 setter 없이(리플렉션 편집) 바뀌었으면 원본을 다시 만든다.
    if (entrySource_ && !entrySource_->Matches(entryWidgetClass_.Id(), entryTemplate_.Get())) {
        entrySource_.Reset();
        if (auto reset = ResetSource(); !reset) {
            return Result<SharedPtr<Element>>::Failure(reset.Error());
        }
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

Optional<uint32> ListViewWidget::FindItem(ObjectHandle item) const noexcept {
    for (uint32 i = 0; i < items_.Size(); ++i) {
        if (items_.View()[i] == item) {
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

    auto added = objects.InsertReferenceAt(objects.OwnerAccess(), Handle(), items_, index, item);
    if (added) {
        Refresh();
    }

    return added;
}

Result<void> ListViewWidget::RemoveItem(ObjectRegistry& objects, ObjectHandle item) noexcept {
    auto removed = objects.RemoveReference(objects.OwnerAccess(), Handle(), items_, item);
    if (removed) {
        Refresh();
    }

    return removed;
}

Result<void> ListViewWidget::ClearItems(ObjectRegistry& objects) noexcept {
    auto cleared = objects.ClearReferences(objects.OwnerAccess(), Handle(), items_);
    if (cleared) {
        Refresh();
        ClearSelection();
    }

    return cleared;
}

Result<void> ListViewWidget::SetSelectedItem(ObjectHandle item) noexcept {
    auto i = FindItem(item);
    return i ? SelectIndex(*i) : Result<void>::Failure(ErrorCode::NotFound);
}

ObjectHandle ListViewWidget::SelectedItem() const noexcept {
    const Optional<uint64> key = SelectedKey();
    if (!key) {
        return {};
    }

    for (const ObjectHandle item : Items()) {
        if (ObjectListRowKey(item) == *key) {
            return item;
        }
    }

    return {};
}

Result<void> ListViewWidget::ScrollObjectIntoView(ObjectHandle item) noexcept {
    auto i = FindItem(item);
    return i ? ScrollIndexIntoView(*i) : Result<void>::Failure(ErrorCode::NotFound);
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
