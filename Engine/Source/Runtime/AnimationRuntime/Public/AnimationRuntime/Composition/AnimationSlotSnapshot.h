#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionPlaySource.h>
#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

struct TangentCurve;

// 한 순간에 슬롯 하나를 쓰던 재생들이다(Docs/Design/AnimationGraph 15.7절).
// AnimationCompositionPlayer::SnapshotSlot이 채운다. 자료를 함께 쥐므로 재생기를 진행하거나 재생이
// 끝난 뒤에도 그 순간의 pose를 평가할 수 있다.
//
// 사용 예(갱신과 평가가 떨어져 있을 때):
//   if (auto taken = player.SnapshotSlot(slot, snapshot); !taken) { return taken; }
//   ... // 재생기가 더 진행해도 된다
//   auto done = EvaluateAnimationSlot(bones, required, snapshot.playbacks.View(), ...);
//
// 수명: 할당기는 이 값보다 오래 살아야 한다.
struct AnimationSlotSnapshot {
    explicit AnimationSlotSnapshot(Allocator& allocator) noexcept
        : playbacks(allocator), sources(allocator), curves(allocator) {
    }

    // 자리는 남겨 다음에 다시 쓴다.
    void Clear() noexcept {
        playbacks.Clear();
        sources.Clear();
        curves.Clear();
    }

    // 시작한 순서다.
    Array<AnimationSlotPlayback> playbacks;
    // playbacks가 가리키는 컴포지션 자료와 연결, 블렌드 단계의 커브다.
    Array<AnimationCompositionPlaySource> sources;
    Array<SharedPtr<const TangentCurve>> curves;
};

} // namespace rocks
