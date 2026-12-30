#include <Renderer/VoxelRelightQueue.h>

// voxel 시간 분할 재조명 대기 표다(Docs/Design/Renderer 36.6b절 BW5b).
namespace rocks::render {

VoxelRelightQueue::VoxelRelightQueue(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> VoxelRelightQueue::Reset(uint32 capacity) noexcept {
    if (auto sized = entries_.TryResize(capacity); !sized) {
        return sized;
    }

    Clear();
    return Result<void>::Success();
}

void VoxelRelightQueue::Clear() noexcept {
    for (VoxelPageUpdate& entry : entries_) {
        entry = VoxelPageUpdate{};
        entry.brick = VoxelNoBrick;
    }

    cursor_ = 0;
    pending_ = 0;
}

bool VoxelRelightQueue::Enqueue(const VoxelPageUpdate& entry) noexcept {
    if (entry.brick >= entries_.Size()) {
        return false;
    }

    VoxelPageUpdate& slot = entries_[entry.brick];
    pending_ += slot.brick == VoxelNoBrick ? 1u : 0u;
    slot = entry;
    return true;
}

void VoxelRelightQueue::Remove(uint32 brick) noexcept {
    if (brick >= entries_.Size() || entries_[brick].brick == VoxelNoBrick) {
        return;
    }

    entries_[brick].brick = VoxelNoBrick;
    --pending_;
    if (pending_ == 0) {
        cursor_ = 0;
    }
}

Result<uint32> VoxelRelightQueue::Take(uint32 budget, LiveFunction live, const void* user,
                                       Array<VoxelPageUpdate>& out) noexcept {
    uint32 taken = 0;
    const uint32 capacity = Capacity();
    for (uint32 visited = 0; visited < capacity && taken < budget && pending_ != 0; ++visited) {
        VoxelPageUpdate& slot = entries_[cursor_];
        if (slot.brick != VoxelNoBrick) {
            if (live(user, slot)) {
                if (auto pushed = out.TryPushBack(slot); !pushed) {
                    return Result<uint32>::Failure(pushed.Error());
                }

                ++taken;
            }

            slot.brick = VoxelNoBrick;
            --pending_;
        }

        cursor_ = cursor_ + 1 == capacity ? 0u : cursor_ + 1;
    }

    if (pending_ == 0) {
        cursor_ = 0;
    }

    return Result<uint32>::Success(taken);
}

} // namespace rocks::render
