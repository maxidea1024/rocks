#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::render {

// Polyte page의 자리를 나눠 준다(Docs/Design/Polyte 4.1절). 자리 번호의 단위는 루트 page 하나(32
// KiB)다. 128 KiB인 칸 하나를 스트리밍 page 하나나 루트 page 넷이 쓰고, 늘 가장 앞의 빈 곳을 준다.
//
// 사용 예:
//   pages.SetCapacity(slotLimit, streamingLimit);
//   auto unit = pages.AllocateStreaming();       // 버퍼는 pages.SlotCount()칸 이상이어야 한다
//   pages.Free(unit.Value());
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolytePageAllocator {
public:
    explicit PolytePageAllocator(Allocator& allocator) noexcept;

    // 칸 수 상한(장치)과, 그 가운데 스트리밍 page가 쓸 수 있는 칸 수다. 이미 준 자리는 그대로다.
    void SetCapacity(uint32 slots, uint32 streamingSlots) noexcept;

    // page 하나의 첫 자리 번호다. 스트리밍 page는 4의 배수부터 이어진 넷이다. 오류: 자리가 없으면
    // CapacityExceeded, 할당 실패.
    Result<uint32> AllocateRoot() noexcept;
    Result<uint32> AllocateStreaming() noexcept;

    // 위 둘이 준 자리를 놓는다. 할당하지 않는다.
    void Free(uint32 unit) noexcept;

    // 쓰는 칸의 끝과, 쓰는 자리 수다.
    uint32 SlotCount() const noexcept {
        return static_cast<uint32>(slots_.Size());
    }

    uint32 StreamingPages() const noexcept {
        return streamingPages_;
    }

    uint32 RootPages() const noexcept {
        return rootPages_;
    }

    // 스트리밍 page가 쓸 수 있는 칸 수다(SetCapacity).
    uint32 StreamingCapacity() const noexcept {
        return streamingCapacity_;
    }

    // 루트 page가 쓰는 칸을 뺀, 스트리밍 page가 실제로 쓸 수 있는 칸 수다(이미 쓰는 칸 포함).
    uint32 StreamingRoom() const noexcept;

    // 스트리밍 page를 더 줄 수 있는 수다(루트 page가 칸을 새로 쓰면 줄어든다).
    uint32 FreeStreamingPages() const noexcept;

private:
    Result<uint32> TakeEmptySlot() noexcept;

    // 칸마다의 상태다: 0은 빈 칸, 1–15는 루트 page가 쓰는 자리의 bit, 16은 스트리밍 page다.
    Array<uint8> slots_;
    uint32 capacity_ = 0;
    uint32 streamingCapacity_ = 0;
    uint32 usedSlots_ = 0;
    uint32 streamingPages_ = 0;
    uint32 rootPages_ = 0;
    // 이보다 앞에는 빈 칸이 없고, 자리가 남은 루트 칸이 없다.
    uint32 firstEmpty_ = 0;
    uint32 firstPartial_ = 0;
};

} // namespace rocks::render
