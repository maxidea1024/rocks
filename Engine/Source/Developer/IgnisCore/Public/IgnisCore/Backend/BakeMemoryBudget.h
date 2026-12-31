#pragma once

#include <Base/Types.h>
#include <Platform/Atomics.h>

namespace rocks::ignis {

// 굽기 메모리의 상한(byte)이다. requested가 0이면 물리 메모리의 절반이다
// (LightBakeWorldSettings::cpuMemoryBudgetMiB). worker와 추출의 하늘 capture가 함께 쓴다.
ROCKS_IGNISCORE_API uint64 ResolveBakeMemoryBudget(uint64 requested) noexcept;

// 굽기가 쓰는 메모리 하나의 상한이다(Docs/Design/Ignis 3.7·14.10.11절). 장면·테이블·누적 값은
// BakeBudgetAllocator로, Embree BVH는 메모리 감시 함수로 여기에 센다.
//
// 스레드: 모든 함수를 아무 스레드에서나 부른다.
//
// 예:
//   BakeMemoryBudget budget(uint64{8} << 30);
//   if (!budget.TryReserve(bytes)) { return Result<void>::Failure(ErrorCode::OutOfMemory); }
//   budget.Release(bytes);
class BakeMemoryBudget {
public:
    explicit BakeMemoryBudget(uint64 limitBytes) noexcept : limit_(limitBytes) {
    }

    BakeMemoryBudget(const BakeMemoryBudget&) = delete;
    BakeMemoryBudget& operator=(const BakeMemoryBudget&) = delete;

    // 상한 안이면 세고 참을 돌려준다. 넘으면 세지 않고 거절을 적는다.
    ROCKS_IGNISCORE_API bool TryReserve(uint64 bytes) noexcept;

    // 이미 할당한 양을 센다. 상한을 넘어도 거절하지 않고, 다음 TryReserve가 거절한다.
    ROCKS_IGNISCORE_API void Count(uint64 bytes) noexcept;

    ROCKS_IGNISCORE_API void Release(uint64 bytes) noexcept;

    uint64 LimitBytes() const noexcept {
        return limit_;
    }

    ROCKS_IGNISCORE_API uint64 UsedBytes() const noexcept;
    ROCKS_IGNISCORE_API uint64 PeakBytes() const noexcept;

    // 거절한 적이 있는지와, 처음 거절한 때의 사용량·더 달라고 한 양이다. IGN019 진단에 담는다.
    // 계산 스레드가 모두 끝난 뒤에 읽는다.
    ROCKS_IGNISCORE_API bool WasRefused() const noexcept;

    // 거절한 적을 지운다. 거절되어도 계속하는 일이 끝난 뒤에 부르면, 나중의 거절이 진단에 남는다.
    // 다른 스레드가 쓰지 않을 때 부른다.
    ROCKS_IGNISCORE_API void ForgetRefusal() noexcept;

    uint64 RefusedUsedBytes() const noexcept {
        return refusedUsed_;
    }

    uint64 RefusedRequestBytes() const noexcept {
        return refusedRequest_;
    }

private:
    void RaisePeak(uint64 used) noexcept;

    uint64 limit_;
    platform::Atomic<uint64> used_{0};
    platform::Atomic<uint64> peak_{0};
    platform::Atomic<uint32> refused_{0};
    // refused_를 0에서 1로 바꾼 스레드만 쓴다.
    uint64 refusedUsed_ = 0;
    uint64 refusedRequest_ = 0;
};

} // namespace rocks::ignis
