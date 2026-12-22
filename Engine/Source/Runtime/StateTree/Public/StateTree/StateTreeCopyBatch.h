#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 노드 하나의 property binding 복사 묶음이다(UE FPropertyBindingCopyInfoBatch —
// Docs/Design/StateTree 7.7절): template Copies()의 [begin, end) 범위. 실행 노드
// BindingsBatch()·OutputBindingsBatch()가 번호로 가리킨다. 입력 묶음은 복사 앞에 부를 property
// function도 가진다(10.7절).
//
// 사용 예:
//   const StateTreeCopyBatch& batch = templ.CopyBatches()[node.BindingsBatch().value];
//   for (uint16 index = batch.begin; index < batch.end; ++index) { ... }
struct StateTreeCopyBatch {
    uint16 begin = 0;
    uint16 end = 0;
    // 복사 앞에 순서대로 부를 함수의 노드 번호 범위다(없으면 둘이 같다). 쓰이는 함수가 쓰는
    // 함수보다 앞이다.
    uint16 functionsBegin = 0;
    uint16 functionsEnd = 0;
    // 함수를 부르는 동안의 지금 상태다(전역 노드의 함수는 무효).
    StateTreeStateHandle functionState;
    // 함수 instance를 모두 담는 버퍼의 요구다(byte).
    uint32 functionScopeSize = 0;
    uint32 functionScopeAlignment = 1;

    bool HasFunctions() const noexcept {
        return functionsBegin != functionsEnd;
    }
};

} // namespace rocks
