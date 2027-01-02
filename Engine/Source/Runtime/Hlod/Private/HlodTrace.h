#pragma once

#include <Hlod/HlodStats.h>

namespace rocks::detail {

// 한 World의 통계가 previous에서 current가 됐다. 바뀐 만큼 Trace 계수(채널 "counter")에 더한다.
// 계수는 프로세스에 하나라, World를 모두 더한 값이다(Docs/Design/Hlod 6.7절).
void TraceHlodStats(const HlodStats& previous, const HlodStats& current) noexcept;

} // namespace rocks::detail
