#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <Platform/Sync.h>

namespace rocks::graphics {

// 그리는 스레드와 표시 스레드가 표시 텍스처 쌍을 주고받는 상태다(Docs/Design/Renderer 57.6절 FG3).
// GPU와 창을 모르며, backend의 표시 스레드(D3D12PacedPresenter)가 하나씩 가진다.
//
// 쌍 하나의 상태: 비어 있음 → 빌림(Acquire) → 넘김(Submit) → 표시 중(Take) → 비어 있음(Complete).
// 쌍은 둘이라 그리는 쪽이 표시보다 한 프레임 넘게 앞서면 Acquire가 기다린다.
//
// 사용 예(그리는 스레드):
//   auto pair = queue.Acquire();            // 표시 스레드의 첫 오류가 있으면 그것을 돌려준다
//   ... pair의 텍스처에 합성을 기록하고 제출한다 ...
//   queue.Submit({.pair = pair.Value(), .ready = fence, .hasGenerated = true});
//   // 제출하지 못한 프레임: queue.Release();
//   // 텍스처나 스왑체인을 다시 만들기 전에: queue.WaitIdle();
//   // 끝낼 때: queue.Stop(); 표시 스레드를 Join한다
//
// 사용 예(표시 스레드):
//   PacedPresentQueue::Submission next;
//   while (queue.Take(next)) {
//       if (auto shown = Show(next); !shown) { queue.Fail(shown.Error()); }
//       queue.Complete();
//   }
//
// 스레드: Acquire·Submit·Release·WaitIdle·Stop은 그리는 스레드, Take·Fail·Complete는 표시 스레드다.
class ROCKS_GRAPHICS_API PacedPresentQueue {
public:
    static constexpr uint32 PairCount = 2;

    // 넘긴 프레임 하나다.
    struct Submission {
        uint32 pair = 0;
        // 쌍을 다 그린 지점이다.
        GpuFencePoint ready;
        bool hasGenerated = false;
        // 이 프레임이 입력을 읽은 시각(ns, 단조 시계)이다. 모르면 0이다.
        uint64 inputTime = 0;
    };

    PacedPresentQueue() noexcept = default;
    PacedPresentQueue(const PacedPresentQueue&) = delete;
    PacedPresentQueue& operator=(const PacedPresentQueue&) = delete;

    // 빈 쌍을 빌린다. 둘 다 비었으면 마지막에 빌리지 않은 쪽이다. 없으면 timeoutMs까지 기다린다.
    // 표시 스레드의 오류가 저장되어 있으면 쌍을 빌리지 않고 그것을 돌려주며 지운다(장치 손실
    // Destroyed는 지우지 않는다). 실패: 이미 빌렸으면 Busy, 시간이 지나면 NotReady, Stop 뒤
    // ShuttingDown.
    Result<uint32> Acquire(uint32 timeoutMs = platform::InfiniteTimeout) noexcept;

    // 빌린 쌍을 표시 스레드에 넘기고 바로 돌아온다. 실패: 빌린 쌍이 아니면 InvalidArgument.
    Result<void> Submit(const Submission& submission) noexcept;

    // 빌린 쌍을 표시하지 않고 돌려준다. 실패: 빌린 쌍이 없으면 InvalidArgument.
    Result<void> Release() noexcept;

    // 빌린 쌍이 있는가다. index에 그 번호를 쓴다.
    bool IsAcquired(uint32& index) const noexcept;

    // 저장된 오류를 꺼낸다(Acquire가 돌려줄 것과 같은 규칙). 없으면 None이다. 다시 만들기 전에 옛
    // 오류가 새 프레임을 버리게 하지 않으려고 쓴다.
    ErrorCode TakeError() noexcept;

    // 넘긴 쌍을 표시 스레드가 모두 돌려줄 때까지 기다린다. 빌린 쌍은 기다리지 않는다.
    void WaitIdle() noexcept;

    // 새 쌍을 받지 않는다. 이미 넘긴 쌍은 표시한 뒤 Take가 거짓이 된다. 여러 번 불러도 된다.
    void Stop() noexcept;

    // 넘어온 쌍을 넘긴 순서대로 받는다. 없으면 기다린다. Stop 뒤 남은 것이 없으면 거짓이다.
    bool Take(Submission& submission) noexcept;

    // Take로 받은 쌍을 돌려준다.
    void Complete() noexcept;

    // 표시에 실패한 이유를 남긴다. 다음 Acquire가 돌려준다. 첫 오류만 남지만 장치 손실은 앞 오류를
    // 덮는다.
    void Fail(ErrorCode error) noexcept;

private:
    enum class PairState : uint8 {
        Free,
        Acquired,
        Queued,
        Presenting
    };

    struct PairSlot {
        PairState state = PairState::Free;
    };

    ErrorCode TakeErrorLocked() noexcept ROCKS_REQUIRES(mutex_);
    bool AnyPair(PairState state, uint32& index) const noexcept ROCKS_REQUIRES(mutex_);

    mutable platform::Mutex mutex_;
    // 표시 스레드와 그리는 스레드를 깨운다. 그리는 스레드는 하나라 나누면 서로를 잘못 깨우지
    // 않는다.
    platform::ConditionVariable submitted_;
    platform::ConditionVariable returned_;
    PairSlot pairs_[PairCount] ROCKS_GUARDED_BY(mutex_);
    // 넘긴 순서다. 쌍마다 한 번만 넘길 수 있으므로 넘치지 않는다.
    Submission queued_[PairCount] ROCKS_GUARDED_BY(mutex_);
    uint32 queuedCount_ ROCKS_GUARDED_BY(mutex_) = 0;
    uint32 lastAcquired_ ROCKS_GUARDED_BY(mutex_) = PairCount - 1;
    ErrorCode error_ ROCKS_GUARDED_BY(mutex_) = ErrorCode::None;
    bool stopping_ ROCKS_GUARDED_BY(mutex_) = false;
};

} // namespace rocks::graphics
