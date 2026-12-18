#include "../Core/MakeWidgetElement.h"
#include "ObjectListRowSource.h"
#include <UiWidget/Lists/ListViewWidget.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::ui {

ListViewWidget::ListViewWidget(Allocator& allocator) noexcept
    : ListViewBaseWidget(allocator), items_(allocator) {
}

Result<void> ListViewWidget::UseObjectItems(ObjectRegistry& objects, CreateEntry&& create,
                                            BindEntry&& bind) noexcept {
    if (CachedElement()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!create || !bind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto source = SharedRef<ObjectListRowSource>::TryMake(objects.ObjectAllocator(), objects,
                                                          Handle(), Move(create), Move(bind));
    return source ? SetSource(source.Value()) : Result<void>::Failure(source.Error());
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
