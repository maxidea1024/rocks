#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

class StateTreeBuildContext;
class StateTreeRuntimeNode;

// StateTree 에셋 노드 기반이다(UE FStateTreeNodeBase·FStateTreeEditorNode의 설정 몫 —
// Docs/Design/StateTree 3.6절, SRD3). 에셋 하위 객체이고 동작은 컴파일이 CreateRuntimeNode로 만든
// 실행 노드(StateTreeRuntimeNode)가 가진다. 직접 파생하지 않고 StateTreeTask·StateTreeCondition·
// StateTreeEvaluator에서 파생한다.
//
// 사용 예(새 task 노드):
//   ROCKS_CLASS()
//   class MyWait final : public StateTreeTask {
//       ROCKS_GENERATED_BODY()
//   public:
//       Result<UniquePtr<StateTreeRuntimeNode>>
//       CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override {
//           return context.MakeNode<MyWaitRuntime>(duration);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Wait") float duration = 1.0f;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_STATETREE_API StateTreeNode : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeNode(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 실행 노드를 만든다(context.MakeNode). 기반 칸(번호·id·이름·handle·표지)은 컴파일이 채운다.
    // 실패는 컴파일 Error로 전파된다. 빈 포인터 성공은 InvalidArgument로 본다.
    virtual Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept = 0;

    // instance data 형식과 기본값이다(StateTreeInstanceDefaults::Of(field)). 없는 노드는 빈 값이다.
    virtual StateTreeInstanceDefaults InstanceDefaults() const noexcept {
        return StateTreeInstanceDefaults{};
    }

    // 노드 id다(UE ID — binding 원천 id·이름 표). 에셋 안에서 비지 않고 겹치지 않아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Node") Guid id;
    // 노드 이름이다(UE Name — 비면 클래스 도구 이름).
    ROCKS_PROPERTY(Edit, Category = "Node") Name name;
};

} // namespace rocks
