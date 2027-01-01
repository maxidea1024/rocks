#include "D3D12OnlineHeapPool.h"

#include <Core/Move.h>

#include "D3D12DeviceImpl.h"

namespace rocks::graphics::d3d12 {

ID3D12DescriptorHeap* OnlineHeapPool::Take(ID3D12Device* device, bool compute, uint64 completed,
                                           HRESULT& failure) noexcept {
    failure = S_OK;
    Entry* taken = nullptr;
    for (Entry& entry : entries_) {
        if (!entry.open && entry.compute == compute && entry.fence <= completed) {
            taken = &entry;
            break;
        }
    }

    if (taken == nullptr) {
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
        taken = &entries_[entries_.Size() - 1];
    }

    taken->open = true;
    taken->idle = 0;
    ++open_;
    mostPerRecording_ = open_ > mostPerRecording_ ? open_ : mostPerRecording_;
    return taken->heap.Get();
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

    open_ = 0;
}

void OnlineHeapPool::Clear() noexcept {
    entries_.Clear();
    open_ = 0;
}

} // namespace rocks::graphics::d3d12
