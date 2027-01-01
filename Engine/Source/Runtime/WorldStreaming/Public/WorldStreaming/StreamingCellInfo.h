#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <LevelAssets/HlodCellSource.h>
#include <LevelAssets/StreamingCellRecord.h>

namespace rocks {

// 스트리밍 판정이 보는 셀 하나다(Docs/Design/WorldStreaming 4.1.1절). StreamingCellRecord에서
// 본문과 에셋 목록을 뺀 값이고 뜻은 같은 이름의 필드와 같다. 셀 번호는 셀 표의 원소 번호다.
struct StreamingCellInfo {
    explicit StreamingCellInfo(Allocator& allocator) noexcept
        : name(allocator), layers(allocator), hlodSources(allocator) {
    }

    String name;
    // 격자 번호다(StreamingCellIndex::Grid). 설정의 격자 뒤에 HLOD 격자가 이어진다.
    uint16 grid = 0;
    bool spatial = true;
    uint8 hierarchyLevel = 0;
    // WorldStreamingSettings::layers 번호다(오름차순·중복 없음).
    Array<uint16> layers;
    Box<double> cellBounds;
    Box<double> contentBounds;
    int32 priority = 0;
    bool blockOnSlowStreaming = false;
    bool clientOnlyVisible = false;
    // 내려간 먼 셀을 대신 그리는 셀인지와, 든 HlodActor마다의 소스 셀이다(entity 순).
    bool hlod = false;
    Array<HlodCellSource> hlodSources;
};

// record의 셀 값이다. 오류는 할당 실패뿐이다(값 검사는 StreamingCellIndex::Build가 한다).
//
// 사용 예:
//   for (const StreamingCellRecord& record : level.streamingCells) {
//       auto cell = MakeStreamingCellInfo(allocator, record);
//       if (!cell || !cells.TryPushBack(Move(cell.Value()))) { ... }
//   }
ROCKS_WORLDSTREAMING_API Result<StreamingCellInfo>
MakeStreamingCellInfo(Allocator& allocator, const StreamingCellRecord& record) noexcept;

} // namespace rocks
