#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/InstanceRun.h>

namespace rocks::render {

// 이어진 인스턴스의 구간을 모아 인스턴스 64개씩의 묶음으로 나눈다(Docs/Design/VirtualShadows 14장,
// UE FInstanceCullingLoadBalancer). 인스턴스마다 올리는 대신 구간을 올리고, 셰이더
// (Scene/InstanceRuns.rsh)가 묶음마다 thread group 하나로 편다. 묶음에 걸친 구간은 잘라 다음 묶음에
// 잇는다.
//
// 사용 예:
//   InstanceRunBatcher batcher(allocator);
//   (void)batcher.Add(firstRow, 200, payload, mask);
//   (void)batcher.AddSlots(chunkRow, slots, payload, mask);
//   (void)batcher.Finish();
//   ... batcher.Batches()와 batcher.Runs()를 올리고 Batches().Size()개의 group을 낸다 ...
class InstanceRunBatcher {
public:
    // maxRuns는 담을 구간 수의 한도다. InstanceRun::MaxRuns를 넘지 않는다. 시험이 넘치는 길을 볼 때
    // 줄인다.
    explicit InstanceRunBatcher(Allocator& allocator,
                                uint32 maxRuns = InstanceRun::MaxRuns) noexcept
        : maxRuns_(maxRuns), runs_(allocator), batches_(allocator) {
    }

    // 용량은 남긴다.
    ROCKS_RENDERER_API void Clear() noexcept;

    // GPU Scene의 행 firstRow부터 count개를 더한다. count가 0이면 무동작이다. payload와 mask는
    // 인스턴스마다 그대로 셰이더에 간다. 오류: 값이 배치의 칸이나 한도를 넘으면 CapacityExceeded,
    // 할당 실패. 어느 쪽이든 Clear부터 다시 한다.
    ROCKS_RENDERER_API Result<void> Add(uint32 firstRow, uint32 count, uint32 payload,
                                        uint32 mask) noexcept;

    // slots의 켜진 bit마다 행 firstRow + bit 번호를 더한다. 이어진 bit는 구간 하나가 된다. 오류는
    // Add와 같다.
    ROCKS_RENDERER_API Result<void> AddSlots(uint32 firstRow, uint64 slots, uint32 payload,
                                             uint32 mask) noexcept;

    // 덜 찬 마지막 묶음을 닫는다. 그 뒤에는 Clear부터 다시 한다. 오류: 할당 실패.
    ROCKS_RENDERER_API Result<void> Finish() noexcept;

    Span<const InstanceRun> Runs() const noexcept {
        return runs_.View();
    }

    // 묶음의 word다. Finish 뒤에 쓴다.
    Span<const uint32> Batches() const noexcept {
        return batches_.View();
    }

private:
    Result<void> CloseBatch() noexcept;

    uint32 maxRuns_;
    Array<InstanceRun> runs_;
    Array<uint32> batches_;
    // 열린 묶음의 첫 구간과 지금까지의 인스턴스 수다.
    uint32 firstRun_ = 0;
    uint32 filled_ = 0;
};

} // namespace rocks::render
