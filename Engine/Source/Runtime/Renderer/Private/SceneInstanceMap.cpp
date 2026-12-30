#include <Renderer/SceneInstanceMap.h>

namespace rocks::render {

SceneInstanceMap::SceneInstanceMap(Allocator& allocator) noexcept
    : allocator_(&allocator), rows_(allocator), numbers_(allocator),
      ranges_(allocator, NumericLimits<uint32>::Max()) {
}

Result<void> SceneInstanceMap::Open(uint32 row, uint32 slots) noexcept {
    const uint32 held = SlotCount(row);
    if (slots <= held) {
        return Result<void>::Success();
    }

    if (row >= rows_.Size()) {
        if (auto grown = rows_.TryEnsureCapacity(usize{row} + 1); !grown) {
            return grown;
        }

        (void)rows_.TryResize(usize{row} + 1);
    }

    Row& entry = rows_[row];
    if (slots == 1) {
        entry = Row{None, 1};
        return Result<void>::Success();
    }

    auto first = ranges_.Allocate(slots);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    if (numbers_.Size() < ranges_.Size()) {
        if (auto grown = numbers_.TryEnsureCapacity(ranges_.Size()); !grown) {
            ranges_.Free(first.Value(), slots);
            return grown;
        }

        (void)numbers_.TryResize(ranges_.Size());
    }

    for (uint32 slot = 0; slot < slots; ++slot) {
        numbers_[usize{first.Value()} + slot] = Get(SceneInstance{row, slot});
    }

    if (held > 1) {
        ranges_.Free(entry.value, held);
    }

    entry = Row{first.Value(), slots};
    return Result<void>::Success();
}

void SceneInstanceMap::Close(uint32 row) noexcept {
    if (row >= rows_.Size()) {
        return;
    }

    if (rows_[row].count > 1) {
        ranges_.Free(rows_[row].value, rows_[row].count);
    }

    rows_[row] = Row{};
}

void SceneInstanceMap::Clear() noexcept {
    rows_.Clear();
    numbers_.Clear();
    ranges_ = ElementRangeAllocator(*allocator_, NumericLimits<uint32>::Max());
}

uint32 SceneInstanceMap::Get(const SceneInstance& instance) const noexcept {
    if (instance.slot >= SlotCount(instance.row)) {
        return None;
    }

    const Row& entry = rows_[instance.row];
    return entry.count == 1 ? entry.value : numbers_[usize{entry.value} + instance.slot];
}

void SceneInstanceMap::Set(const SceneInstance& instance, uint32 number) noexcept {
    if (instance.slot >= SlotCount(instance.row)) {
        return;
    }

    Row& entry = rows_[instance.row];
    (entry.count == 1 ? entry.value : numbers_[usize{entry.value} + instance.slot]) = number;
}

} // namespace rocks::render
