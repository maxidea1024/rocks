#pragma once

#include <AnimationRuntime/ClipEventDispatch.h>
#include <AnimationRuntime/ClipEventStateTracker.h>
#include <AnimationRuntime/QueuedClipEvent.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 재생 하나가 클립 이벤트를 내는 데 쓰는 상태다. 진행 중인 구간 이벤트를 기억하므로, 함께 도는
// 재생은 따로 가져야 서로의 구간을 끝내지 않는다. SkeletalMeshComponent의 주 재생과 후처리
// 그래프가 하나씩 갖는다(Docs/Design/AnimationGraph 19.9절).
//
// 스레드: 게임 스레드에서만 쓴다.
struct SkeletalMeshClipEventChannel {
    explicit SkeletalMeshClipEventChannel(Allocator& allocator) noexcept
        : queue(allocator), tracker(allocator), dispatch(allocator), endDispatch(allocator) {
    }

    // 이번에 낼 이벤트와, 진행 중인 구간이다.
    Array<QueuedClipEvent> queue;
    ClipEventStateTracker tracker;
    // 이번 목록과, 재생을 끝낼 때의 목록이다.
    ClipEventDispatch dispatch;
    ClipEventDispatch endDispatch;
    // 처리기를 부르는 중인지와, 그 사이 처리기가 재생을 끝냈는지다. 끝은 목록을 다 낸 뒤 낸다.
    bool isDispatching = false;
    bool endPending = false;
    // 이벤트를 내고 있는 재생 자료의 주소다. 처리기 안에서 옮긴 위치가 같은 자료의 것인지 본다.
    const void* source = nullptr;
};

} // namespace rocks
