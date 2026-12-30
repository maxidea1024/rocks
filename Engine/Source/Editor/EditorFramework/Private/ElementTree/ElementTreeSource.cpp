#include "ElementTreeSource.h"

#include "ElementTreeRow.h"
#include "ElementTreeView.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

namespace {

// 깊이 우선 순회에서 아직 행으로 만들지 않은 요소다.
struct PendingElement {
    SharedPtr<ui::Element> element;
    uint32 depth = 0;
    uint32 parent = ElementTreeNoParent;
};

ElementTreeEntry MakeEntry(const PendingElement& pending) noexcept {
    const ui::Element& element = *pending.element;
    const ui::Geometry& geometry = element.GetGeometry();
    return ElementTreeEntry{.element = WeakPtr<ui::Element>(pending.element),
                            .type = &element.GetType(),
                            .depth = pending.depth,
                            .parent = pending.parent,
                            .childCount = 0,
                            .visibility = element.GetVisibility(),
                            .desiredSize = element.GetDesiredSize(),
                            .position = Vec2{geometry.render.tx, geometry.render.ty},
                            .size = geometry.size};
}

} // namespace

ElementTreeSource::ElementTreeSource(Allocator& allocator, ElementTreeView& view) noexcept
    : view_(view), entries_(allocator), childStart_(allocator), children_(allocator) {
}

Result<void> ElementTreeSource::Capture(const SharedPtr<ui::Element>& root) noexcept {
    Clear();
    if (!root) {
        return Result<void>::Success();
    }

    Array<PendingElement> pending(entries_.GetAllocator());
    Result<void> captured = pending.TryPushBack(
        PendingElement{.element = root, .depth = 0, .parent = ElementTreeNoParent});
    while (captured && !pending.IsEmpty()) {
        if (entries_.Size() == ElementTreeMaxRows) {
            truncated_ = true;
            break;
        }

        auto popped = pending.TryPopBack();
        if (!popped) {
            captured = Result<void>::Failure(popped.Error());
            break;
        }

        PendingElement next = Move(popped.Value());
        const auto index = static_cast<uint32>(entries_.Size());
        captured = entries_.TryPushBack(MakeEntry(next));
        if (!captured) {
            break;
        }

        if (next.parent != ElementTreeNoParent) {
            ++entries_[next.parent].childCount;
        }

        // 뒤 자식부터 쌓아 앞 자식이 먼저 나온다(전위 순서가 자식 순서를 따른다).
        for (usize child = next.element->ChildCount(); captured && child-- > 0;) {
            SharedPtr<ui::Element> element = next.element->ChildRefAt(child);
            if (element) {
                captured = pending.TryPushBack(PendingElement{
                    .element = Move(element), .depth = next.depth + 1, .parent = index});
            }
        }
    }

    if (captured) {
        captured = BuildChildLists();
    }

    if (!captured) {
        Clear();
        return captured;
    }

    if (truncated_) {
        Log::Warning(LogEditorFramework,
                     "The element tree has more than {Max} elements; the rest are not listed",
                     ElementTreeMaxRows);
    }

    return Result<void>::Success();
}

Result<void> ElementTreeSource::BuildChildLists() noexcept {
    const usize count = entries_.Size();
    Result<void> sized = childStart_.TryResize(count);
    if (sized) {
        sized = children_.TryResize(count);
    }

    if (!sized) {
        return sized;
    }

    // 앞 행까지의 자식 수 합이 첫 자식 자리다. 전위 순서라 자식은 부모 안에서 차례대로 온다.
    uint32 start = 0;
    for (usize index = 0; index < count; ++index) {
        childStart_[index] = start;
        start += entries_[index].childCount;
    }

    Array<uint32> cursor(entries_.GetAllocator());
    if (auto copied = cursor.TryResize(count); !copied) {
        return copied;
    }

    for (usize index = 0; index < count; ++index) {
        cursor[index] = childStart_[index];
    }

    for (usize index = 1; index < count; ++index) {
        const uint32 parent = entries_[index].parent;
        children_[cursor[parent]++] = static_cast<uint32>(index);
    }

    return Result<void>::Success();
}

void ElementTreeSource::Clear() noexcept {
    entries_.Clear();
    childStart_.Clear();
    children_.Clear();
    truncated_ = false;
}

usize ElementTreeSource::IndexOf(uint64 key) const noexcept {
    return key != 0 && key <= entries_.Size() ? static_cast<usize>(key - 1) : ElementTreeNoEntry;
}

uint32 ElementTreeSource::RootCount() const noexcept {
    return entries_.IsEmpty() ? 0 : 1;
}

uint64 ElementTreeSource::RootKey(uint32) const noexcept {
    return KeyOf(0);
}

uint32 ElementTreeSource::ChildCount(uint64 parent) const noexcept {
    const usize index = IndexOf(parent);
    return index == ElementTreeNoEntry ? 0 : entries_[index].childCount;
}

uint64 ElementTreeSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const usize entry = IndexOf(parent);
    if (entry == ElementTreeNoEntry || index >= entries_[entry].childCount) {
        return 0;
    }

    return KeyOf(children_[childStart_[entry] + index]);
}

Result<SharedPtr<ui::Element>> ElementTreeSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<ElementTreeRow>::TryMake(allocator, allocator, view_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

Result<void> ElementTreeSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const usize index = IndexOf(item.key);
    if (index == ElementTreeNoEntry) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<ElementTreeRow>(row).Bind(item, entries_[index]);
}

void ElementTreeSource::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    ui::StaticElementCast<ElementTreeRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
