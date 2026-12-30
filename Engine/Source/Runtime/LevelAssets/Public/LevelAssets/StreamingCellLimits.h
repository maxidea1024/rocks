#pragma once

#include <Base/Types.h>

namespace rocks {

// 스트리밍 셀 계층 단계의 상한이다(Docs/Design/WorldStreaming 3.3절). 단계 L의 셀 한 변은
// cellSize × 2^L이다.
inline constexpr uint32 MaxStreamingCellLevel = 40;

// 공간 밖 셀의 계층 단계다. 실행 중 로드 순서에서 공간 셀보다 먼저 온다(UE의 MAX_int32 —
// WorldPartitionRuntimeHashSetStreamingGeneration.cpp:166).
inline constexpr uint8 NonSpatialHierarchyLevel = 255;

} // namespace rocks
