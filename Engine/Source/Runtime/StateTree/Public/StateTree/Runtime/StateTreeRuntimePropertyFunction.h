#pragma once

#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

class StateTreeExecutionContext;

// property function 실행 노드 기반이다(UE FStateTreePropertyFunctionBase의 실행 몫 —
// Docs/Design/StateTree 10.7절). 주인(binding 대상)의 입력을 복사하기 바로 앞에 불린다. instance는
// 그때마다 기본값에서 만들고 복사 뒤에 없앤다.
//
// 사용 예:
//   class MultiplyRuntime final : public StateTreeRuntimePropertyFunction {
//   public:
//       void Execute(StateTreeExecutionContext& context) const noexcept override {
//           MultiplyInstance& data = *context.InstanceDataAs<MultiplyInstance>(*this);
//           data.result = data.left * data.right;
//       }
//   };
class ROCKS_STATETREE_API StateTreeRuntimePropertyFunction : public StateTreeRuntimeNode {
public:
    ~StateTreeRuntimePropertyFunction() noexcept override;

    // instance의 입력에서 결과를 계산한다(UE Execute — 기본은 아무것도 하지 않는다). 입력을
    // 하나라도 읽지 못하면 불리지 않는다. 이 안에서 전환을 요청하거나 tree를 멈추지 않는다.
    virtual void Execute(StateTreeExecutionContext& context) const noexcept;

protected:
    StateTreeRuntimePropertyFunction() noexcept
        : StateTreeRuntimeNode(StateTreeNodeKind::PropertyFunction) {
    }
};

} // namespace rocks
