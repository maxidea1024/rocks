#pragma once

#include "UeParityTypes.h"

#include <Core/Memory/Allocator.h>

namespace rocks::ui::ue_parity {

// 묶음 하나의 장면을 모두 실행해 UE 기준값과 비교한다(47.5절). 위치·크기는 LayoutTolerance 안이면
// 같고, 기록 줄·상태 줄은 정확히 같아야 한다. 다른 항목이 알려진 차이 표(UeParityDifferences.h)에
// 같은 값으로 있으면 받는다. 받지 못한 차이, 실행 실패, 쓰이지 않은 차이 항목은 장면·항목·UE
// 값·Rocks 값을 로그에 남기고 false다.
bool CheckUeParitySuite(Allocator& allocator, ParitySuite suite) noexcept;

} // namespace rocks::ui::ue_parity
