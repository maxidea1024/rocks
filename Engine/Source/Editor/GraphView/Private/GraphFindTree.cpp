#include "GraphFindTree.h"

#include "GraphFindRow.h"

#include <Core/Algorithms.h>

namespace rocks::editor {

namespace {

// 키의 위쪽은 결과 번호, 아래쪽은 핀 번호다(노드·주석 줄은 0).
constexpr uint32 GraphFindKeyShift = 32;

constexpr uint64 GraphFindKey(uint32 item, uint32 pin) noexcept {
    return (static_cast<uint64>(item) << GraphFindKeyShift) | pin;
}

constexpr uint32 GraphFindKeyItem(uint64 key) noexcept {
    return static_cast<uint32>(key >> GraphFindKeyShift);
}

constexpr uint32 GraphFindKeyPin(uint64 key) noexcept {
    return static_cast<uint32>(key);
}

} // namespace

GraphFindTree::GraphFindTree(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : shaper_(Move(shaper)), items_(allocator), terms_(allocator) {
}

GraphFindTree::~GraphFindTree() noexcept = default;

GraphFindTree::Entry GraphFindTree::EntryOfKey(uint64 key) const noexcept {
    // 번호는 목록 순서대로 커진다(빼도 순서가 남는다).
    const uint32 number = GraphFindKeyItem(key);
    const usize at = algo::LowerBound(
        items_.View(), number,
        [](const GraphFindItem& item, uint32 wanted) noexcept { return item.number < wanted; });
    if (at >= items_.Size() || items_[at].number != number) {
        return {};
    }

    const GraphFindItem& item = items_[at];
    const uint32 pinNumber = GraphFindKeyPin(key);
    if (pinNumber == 0) {
        return {.item = &item};
    }

    for (const GraphFindPin& pin : item.pins) {
        if (pin.number == pinNumber) {
            return {.item = &item, .pin = &pin};
        }
    }

    return {};
}

uint32 GraphFindTree::RootCount() const noexcept {
    return static_cast<uint32>(items_.Size());
}

uint64 GraphFindTree::RootKey(uint32 index) const noexcept {
    return index < items_.Size() ? GraphFindKey(items_[index].number, 0) : 0;
}

uint32 GraphFindTree::ChildCount(uint64 parent) const noexcept {
    const Entry entry = EntryOfKey(parent);
    return entry.item != nullptr && entry.pin == nullptr
               ? static_cast<uint32>(entry.item->pins.Size())
               : 0;
}

uint64 GraphFindTree::ChildKey(uint64 parent, uint32 index) const noexcept {
    const Entry entry = EntryOfKey(parent);
    return entry.item != nullptr && index < entry.item->pins.Size()
               ? GraphFindKey(entry.item->number, entry.item->pins[index].number)
               : 0;
}

Result<SharedPtr<ui::Element>> GraphFindTree::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<GraphFindRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> GraphFindTree::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<GraphFindRow>(row).Bind(item);
}

} // namespace rocks::editor
