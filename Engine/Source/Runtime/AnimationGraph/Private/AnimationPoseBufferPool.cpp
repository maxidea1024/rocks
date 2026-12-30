#include <AnimationGraph/AnimationPoseBufferPool.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

Result<uint32> AnimationPoseBufferPool::Acquire(uint32 boneCount) noexcept {
    if (free_.IsEmpty()) {
        const usize count = buffers_.Size() + 1;
        Allocator& allocator = buffers_.GetAllocator();
        if (auto reserved = free_.TryReserve(count); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        if (auto reserved = readers_.TryReserve(count); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        auto made = UniquePtr<AnimationPoseBuffer>::TryMake(allocator, allocator);
        if (!made) {
            return Result<uint32>::Failure(made.Error());
        }

        if (auto ready = made.Value()->Initialize(boneCount); !ready) {
            return Result<uint32>::Failure(ready.Error());
        }

        if (auto added = buffers_.TryPushBack(Move(made.Value())); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        // 자리를 잡아 두어 실패하지 않는다.
        (void)readers_.TryPushBack(0u);
        (void)free_.TryPushBack(static_cast<uint32>(count - 1));
    }

    const uint32 index = free_.Last();
    (void)free_.TryPopBack();
    readers_[index] = 1;
    Buffer(index).Channels().Clear();
    ROCKS_ASSERT(Buffer(index).Local().Size() == boneCount);
    return Result<uint32>::Success(index);
}

void AnimationPoseBufferPool::AddReaders(uint32 index, uint32 count) noexcept {
    ROCKS_ASSERT(readers_[index] > 0);
    readers_[index] += count;
}

void AnimationPoseBufferPool::Release(uint32 index) noexcept {
    ROCKS_ASSERT(readers_[index] > 0);
    --readers_[index];
    if (readers_[index] == 0) {
        (void)free_.TryPushBack(index);
    }
}

void AnimationPoseBufferPool::ReleaseAll() noexcept {
    for (uint32 index = 0; index < readers_.Size(); ++index) {
        if (readers_[index] != 0) {
            readers_[index] = 0;
            (void)free_.TryPushBack(index);
        }
    }
}

} // namespace rocks
