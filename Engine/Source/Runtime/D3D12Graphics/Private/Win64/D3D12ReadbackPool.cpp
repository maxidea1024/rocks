#include "D3D12ReadbackPool.h"

#include <Core/Move.h>

namespace rocks::graphics::d3d12 {

uint64 ReadbackBufferPool::SizeFor(uint64 bytes) noexcept {
    if (bytes > MaxBytes) {
        return bytes;
    }

    uint64 size = MinBytes;
    while (size < bytes) {
        size *= 2;
    }

    return size;
}

ComRef<ID3D12Resource> ReadbackBufferPool::Take(uint64 size, uint64 completed) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        if (entry.size != size || entry.fence > completed) {
            continue;
        }

        ComRef<ID3D12Resource> resource = Move(entry.resource);
        auto removed = entries_.TryRemoveAtSwap(index);
        (void)removed;
        return resource;
    }

    return {};
}

bool ReadbackBufferPool::Give(ComRef<ID3D12Resource>& resource, uint64 size,
                              uint64 fence) noexcept {
    // SizeFor가 주지 않는 크기는 Take가 찾지 못한다. 받으면 장치가 사라질 때까지 남는다.
    if (size > MaxBytes || SizeFor(size) != size) {
        return false;
    }

    uint64 held = size;
    for (const Entry& entry : entries_) {
        held += entry.size == size ? size : 0u;
    }

    if (held > BytesPerSize || !entries_.TryEnsureCapacity(entries_.Size() + 1)) {
        return false;
    }

    Entry entry;
    entry.resource = Move(resource);
    entry.size = size;
    entry.fence = fence;
    auto pushed = entries_.TryPushBack(Move(entry));
    (void)pushed;
    return true;
}

void ReadbackBufferPool::Clear() noexcept {
    entries_.Clear();
}

} // namespace rocks::graphics::d3d12
