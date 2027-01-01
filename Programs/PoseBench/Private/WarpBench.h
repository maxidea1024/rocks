#pragma once

#include "BenchAllocator.h"

#include <Base/Types.h>

namespace rocks::pose_bench {

// root motion을 목표에 맞추는 계산을 잰다(Docs/Design/MotionWarping 3.7절). 구간 밖, 이동과 회전,
// 본 기준점, 배율을 캐릭터 1명과 characters명으로 재고 표를 찍는다. 애니메이션을 읽는 비용은
// 클립마다 다르므로 넣지 않고, 읽은 횟수를 함께 찍는다. 재는 동안 할당이 있으면 거짓이다.
bool MeasureWarp(BenchAllocator& allocator, uint32 characters, uint32 rounds) noexcept;

} // namespace rocks::pose_bench
