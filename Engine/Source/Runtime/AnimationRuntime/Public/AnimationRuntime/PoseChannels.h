#pragma once

#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <AnimationRuntime/CurveSet.h>
#include <Core/Result.h>

namespace rocks {

// pose와 함께 나르는 값이다(Docs/Design/AnimationRuntime 10.1절). pose를 보관하거나, 맞바꾸거나,
// 비우는 곳은 커브와 속성을 따로 다루지 않고 이것째 다룬다.
//
// 사용 예:
//   PoseChannels saved(allocator);
//   if (auto copied = saved.TryAssign(channels); !copied) { return copied; }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다. 읽기만 하면 동시에 읽어도
// 된다.
class ROCKS_ANIMATIONRUNTIME_API PoseChannels {
public:
    explicit PoseChannels(Allocator& allocator) noexcept
        : curves(allocator), attributes(allocator) {
    }

    PoseChannels(PoseChannels&&) noexcept = default;
    PoseChannels& operator=(PoseChannels&&) noexcept = default;

    // 둘 다 비운다. 잡은 자리는 남는다.
    void Clear() noexcept {
        curves.Clear();
        attributes.Clear();
    }

    // other와 같게 한다. 오류: 할당 실패. 그때 내용은 정하지 않는다.
    Result<void> TryAssign(const PoseChannels& other) noexcept;

    CurveSet curves;
    AnimationAttributeSet attributes;
};

} // namespace rocks
