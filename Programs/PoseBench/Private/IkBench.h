#pragma once

#include "BenchAllocator.h"

#include <Base/Types.h>

namespace rocks::pose_bench {

// IK rig의 풀이를 잰다(Docs/Design/IkRig 5.6절). 솔버가 없는 rig, 두 다리, 전신을 캐릭터 1명과
// characters명으로 풀고 표를 찍는다. 준비하지 못했거나 푸는 동안 할당이 있으면 거짓이다.
bool MeasureIk(BenchAllocator& allocator, uint32 characters, uint32 rounds) noexcept;

} // namespace rocks::pose_bench
