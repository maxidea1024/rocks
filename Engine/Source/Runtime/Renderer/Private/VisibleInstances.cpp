#include <Renderer/VisibleInstances.h>

#include <Renderer/RenderScene.h>

namespace rocks::render {

Result<void> VisibleInstances::SetOnly(uint32 row, uint32 slot) noexcept {
    Clear();
    // 후보 번호는 chunk의 점유한 자리로 센다. chunk 하나의 최대로 둔다.
    if (auto pushed = groups.TryPushBack(VisibleInstanceGroup{row, 0, 1, InstanceChunkSlots});
        !pushed) {
        return pushed;
    }

    if (auto pushed = chunks.TryPushBack(VisibleInstanceChunk{
            slot / InstanceChunkSlots, 0, uint64{1} << (slot % InstanceChunkSlots)});
        !pushed) {
        Clear();
        return pushed;
    }

    return Result<void>::Success();
}

const VisibleInstanceGroup* VisibleInstances::Find(uint32 row) const noexcept {
    usize low = 0;
    usize high = groups.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (groups[middle].row < row) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < groups.Size() && groups[low].row == row ? &groups[low] : nullptr;
}

uint32 CandidatesOfRow(const RenderScene& scene, const VisibleInstances* instances,
                       uint32 row) noexcept {
    const RenderInstanceGroup* group = scene.InstanceGroup(row);
    if (group == nullptr) {
        return 1;
    }

    const VisibleInstanceGroup* entry = instances != nullptr ? instances->Find(row) : nullptr;
    return entry != nullptr ? entry->instanceCount : group->LiveCount();
}

uint32 CountCandidates(const RenderScene& scene, const DrawRows& rows) noexcept {
    uint32 count = 0;
    for (const uint32 row : rows.rows) {
        count += CandidatesOfRow(scene, rows.instances, row);
    }

    return count;
}

} // namespace rocks::render
