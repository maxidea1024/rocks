#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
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

    // 이 노드를 놓을 수 있는 스키마다(UE의 도메인별 노드 기반과 스키마의 형식 확인 —
    // Docs/Design/StateTree 6.2절). 비면 스키마의 IsNodeTypeAllowed만 본다. tree의 스키마가 이
    // 클래스이거나 그 파생이 아니면 컴파일 Error다. 한 도메인의 문맥이 있어야 도는 노드의 기반이
    // 재정의한다.
    //
    // 사용 예:
    //   TypeId RequiredSchema() const noexcept final { return TypeIdOf<MyTreeSchema>(); }
    virtual TypeId RequiredSchema() const noexcept {
        return TypeId{};
    }

    // instance data 형식과 기본값이다(StateTreeInstanceDefaults::Of(field)). 없는 노드는 빈 값이다.
    virtual StateTreeInstanceDefaults InstanceDefaults() const noexcept {
        return StateTreeInstanceDefaults{};
    }

    // 컴파일이 InstanceDefaults의 값을 template에 복사한 뒤 부른다(UE Compile의 GetInstanceDataView
    // — Docs/Design/StateTree 11.17절). 저장한 필드에서 계산해 둘 값을 instance에 채운다.
    // instance는 InstanceDefaults가 말한 형식의 값이고 context.NodeAllocator()보다 먼저 소멸한다.
    // CreateRuntimeNode가 성공했고 instance가 있는 노드에만 부른다. 실패는 컴파일 Error다.
    //
    // 사용 예:
    //   Result<void> CompileInstance(StateTreeBuildContext& context, void* data) const noexcept {
    //       static_cast<MyInstance*>(data)->squared = range * range;
    //       return Result<void>::Success();
    //   }
    virtual Result<void> CompileInstance(StateTreeBuildContext& context,
                                         void* instance) const noexcept {
        static_cast<void>(context);
        static_cast<void>(instance);
        return Result<void>::Success();
    }

    // 실행 runtime data 형식과 기본값이다(UE GetExecutionRuntimeDataType — Docs/Design/StateTree
    // 10.8절). instance data는 상태를 나가면 없어지지만 이 값은 Start에서 Stop까지 산다. 예: 이
    // 실행에서 돈 횟수, 마지막으로 쓴 시각. 모든 종류의 노드가 가질 수 있다. binding이 닿지
    // 않으므로 property ref나 delegate 멤버가 있으면 컴파일 Error다. 나머지 규칙은
    // InstanceDefaults와 같다.
    //
    // 사용 예:
    //   StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept override {
    //       return StateTreeInstanceDefaults::Of(runtime);
    //   }
    virtual StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept {
        return StateTreeInstanceDefaults{};
    }

    // 노드 id다(UE ID — binding 원천 id·이름 표). 에셋 안에서 비지 않고 겹치지 않아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Node") Guid id;
    // 노드 이름이다(UE Name — 비면 클래스 도구 이름).
    ROCKS_PROPERTY(Edit, Category = "Node") Name name;
};

} // namespace rocks
