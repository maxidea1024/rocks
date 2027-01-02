#pragma once

#include "StreamingCellCounts.h"

#include <TraceCapture/TraceCounter.h>

namespace rocks::detail {

// 스트리밍 계수를 Trace에 낸다(채널 "counter" — Docs/Design/WorldStreaming 4.13절). 계수는
// 프로세스에 하나라, 상태별 셀 수는 스트리밍하는 World를 모두 더한 값이다. 시험이 값을 읽어
// 내보낸다.
ROCKS_WORLDSTREAMING_API extern TraceCounter LoadingCellsCounter;
ROCKS_WORLDSTREAMING_API extern TraceCounter LoadedCellsCounter;
ROCKS_WORLDSTREAMING_API extern TraceCounter ActivatedCellsCounter;
ROCKS_WORLDSTREAMING_API extern TraceCounter FailedCellsCounter;
ROCKS_WORLDSTREAMING_API extern TraceCounter HeldCellsCounter;

// 한 World의 셀 수가 previous에서 current가 됐다.
void TraceStreamingCellCounts(const StreamingCellCounts& previous,
                              const StreamingCellCounts& current) noexcept;

// 앞 판정을 그대로 쓴 프레임이다.
void TraceReusedSelection() noexcept;

// 앞 프레임 뒤로 셀 편입에 쓴 시간이다. 편입이 없던 프레임은 0이다.
void TraceCellAdoption(uint64 nanoseconds) noexcept;

} // namespace rocks::detail
