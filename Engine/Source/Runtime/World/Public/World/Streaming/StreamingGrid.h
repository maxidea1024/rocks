#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 단계 0 셀 한 변(cm)과 로드 범위(cm)의 기본값이다(UE URuntimePartitionLHGrid —
// RuntimePartitionLHGrid.cpp:175-179).
inline constexpr int32 DefaultStreamingCellSize = 12800;
inline constexpr int32 DefaultStreamingLoadingRange = 25600;

// 스트리밍 격자 하나의 설정이다(UE URuntimePartitionLHGrid — Docs/Design/WorldStreaming 2.2절).
// WorldStreamingSettings의 mainGrid·additionalGrids가 담는다. 거리 단위는 cm다.
//
// 사용 예(맵 설정에 격자 하나 더하기):
//   StreamingGrid grid;
//   grid.name = foliageName;          // Actor의 RuntimeGrid()가 고르는 이름
//   grid.cellSize = 6400;
//   (void)settings.streaming.additionalGrids.TryPushBack(grid);
ROCKS_STRUCT()
struct StreamingGrid {
    ROCKS_GENERATED_BODY()

    // Actor가 고르는 이름이다. 주 격자(mainGrid)만 비울 수 있고, 비면
    // DefaultStreamingGridName이다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Name actors use to pick this grid. The main grid may leave it empty "
                          "and is then named Main.")
    Name name;
    ROCKS_PROPERTY(Edit, Category = "World Streaming", Units = "Centimeters", Min = 1,
                   Help = "Edge length of the smallest streaming cell.")
    int32 cellSize = DefaultStreamingCellSize;
    // 소스 모양이 격자 범위를 쓸 때의 반지름이다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming", Units = "Centimeters", Min = 1,
                   Help = "Cells closer than this to a streaming source are loaded.")
    int32 loadingRange = DefaultStreamingLoadingRange;
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Streaming", Units = "Centimeters",
                   Help = "Origin of the grid.")
    Vec3d origin{};
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Streaming", DisplayName = "Is 2D",
                   Help = "Ignores height when cells are built and when distance is measured.")
    bool is2D = true;
    // 셀 정렬 값이다(작을수록 먼저).
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Streaming",
                   Help = "Cells of a grid with a lower value load first.")
    int32 priority = 0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Streaming",
                   Help = "The game waits for cells of this grid when streaming falls behind.")
    bool blockOnSlowStreaming = false;
    // 전용 서버는 이 격자를 읽지 않는다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Streaming",
                   Help = "Dedicated servers do not load cells of this grid.")
    bool clientOnlyVisible = false;

    friend bool operator==(const StreamingGrid&, const StreamingGrid&) noexcept = default;
};

} // namespace rocks
