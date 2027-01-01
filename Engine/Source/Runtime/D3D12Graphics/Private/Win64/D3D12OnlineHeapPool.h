#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Platform/Win64/ComRef.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <d3d12.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::graphics::d3d12 {

using platform::windows::ComRef;

// 기록 하나가 queue의 descriptor ring을 다 썼을 때 갈아타는 shader-visible heap을 모아 준다
// (RenderBase 9.11절 5항, UE FD3D12LocalOnlineHeap::RollOver).
//
// - 기록이 끝나면 Close가 그 기록이 쓴 heap에 제출 fence를 적고, GPU가 다 쓴 뒤에 다시 준다.
// - IdleRecordings번의 기록 동안 쓰지 않은 heap은 놓는다(프레임 하나가 기록 여럿이라 수 초다). 잠깐
//   넘친 장면이 지나가면 메모리가 돌아온다.
// - 장치의 잠금 안에서만 부른다.
class OnlineHeapPool {
public:
    explicit OnlineHeapPool(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 지금 기록이 쓸 heap이다. completed는 그 queue가 끝낸 fence 값이다. 쉬는 heap이 없으면 하나
    // 만들고, 만들지 못하면 null이다(failure에 이유를 준다).
    ID3D12DescriptorHeap* Take(ID3D12Device* device, bool compute, uint64 completed,
                               HRESULT& failure) noexcept;
    // 기록이 끝났다. 그 기록이 쓴 heap을 fence로 닫고 오래 쉰 heap을 놓는다.
    void Close(uint64 fence, uint64 graphicsCompleted, uint64 computeCompleted) noexcept;
    void Clear() noexcept;

    // 기록 하나가 받은 가장 많은 수와, 지금까지 만든 수다(종료 로그가 적는다).
    uint32 MostPerRecording() const noexcept {
        return mostPerRecording_;
    }

    uint32 Created() const noexcept {
        return created_;
    }

private:
    static constexpr uint32 IdleRecordings = 4096;

    struct Entry {
        ComRef<ID3D12DescriptorHeap> heap;
        uint64 fence = 0;
        bool compute = false;
        // 아직 제출하지 않은 기록이 쓰고 있다.
        bool open = false;
        uint32 idle = 0;
    };

    Array<Entry> entries_;
    uint32 open_ = 0;
    uint32 mostPerRecording_ = 0;
    uint32 created_ = 0;
};

} // namespace rocks::graphics::d3d12
