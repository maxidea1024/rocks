#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionPlaySource.h>
#include <AnimationRuntime/Composition/AnimationCompositionRange.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 움직임이 나온 재생의 목록이다(Docs/Design/AnimationComposition 8.6절). 재생기의 버퍼는 다음
// 진행에 지워지므로 범위를 복사해 갖는다. 여러 진행을 이어 담을 수 있다. 비워도 버퍼는 남아 다시
// 쓴다.
//
// 사용 예:
//   AnimationCompositionRootMotionSourceList list(allocator);
//   player.CollectRootMotionSources(list);   // 진행이 끝난 뒤
//   for (const AnimationCompositionRootMotionSource& source : list.View()) { ... }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. View와 항목의 ranges는 목록을 바꿀 때까지 유효하다.
// 스레드: 한 스레드에서만 쓴다.
class ROCKS_ANIMATIONRUNTIME_API AnimationCompositionRootMotionSourceList {
public:
    explicit AnimationCompositionRootMotionSourceList(Allocator& allocator) noexcept
        : sources_(allocator), ranges_(allocator) {
    }

    AnimationCompositionRootMotionSourceList(const AnimationCompositionRootMotionSourceList&) =
        delete;
    AnimationCompositionRootMotionSourceList&
    operator=(const AnimationCompositionRootMotionSourceList&) = delete;

    Span<const AnimationCompositionRootMotionSource> View() const noexcept {
        return sources_.View();
    }

    usize Size() const noexcept {
        return sources_.Size();
    }

    // 항목 하나를 뒤에 더하고 ranges를 복사한다. 오류: 할당 실패. 그때 목록은 그대로다.
    //
    // 계약(ROCKS_ASSERT): source의 data와 binding은 비어 있지 않다. ranges는 이 목록의 것이 아니다.
    Result<void> TryAppend(AnimationCompositionHandle handle,
                           const AnimationCompositionPlaySource& source,
                           Span<const AnimationCompositionRange> ranges, bool isActive,
                           const Transform3f& motion) noexcept;

    // 앞의 count개만 남긴다. 계약(ROCKS_ASSERT): count는 Size() 이하다.
    void Truncate(usize count) noexcept;

    // 항목이 쥔 재생 자료를 놓는다.
    void Clear() noexcept {
        Truncate(0);
    }

private:
    // 항목의 ranges가 ranges_의 지금 자리를 가리키게 한다. 길이는 그대로다.
    void Relink() noexcept;

    Array<AnimationCompositionRootMotionSource> sources_;
    // 모든 항목의 범위를 항목 순서로 이어 담는다.
    Array<AnimationCompositionRange> ranges_;
};

} // namespace rocks
