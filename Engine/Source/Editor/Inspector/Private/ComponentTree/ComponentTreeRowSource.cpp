#include "ComponentTreeRowSource.h"

#include "ComponentTreeRow.h"
#include "ComponentTreeView.h"

namespace rocks::editor {

ComponentTreeRowSource::ComponentTreeRowSource(ComponentTreeView& view) noexcept : view_(view) {
}

uint32 ComponentTreeRowSource::RootCount() const noexcept {
    return view_.Model().ItemCount() != 0 ? 1u : 0u;
}

uint64 ComponentTreeRowSource::RootKey(uint32 index) const noexcept {
    const ComponentTreeModel& model = view_.Model();
    return index == 0 && model.ItemCount() != 0 ? model.Item(ComponentTreeActorItem).key : 0;
}

uint32 ComponentTreeRowSource::ChildCount(uint64 parent) const noexcept {
    const ComponentTreeModel& model = view_.Model();
    const uint32 item = model.FindByKey(parent);
    return item != ComponentTreeNoItem ? static_cast<uint32>(model.Item(item).children.Size()) : 0;
}

uint64 ComponentTreeRowSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const ComponentTreeModel& model = view_.Model();
    const uint32 item = model.FindByKey(parent);
    if (item == ComponentTreeNoItem || index >= model.Item(item).children.Size()) {
        return 0;
    }

    return model.Item(model.Item(item).children[index]).key;
}

Result<SharedPtr<ui::Element>> ComponentTreeRowSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<ComponentTreeRow>::TryMake(allocator, allocator, view_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> ComponentTreeRowSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<ComponentTreeRow>(row).Bind(item);
}

void ComponentTreeRowSource::SetRowSelected(ui::Element& row, ui::TableItem,
                                            bool selected) noexcept {
    ui::StaticElementCast<ComponentTreeRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
