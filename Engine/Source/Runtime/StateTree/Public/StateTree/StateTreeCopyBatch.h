#pragma once

#include <Base/Types.h>

namespace rocks {

// 노드 하나의 property binding 복사 묶음이다(UE FPropertyBindingCopyInfoBatch —
// Docs/Design/StateTree 7.7절): template Copies()의 [begin, end) 범위. 실행 노드
// BindingsBatch()·OutputBindingsBatch()가 번호로 가리킨다.
//
// 사용 예:
//   const StateTreeCopyBatch& batch = templ.CopyBatches()[node.BindingsBatch().value];
//   for (uint16 index = batch.begin; index < batch.end; ++index) { ... }
struct StateTreeCopyBatch {
    uint16 begin = 0;
    uint16 end = 0;
};

} // namespace rocks
