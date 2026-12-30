#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MotionWarping/MotionWarpWindow.h>

namespace rocks {

// composition의 타임라인에 놓인 구간을 모두 out 뒤에 덧붙인다. 더한 부분은 시작하는 차례이고, 같은
// 순간에 시작하면 컴포지션의 이벤트가 클립의 이벤트보다 먼저, 그 안에서는 목록의
// 차례다(Docs/Design/MotionWarping 2.1절, UE GetMotionWarpingWindowsFromAnimation).
//
// - 이벤트의 settings가 MotionWarpEventSettings나 RootMotionScaleEventSettings인 것만 본다. 길이가
//   없는 것은 건너뛴다.
// - usesClipWindows가 참이면 첫 슬롯 트랙이 쓰는 클립의 이벤트도 찾는다. 세그먼트의 시작, 배율,
//   반복을 적용한 자리이고, 반복마다 구간이 하나다. 쓰는 범위 밖의 부분은 잘린다.
// - 시작과 끝이 섹션의 시작과 허용 오차(AnimationCompositionTimeTolerance) 안이면 섹션의 시작으로
//   맞춘다.
//
// 사용 예(재생을 처음 볼 때 한 번):
//   Array<MotionWarpWindow> windows(allocator);
//   if (auto found = CollectMotionWarpWindows(*source.data, usesClipWindows_, windows); !found)
//   {...}
//
// 수명: 구간은 composition 안의 설정을 가리킨다. composition이 더 오래 살아야 한다.
// 오류: 할당 실패. 이때 out은 그대로다. 스레드: 어느 스레드에서도 부를 수 있다.
ROCKS_MOTIONWARPING_API Result<void>
CollectMotionWarpWindows(const AnimationCompositionData& composition, bool usesClipWindows,
                         Array<MotionWarpWindow>& out) noexcept;

} // namespace rocks
