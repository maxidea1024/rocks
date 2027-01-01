#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssets/StreamingCellTable.h>

namespace rocks::level_detail {

// 쿠킹이 만든 셀들을 저장할 셀 표로 바꿔 out에 덮어쓴다(Docs/Design/WorldStreaming 3.12.3절). 셀
// 순서를 지키고, 같은 타입 행과 참조는 처음 나온 자리에 하나만 둔다. 이름과 하위 경로는 cells에서
// 옮겨 간다. 모든 쿠킹 단계가 셀을 채운 뒤에 부른다.
//
// 오류: 데이터 행의 head가 비지 않음 InvalidArgument(쿠킹 행에는 없는 값이다), 이은 배열이
// MaxArrayElements를 넘음 CapacityExceeded, 할당 실패. 실패하면 out과 cells는 쓸 수 없다.
//
// 사용 예:
//   StreamingCellTable table(allocator);
//   if (auto built = BuildStreamingCellTable(cells, table); !built) { ... }
ROCKS_LEVELASSETSEDITOR_API Result<void> BuildStreamingCellTable(Array<StreamingCellRecord>& cells,
                                                                 StreamingCellTable& out) noexcept;

} // namespace rocks::level_detail
