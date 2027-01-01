#pragma once

#include <Core/Memory/Allocator.h>

namespace sandbox {

class VirtualShadowMaskBench;

// 가상 그림자 시각화(Docs/Design/VirtualShadows 13.6절)의 그림을 CPU의 기대색과 견준다. 화면
// 마스크의 시험 장면을 쓴다. bench는 연 것이어야 하고, 실패는 bench에 적는다.
//
// 사용 예:
//   if (bench.Open()) {
//       RunVirtualShadowVisualizeRounds(bench, allocator);
//   }
void RunVirtualShadowVisualizeRounds(VirtualShadowMaskBench& bench,
                                     rocks::Allocator& allocator) noexcept;

} // namespace sandbox
