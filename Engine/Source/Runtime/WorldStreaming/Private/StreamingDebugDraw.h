#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Optional.h>
#include <WorldStreaming/StreamingCellInfo.h>
#include <WorldStreaming/StreamingCellState.h>
#include <WorldStreaming/StreamingVolume.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::detail {

// CVar world_streaming.draw의 값이다(UE wp.Runtime.ToggleDrawRuntimeHash2D·3D —
// Docs/Design/WorldStreaming 4.13절).
enum class StreamingDebugDrawMode : uint8 {
    Off,
    // 바라거나 읽은 셀의 칸 상자를 상태 색으로 그린다.
    Cells,
    // 셀 내용 상자와 소스마다의 범위도 그린다.
    CellsAndSources
};

// 셀 상태의 색이다.
Color StreamingCellStateColor(StreamingCellState state) noexcept;

// 셀 하나를 이번 프레임에 그린다. 2D 격자의 칸은 높이가 월드 전체라 내용 상자의 높이만큼만 그린다.
// layerColor가 있으면 CellsAndSources에서 내용 상자를 그 색으로 그린다.
void DrawStreamingCell(World& world, const StreamingCellInfo& cell, bool is2D,
                       StreamingCellState state, StreamingDebugDrawMode mode,
                       const Optional<Color>& layerColor) noexcept;

// 소스 범위 하나를 이번 프레임에 그린다. 높이를 보지 않으면 원, 아니면 구, 부채꼴이면 호와 두
// 변이다. 시험이 선이 이어지는지 보려고 내보낸다.
ROCKS_WORLDSTREAMING_API void DrawStreamingVolume(World& world,
                                                  const StreamingVolume& volume) noexcept;

} // namespace rocks::detail
