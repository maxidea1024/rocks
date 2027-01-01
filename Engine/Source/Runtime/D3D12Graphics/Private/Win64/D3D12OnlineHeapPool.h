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

// queue의 descriptor ring이 찼을 때 기록이 갈아타는 shader-visible heap을 모아 준다
// (RenderBase 9.11절 5항, UE FD3D12LocalOnlineHeap).
//
// - queue마다 채우는 중인 heap이 하나 있다. 뒤의 기록은 그 heap의 남은 칸을 이어 쓰고, 다 찼을 때만
//   다음 heap으로 간다. 프레임 하나가 기록 여럿이라, 기록마다 새 heap을 주면 GPU가 따라올 때까지
//   기록 수만큼 heap이 는다.
// - 기록이 끝나면 Close가 그 기록이 쓴 heap에 제출 fence를 적는다. GPU가 다 쓴 heap은 처음부터 다시
//   채운다.
// - IdleRecordings번의 기록 동안 쓰지 않은 heap은 놓는다. 잠깐 넘친 장면이 지나가면 메모리가
//   돌아온다.
// - 장치의 잠금 안에서만 부른다.
class OnlineHeapPool {
public:
    // 잡은 칸이다. heap이 null이면 새 heap을 만들지 못했고 failure에 이유가 있다.
    struct Slots {
        ID3D12DescriptorHeap* heap = nullptr;
        uint32 first = 0;
        HRESULT failure = S_OK;
    };

    explicit OnlineHeapPool(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 지금 기록이 쓸 이어진 count칸을 잡는다. completed는 그 queue가 끝낸 fence 값이다.
    Slots Take(ID3D12Device* device, bool compute, uint64 completed, uint32 count) noexcept;
    // 기록이 끝났다. 그 기록이 쓴 heap을 fence로 닫고 오래 쉰 heap을 놓는다.
    void Close(uint64 fence, uint64 graphicsCompleted, uint64 computeCompleted) noexcept;
    void Clear() noexcept;

    // 한때 가장 많았던 heap 수와, 지금까지 만든 수다(종료 로그가 적는다).
    uint32 MostHeld() const noexcept {
        return mostHeld_;
    }

    uint32 Created() const noexcept {
        return created_;
    }

private:
    static constexpr uint32 IdleRecordings = 4096;

    struct Entry {
        ComRef<ID3D12DescriptorHeap> heap;
        uint64 fence = 0;
        uint32 used = 0;
        uint32 idle = 0;
        bool compute = false;
        // 그 queue가 채우는 중인 heap이다.
        bool filling = false;
        // 아직 제출하지 않은 기록이 쓰고 있다.
        bool open = false;
    };

    // 처음부터 채울 heap을 고르거나 만든다. 실패하면 null이다.
    Entry* Next(ID3D12Device* device, bool compute, uint64 completed, HRESULT& failure) noexcept;

    Array<Entry> entries_;
    uint32 mostHeld_ = 0;
    uint32 created_ = 0;
};

} // namespace rocks::graphics::d3d12
