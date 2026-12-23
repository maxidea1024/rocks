#pragma once

#include <Base/Types.h>
#include <WorldStreaming/StreamingCellInfo.h>
#include <WorldStreaming/StreamingCellSelection.h>

namespace rocks {

// 셀 스트리밍이 소스를 얼마나 따라가는지다(UE EWorldPartitionStreamingPerformance). 큰 값이 더
// 늦은 것이다.
enum class StreamingPerformance : uint8 {
    // 아직 없는 셀이 멀리 있다.
    Good,
    // 소스가 아직 없는 셀에 가까워지고 있다.
    Slow,
    // 소스가 곧 아직 없는 셀에 닿는다.
    Critical,
    // 소스가 아직 없는 셀 안에 있다.
    Immediate
};

// 늦었다고 보는 기준이다(CVar world_streaming.slow_ratio·world_streaming.block_ratio). 값은
// 소스에서 셀까지의 거리를 소스가 고르는 반지름으로 나눈 비율이다.
struct StreamingPerformanceLimits {
    double slowRatio = 0.0;
    double blockRatio = 0.0;
};

struct StreamingPerformanceRating {
    StreamingPerformance performance = StreamingPerformance::Good;
    // 참이면 이 셀이 들어올 때까지 게임이 기다려야 한다.
    bool blocks = false;
};

// 편입을 바라지만 아직 없는 cell의 등급이다(UE GetStreamingPerformanceForCell —
// Docs/Design/WorldStreaming 4.7.4절). 비율이 0이면 Immediate, 기준보다 작으면 Critical, 기준의
// 두 배보다 작으면 Slow다. blocks는 기다릴 수 있는 소스(blockOnSlowLoading)와 격자
// (blockOnSlowStreaming)의 등급이 Critical 이상이고 다른 소스의 등급보다 낮지 않을 때만 참이다.
ROCKS_WORLDSTREAMING_API StreamingPerformanceRating
RateStreamingCell(const StreamingCellInfo& cell, const StreamingCellDemand& demand,
                  const StreamingPerformanceLimits& limits) noexcept;

} // namespace rocks
