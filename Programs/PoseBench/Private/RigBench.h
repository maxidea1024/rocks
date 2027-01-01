#pragma once

#include "BenchAllocator.h"

#include <Base/Types.h>

namespace rocks::pose_bench {

// 모듈로 조립한 rig와 같은 일을 하는 보통 rig의 비용을 견주어
// 찍는다(Docs/Design/ControlRig 18.13절). 캐릭터 하나와 characters명에서 잰다. 준비하지 못했거나
// 실행 중에 할당했거나 두 결과가 다르면 거짓이다.
bool MeasureRig(BenchAllocator& allocator, uint32 characters, uint32 rounds) noexcept;

} // namespace rocks::pose_bench
