#include <HlodBuild/HlodJobChoice.h>

#include <Core/Guid.h>

namespace rocks {

Result<void> HlodJobChoice::TryAddCell(StringView cell) noexcept {
    usize at = 0;
    while (at < cells.Size() && StringView::CompareBytes(cells[at].View(), cell) < 0) {
        ++at;
    }

    if (at < cells.Size() && cells[at].View() == cell) {
        return Result<void>::Success();
    }

    String copy(cells.GetAllocator());
    if (auto copied = copy.TryAssign(cell); !copied) {
        return copied;
    }

    return cells.TryInsert(Move(copy), at);
}

Result<void> HlodJobChoice::TryAddLayer(const AssetId& layer) noexcept {
    usize at = 0;
    while (at < layers.Size() && GuidLess(layers[at].value, layer.value)) {
        ++at;
    }

    if (at < layers.Size() && layers[at] == layer) {
        return Result<void>::Success();
    }

    return layers.TryInsert(layer, at);
}

bool HlodJobChoice::Includes(uint8 stage, StringView cell, const AssetId& layer) const noexcept {
    if (!layers.IsEmpty() && !layers.Contains(layer)) {
        return false;
    }

    bool isIncluded = cells.IsEmpty();
    for (usize index = 0; stage == 0 && !isIncluded && index < cells.Size(); ++index) {
        isIncluded = cells[index].View() == cell;
    }

    return isIncluded;
}

Result<void> HlodJobChoice::TryCopyFrom(const HlodJobChoice& other) noexcept {
    HlodJobChoice copy(cells.GetAllocator());
    for (const String& cell : other.cells) {
        if (auto added = copy.TryAddCell(cell.View()); !added) {
            return added;
        }
    }

    if (auto added = copy.layers.TryAppend(other.layers.View()); !added) {
        return added;
    }

    cells = Move(copy.cells);
    layers = Move(copy.layers);
    force = other.force;
    return Result<void>::Success();
}

bool operator==(const HlodJobChoice& left, const HlodJobChoice& right) noexcept {
    if (left.force != right.force || left.cells.Size() != right.cells.Size() ||
        left.layers.Size() != right.layers.Size()) {
        return false;
    }

    for (usize index = 0; index < left.cells.Size(); ++index) {
        if (left.cells[index].View() != right.cells[index].View()) {
            return false;
        }
    }

    for (usize index = 0; index < left.layers.Size(); ++index) {
        if (!(left.layers[index] == right.layers[index])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
