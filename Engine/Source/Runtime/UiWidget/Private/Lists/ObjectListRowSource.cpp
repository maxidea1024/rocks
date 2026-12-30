#include "ObjectListRowSource.h"
#include <Core/Diagnostics/Log.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogObjectListRows{"UiWidget.List"};

} // namespace

ObjectListRowSource::ObjectListRowSource(ObjectRegistry& objects, ObjectHandle owner,
                                         ListViewWidget::CreateEntry&& create,
                                         ListViewWidget::BindEntry&& bind) noexcept
    : objects_(objects), owner_(owner), create_(Move(create)), bind_(Move(bind)) {
}

uint32 ObjectListRowSource::RootCount() const noexcept {
    auto owner = objects_.Resolve<ListViewWidget>(objects_.OwnerAccess(), owner_);
    return owner ? static_cast<uint32>(owner.Value().Get().Value()->Items().Size()) : 0;
}

uint64 ObjectListRowSource::RootKey(uint32 index) const noexcept {
    auto owner = objects_.Resolve<ListViewWidget>(objects_.OwnerAccess(), owner_);
    if (!owner) {
        return 0;
    }

    const auto items = owner.Value().Get().Value()->Items();
    if (index >= items.Size()) {
        return 0;
    }

    return ObjectListRowKey(items[index]);
}

Result<SharedPtr<Element>> ObjectListRowSource::CreateRow(Allocator& allocator) noexcept {
    return create_.Execute(allocator);
}

Result<void> ObjectListRowSource::BindRow(Element& row, TableItem item) noexcept {
    return bind_.Execute(row, ItemOf(item));
}

bool ObjectListRowSource::IsItemSelectable(TableItem item) const noexcept {
    auto owner = objects_.Resolve<ListViewWidget>(objects_.OwnerAccess(), owner_);
    if (!owner) {
        Log::Warning(LogObjectListRows,
                     "A list row source could not reach its list ({Error}); items stay selectable",
                     ErrorCodeName(owner.Error()));
        return true;
    }

    const auto& selectable = owner.Value().Get().Value()->isItemSelectable_;
    return !selectable || selectable.Execute(ItemOf(item));
}

void ObjectListRowSource::BeginHierarchy() noexcept {
    auto owner = objects_.ResolveForWrite<ListViewWidget>(objects_.OwnerAccess(), owner_);
    if (!owner) {
        Log::Warning(LogObjectListRows, "A tree row source could not reach its list ({Error})",
                     ErrorCodeName(owner.Error()));
        return;
    }

    owner.Value().Get().Value()->BeginItemChildren();
}

void ObjectListRowSource::EndHierarchy(bool succeeded) noexcept {
    auto owner = objects_.ResolveForWrite<ListViewWidget>(objects_.OwnerAccess(), owner_);
    if (!owner) {
        Log::Warning(LogObjectListRows, "A tree row source could not reach its list ({Error})",
                     ErrorCodeName(owner.Error()));
        return;
    }

    owner.Value().Get().Value()->EndItemChildren(objects_, succeeded);
}

uint32 ObjectListRowSource::ChildCount(uint64 parent) const noexcept {
    auto owner = objects_.ResolveForWrite<ListViewWidget>(objects_.OwnerAccess(), owner_);
    if (!owner) {
        Log::Warning(LogObjectListRows, "A tree row source could not reach its list ({Error})",
                     ErrorCodeName(owner.Error()));
        return 0;
    }

    return static_cast<uint32>(owner.Value().Get().Value()->ItemChildKeys(objects_, parent).Size());
}

uint64 ObjectListRowSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    auto owner = objects_.ResolveForWrite<ListViewWidget>(objects_.OwnerAccess(), owner_);
    if (!owner) {
        Log::Warning(LogObjectListRows, "A tree row source could not reach its list ({Error})",
                     ErrorCodeName(owner.Error()));
        return 0;
    }

    const Span<const uint64> keys = owner.Value().Get().Value()->ItemChildKeys(objects_, parent);
    return index < keys.Size() ? keys[index] : 0;
}

ObjectHandle ObjectListRowSource::ItemOf(TableItem item) const noexcept {
    return ObjectListRowItem(owner_.registry, item.key);
}

} // namespace rocks::ui
