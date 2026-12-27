#include <AnimationGraph/AnimationNodeMemory.h>
#include <Platform/Memory.h>

namespace rocks {

AnimationNodeMemory::~AnimationNodeMemory() noexcept {
    (void)allocator_.Deallocate(data_);
}

Result<void> AnimationNodeMemory::Allocate(const AnimationNodeMemoryLayout& layout) noexcept {
    uint8* data = nullptr;
    if (layout.bytes != 0) {
        auto memory = allocator_.Allocate(layout.bytes, layout.alignment);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        data = static_cast<uint8*>(memory.Value());
    }

    (void)allocator_.Deallocate(data_);
    data_ = data;
    bytes_ = layout.bytes;
    Clear();
    return Result<void>::Success();
}

void AnimationNodeMemory::Clear() noexcept {
    if (bytes_ != 0) {
        platform::MemoryZero(data_, bytes_);
    }
}

} // namespace rocks
