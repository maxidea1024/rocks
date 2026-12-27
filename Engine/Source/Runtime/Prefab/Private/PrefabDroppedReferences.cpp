#include <Prefab/PrefabDroppedReferences.h>

namespace rocks {

namespace prefab_dropped_references {

bool SamePath(Span<const PathStep> left, Span<const PathStep> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize step = 0; step < left.Size(); ++step) {
        if (left[step].fieldId != right[step].fieldId ||
            left[step].selector != right[step].selector || left[step].index != right[step].index) {
            return false;
        }
    }

    return true;
}

} // namespace prefab_dropped_references

Result<void> PrefabDroppedReferences::Add(Row row, Span<const PathStep> path) noexcept {
    if (auto reserved = rows_.TryEnsureCapacity(rows_.Size() + 1); !reserved) {
        return reserved;
    }

    row.firstStep = static_cast<uint32>(steps_.Size());
    row.stepCount = static_cast<uint32>(path.Size());
    if (auto copied = steps_.TryAppend(path); !copied) {
        return copied;
    }

    return rows_.TryPushBack(row);
}

bool PrefabDroppedReferences::Contains(uint32 node, Span<const PathStep> path) const noexcept {
    // node의 첫 줄을 찾는다.
    usize first = 0;
    usize count = rows_.Size();
    while (count > 0) {
        const usize half = count / 2;
        if (rows_[first + half].node < node) {
            first += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }

    for (; first < rows_.Size() && rows_[first].node == node; ++first) {
        if (prefab_dropped_references::SamePath(PathOf(rows_[first]), path)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
