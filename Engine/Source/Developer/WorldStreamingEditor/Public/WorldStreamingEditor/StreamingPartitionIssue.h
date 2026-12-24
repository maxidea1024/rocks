#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks {

// 셀 나누기가 알리는 일의 종류다(Docs/Design/WorldStreaming 2.3·3.2절).
enum class StreamingPartitionIssueKind : uint8 {
    // 행이 고른 격자 이름이 맵에 없어 주 격자를 쓴다(이름마다 한 번 — row가 그 이름을 쓴 첫 행).
    UnknownGrid,
    // 행의 층이 맵 층 목록에 없어 뺐다(층마다 한 번 — layer가 그 층, row가 첫 행).
    UnknownLayer,
    // 묶음 안 공간 로드 값이 달라 모두 공간 밖으로 고쳤다(row = 묶음의 첫 행 — 아래도 같다).
    MixedSpatialLoading,
    // 묶음 안 런타임 층 집합이 달라 모두 층 없음으로 고쳤다.
    MixedLayers,
    // 묶음 안 격자가 달라 모두 주 격자로 고쳤다.
    MixedGrids,
    // 오류: 행의 bounds가 유효하지 않다.
    InvalidBounds,
    // 오류: 같은 (kind, entity) 행이 둘 이상이다.
    DuplicateRow,
    // 오류: 묶음을 셀에 놓을 수 없다(단계 상한이나 좌표 범위를 넘는다).
    ClusterOutOfRange,
    // 오류: 공간 자료의 상자가 유효하지 않다(region이 그 자료 — 아래도 같다).
    InvalidRegion,
    // 오류: 공간 자료를 셀에 놓을 수 없다(단계 상한이나 좌표 범위를 넘는다).
    RegionOutOfRange
};

// 셀 나누기가 알리는 일 하나다. row는 입력 descriptors의 번호다. InvalidRegion·RegionOutOfRange는
// 행이 없으므로 row가 아니라 region(입력 regions의 번호)을 읽는다.
struct StreamingPartitionIssue {
    StreamingPartitionIssueKind kind = StreamingPartitionIssueKind::UnknownGrid;
    uint32 row = 0;
    AssetId layer{};
    uint32 region = 0;
};

} // namespace rocks
