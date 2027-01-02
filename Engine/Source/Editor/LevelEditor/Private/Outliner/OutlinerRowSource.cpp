#include "OutlinerRowSource.h"

#include "OutlinerRow.h"
#include "OutlinerView.h"

namespace rocks::editor {

OutlinerRowSource::OutlinerRowSource(OutlinerView& view) noexcept : view_(view) {
}

uint32 OutlinerRowSource::RootCount() const noexcept {
    return view_.Model().HasWorldItem() ? 1u : 0u;
}

uint64 OutlinerRowSource::RootKey(uint32 index) const noexcept {
    return index == 0 && view_.Model().HasWorldItem() ? OutlinerWorldItemKey : 0;
}

Result<void> OutlinerRowSource::AppendSelectionAncestors(Array<uint64>& keys) const noexcept {
    const OutlinerModel& model = view_.Model();
    bool any = false;
    for (const ObjectHandle actor : view_.SyncedActors()) {
        const uint32 item = model.FindByActor(actor);
        if (item == OutlinerNoItem) {
            continue;
        }

        any = true;
        for (uint32 at = model.Item(item).parent; at != OutlinerNoItem;
             at = model.Item(at).parent) {
            if (auto added = keys.TryPushBack(model.Item(at).key); !added) {
                return added;
            }
        }
    }

    // World 줄은 모든 항목의 조상이다(41장 41.4절 1).
    return any ? keys.TryPushBack(OutlinerWorldItemKey) : Result<void>::Success();
}

uint32 OutlinerRowSource::ChildCount(uint64 parent) const noexcept {
    const OutlinerModel& model = view_.Model();
    if (parent == OutlinerWorldItemKey) {
        return model.HasWorldItem() ? model.RootCount() : 0;
    }

    const uint32 item = model.FindByKey(parent);
    return item != OutlinerNoItem ? model.ChildCount(item) : 0;
}

uint64 OutlinerRowSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const OutlinerModel& model = view_.Model();
    const uint32 child = parent == OutlinerWorldItemKey
                             ? model.RootAt(index)
                             : model.ChildAt(model.FindByKey(parent), index);
    return child != OutlinerNoItem ? model.Item(child).key : 0;
}

Result<SharedPtr<ui::Element>> OutlinerRowSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<OutlinerRow>::TryMake(allocator, allocator, view_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> OutlinerRowSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<OutlinerRow>(row).Bind(item);
}

void OutlinerRowSource::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    ui::StaticElementCast<OutlinerRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
