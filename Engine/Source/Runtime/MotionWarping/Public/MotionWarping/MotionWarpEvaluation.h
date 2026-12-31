#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <MotionWarping/MotionWarpInput.h>
#include <MotionWarping/MotionWarpObserver.h>
#include <MotionWarping/MotionWarpStep.h>

// root motion을 목표에 맞추는 계산이다(Docs/Design/MotionWarping 3장). World를 모르고 할당하지
// 않는다. 같은 입력이면 같은 값을 내므로 네트워크 예측도 이 함수를 바로 부른다.
//
// 사용 예:
//   // steps: 이번 진행이 지나는 구간과, 전부터 지나던 구간
//   const Transform3f motion = WarpRootMotion(input, steps, observer);
//   const RootMotionMove move = ConvertRootMotionToWorld(input.component, input.actor, motion);
//
// 스레드: 인자로 준 값만 읽고 고친다.
namespace rocks {

// input.ranges를 지나는 동안의 root 이동(메시 컴포넌트 공간)을 구간의 설정대로 고쳐 돌려준다. 어느
// 구간에도 들지 않는 부분은 애니메이션 그대로다. steps는 이벤트의 차례이고, 겹친 구간은 그
// 차례로 적용한다. steps의 state를 이번 진행의 끝으로 바꾸고 goal과 changesMotion을 적는다.
//
// 막히지 않으면 구간의 끝에서 목표에 닿는다. 이동만 맞추면 경로는 애니메이션의 경로에서 처음
// 오차보다 멀리 벗어나지 않는다. 역재생하는 범위는 고치지 않는다.
//
// 계약(ROCKS_ASSERT): 구간은 start < end이고 warp와 scale 가운데 하나만 있다. up은 단위 벡터이고
// 변환과 목표는 유한하다.
ROCKS_MOTIONWARPING_API Transform3f WarpRootMotion(const MotionWarpInput& input,
                                                   Span<MotionWarpStep> steps,
                                                   MotionWarpObserver& observer) noexcept;

// 움직임을 쓰지 않은 진행 뒤에 부른다. ranges를 지나는 동안 벗어난 구간을 WarpRootMotion과 같은
// 까닭으로 끝낸다. 새 구간을 시작하지는 않는다.
ROCKS_MOTIONWARPING_API void SettleMotionWarpWindows(Span<MotionWarpStep> steps,
                                                     Span<const AnimationCompositionRange> ranges,
                                                     MotionWarpObserver& observer) noexcept;

// 재생이 끊긴 뒤에 부른다. 지나던 구간을 모두 Interrupted로 끝낸다.
ROCKS_MOTIONWARPING_API void InterruptMotionWarpWindows(Span<MotionWarpStep> steps,
                                                        MotionWarpObserver& observer) noexcept;

// 지나는 구간을 끈다. 구간을 벗어날 때까지 다시 켜지지 않는다. 지나는 중이 아니거나 이미 껐으면
// 아무 일도 하지 않는다.
ROCKS_MOTIONWARPING_API void DisableMotionWarpWindow(Span<MotionWarpStep> steps, uint32 step,
                                                     MotionWarpObserver& observer) noexcept;

// 다음 진행에서 들어설 구간을 미리 끈다. 들어섰다가 벗어날 때까지 켜지지 않고, 시작과 끝을 알리지
// 않는다. 이미 지나는 중이거나 껐으면 아무 일도 하지 않는다.
ROCKS_MOTIONWARPING_API void DisableMotionWarpWindowAhead(MotionWarpStep& step) noexcept;

// 앞으로 지나는 범위가 window에 드는지다. WarpRootMotion에 넘길 구간을 고를 때 쓴다.
ROCKS_MOTIONWARPING_API bool
PassesMotionWarpWindow(const MotionWarpWindow& window,
                       Span<const AnimationCompositionRange> ranges) noexcept;

// ranges를 지나는 동안 step의 구간에 새로 들어서는지다. 지나던 구간도 벗어났다가 다시 들어서면
// 참이다. 예: 섹션을 반복하는 재생이 그 섹션의 구간을 다시 지난다.
ROCKS_MOTIONWARPING_API bool
EntersMotionWarpWindow(const MotionWarpStep& step,
                       Span<const AnimationCompositionRange> ranges) noexcept;

} // namespace rocks
