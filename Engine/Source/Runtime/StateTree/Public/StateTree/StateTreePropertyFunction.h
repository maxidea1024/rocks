#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeNode.h>

namespace rocks {

// property function 에셋 노드 기반이다(UE FStateTreePropertyFunctionBase의 저장 몫 —
// Docs/Design/StateTree 10.7절). StateTree::propertyFunctions에 두고, binding의 소스를 이 노드의
// id로 하면 그 binding의 대상에 값을 복사하기 바로 앞에 계산한다. 입력은 대상이 이 노드의 id인
// binding이다. 함수 하나는 대상 하나만 쓴다. 실행 노드는 StateTreeRuntimePropertyFunction
// 파생이어야 한다.
//
// 사용 예:
//   StateTreePropertyBinding binding(allocator);
//   binding.source.structId = multiply.id;  // 경로는 multiply instance의 결과 멤버다
//   binding.target.structId = task.id;
ROCKS_CLASS(Abstract)
class ROCKS_STATETREE_API StateTreePropertyFunction : public StateTreeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreePropertyFunction(Allocator& allocator) noexcept : StateTreeNode(allocator) {
    }
};

} // namespace rocks
