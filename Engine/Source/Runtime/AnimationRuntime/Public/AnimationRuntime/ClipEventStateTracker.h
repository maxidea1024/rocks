#pragma once

#include <AnimationRuntime/ClipEventDispatch.h>
#include <AnimationRuntime/DispatchedClipEvent.h>
#include <AnimationRuntime/QueuedClipEvent.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

// 인스턴스 하나의 활성 구간 이벤트 목록이다(Docs/Design/AnimationRuntime 8.3절, UE
// UAnimInstance::ActiveAnimNotifyState·TriggerAnimNotifies). 프레임마다 QueueClipEvents 결과로
// Update를 불러 일반 이벤트·구간 이벤트의 시작·끝·진행 목록을 받는다.
//
// 사용 예:
//   ClipEventStateTracker tracker(allocator);
//   ClipEventDispatch dispatch(allocator);
//   if (auto updated = tracker.Update(queue.View(), dispatch); !updated) { return updated; }
//   // triggered → ended → began → ticked 순서로 처리기를 부른다.
//
// 수명: allocator는 tracker보다 오래 산다. 스레드: 한 스레드에서만 쓴다.
class ROCKS_ANIMATIONRUNTIME_API ClipEventStateTracker {
public:
    explicit ClipEventStateTracker(Allocator& allocator) noexcept;

    // out을 이번 프레임 목록으로 채운다. queue의 일반 이벤트는 triggered, 새 구간 이벤트는 began(새
    // instanceId), 이번에 안 걸린 활성 구간 이벤트는 ended, 이번 활성 목록은 ticked다. 같은 구간
    // 이벤트(source·eventIndex)는 instanceId를 이어받고 reachedEnd는 이번 값이 된다. 할당 실패면 그
    // 오류이고 활성 목록·instanceId는 그대로다(out 내용은 정하지 않는다).
    Result<void> Update(Span<const QueuedClipEvent> queue, ClipEventDispatch& out) noexcept;

    // 활성 구간 이벤트 전부를 out.ended로 내고 비운다(UE EndNotifyStates — 인스턴스 정리). out의
    // 다른 목록은 비운다. 할당 실패면 그 오류이고 활성 목록은 그대로다.
    Result<void> EndAll(ClipEventDispatch& out) noexcept;

    // 끝을 내지 않고 활성 목록을 비운다. instanceId는 이어서 늘어난다.
    void Reset() noexcept;

    Span<const DispatchedClipEvent> Active() const noexcept {
        return active_.View();
    }

private:
    Array<DispatchedClipEvent> active_;
    Array<DispatchedClipEvent> remaining_;
    Array<DispatchedClipEvent> next_;
    uint64 nextInstanceId_ = 1;
};

} // namespace rocks
