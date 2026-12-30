#pragma once

#include <Core/Text/StringView.h>
#include <World/Streaming/WorldLayerState.h>
#include <World/Streaming/WorldStreamingMode.h>
#include <WorldStreaming/StreamingCellState.h>
#include <WorldStreaming/StreamingCellTarget.h>
#include <WorldStreaming/StreamingPerformance.h>
#include <WorldStreaming/WorldStreamingState.h>

namespace rocks::detail {

// 로그와 콘솔 출력에 쓰는 값 이름이다.
StringView StreamingStateName(WorldStreamingState state) noexcept;
StringView StreamingModeName(WorldStreamingMode mode) noexcept;
StringView StreamingCellStateName(StreamingCellState state) noexcept;
StringView StreamingCellTargetName(StreamingCellTarget target) noexcept;
StringView WorldLayerStateName(WorldLayerState state) noexcept;
StringView StreamingPerformanceName(StreamingPerformance performance) noexcept;

} // namespace rocks::detail
