#include "D3D12OnlineHeapPool.h"

#include <Core/Move.h>

#include "D3D12DeviceImpl.h"

namespace rocks::graphics::d3d12 {

OnlineHeapPool::Entry* OnlineHeapPool::Next(ID3D12Device* device, bool compute, uint64 completed,
                                            HRESULT& failure) noexcept {
    for (Entry& entry : entries_) {
        if (!entry.open && entry.compute == compute && entry.fence <= completed) {
            return &entry;
        }
    }

    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.NumDescriptors = OnlineDescriptorsPerQueue;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Entry entry;
    entry.compute = compute;
    failure = device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(entry.heap.Out()));
    if (FAILED(failure)) {
        return nullptr;
    }

    if (!entries_.TryPushBack(Move(entry))) {
        failure = E_OUTOFMEMORY;
        return nullptr;
    }

    ++created_;
    const uint32 held = static_cast<uint32>(entries_.Size());
    mostHeld_ = held > mostHeld_ ? held : mostHeld_;
    return &entries_[entries_.Size() - 1];
}

OnlineHeapPool::Slots OnlineHeapPool::Take(ID3D12Device* device, bool compute, uint64 completed,
                                           uint32 count) noexcept {
    Slots slots;
    Entry* taken = nullptr;
    for (Entry& entry : entries_) {
        if (entry.filling && entry.compute == compute) {
            taken = &entry;
            break;
        }
    }

    if (taken != nullptr && !taken->open && taken->fence <= completed) {
        taken->used = 0;
    }

    if (taken == nullptr || OnlineDescriptorsPerQueue - taken->used < count) {
        if (taken != nullptr) {
            taken->filling = false;
        }

        taken = Next(device, compute, completed, slots.failure);
        if (taken == nullptr) {
            return slots;
        }

        taken->used = 0;
        taken->filling = true;
    }

    slots.heap = taken->heap.Get();
    slots.first = taken->used;
    taken->used += count;
    taken->open = true;
    taken->idle = 0;
    return slots;
}

void OnlineHeapPool::Close(uint64 fence, uint64 graphicsCompleted,
                           uint64 computeCompleted) noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        Entry& entry = entries_[index - 1];
        if (entry.open) {
            // 기록은 한 번에 하나라 열린 heap은 모두 지금 끝난 기록의 것이다.
            entry.open = false;
            entry.fence = fence;
            continue;
        }

        const uint64 completed = entry.compute ? computeCompleted : graphicsCompleted;
        if (++entry.idle > IdleRecordings && entry.fence <= completed) {
            auto removed = entries_.TryRemoveAtSwap(index - 1);
            (void)removed;
        }
    }
}

void OnlineHeapPool::Clear() noexcept {
    entries_.Clear();
}

} // namespace rocks::graphics::d3d12
