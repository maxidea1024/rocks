#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <WorldStreamingEditor/StreamingCellPlan.h>

// 굽기의 소스가 되는 보통 셀이다(Docs/Design/Hlod 2.4절). 굽기가 적은 것을 쿠킹이 같은 계산으로
// 견주어 낡은 결과를 안다(5.4절).
namespace rocks {

// 굽기가 LevelHlodData::cells에 적는 셀인지다. 위치가 있고 행이 하나라도 든 셀이다. 조명이나
// navigation 자료만 든 셀은 대신할 것이 없다.
inline bool IsHlodSourceCell(const StreamingCellPlan& cell) noexcept {
    return cell.spatial && !cell.rows.IsEmpty();
}

// 셀에 든 행(entity와 상자)의 해시다(HlodCellRecord::rows). descriptors는 셀을 나눌 때의 것이다.
// 행의 차례에는 기대지 않는다. 오류: 할당 실패.
//
// 사용 예:
//   auto rows = HashHlodSourceRows(allocator, level.streamingDescriptors.View(), cell);
//   const bool moved = rows && !(rows.Value() == baked.rows);
ROCKS_WORLDSTREAMINGEDITOR_API Result<ContentHash>
HashHlodSourceRows(Allocator& allocator, Span<const StreamingActorDescriptor> descriptors,
                   const StreamingCellPlan& cell) noexcept;

} // namespace rocks
