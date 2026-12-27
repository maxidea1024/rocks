#pragma once

#include "BenchAllocator.h"

#include <Base/Types.h>

namespace rocks::pose_bench {

// 포즈 리타깃을 잰다(Docs/Design/PoseRetarget 5.7절). step이 없는 것, 골반과 사슬, 거기에 두 다리의
// IK를 더한 것을 캐릭터 1명과 characters명으로 옮기고 표를 찍는다. 연결의 시간과 메모리도 찍는다.
// 준비하지 못했거나 옮기는 동안 할당이 있으면 거짓이다.
bool MeasureRetarget(BenchAllocator& allocator, uint32 characters, uint32 rounds) noexcept;

} // namespace rocks::pose_bench
