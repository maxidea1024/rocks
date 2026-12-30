#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

class BtBuildContext;
class BtCompositeNode;
class BtDecorator;
class BtRuntimeNode;
class BtService;
class BtTaskNode;

// behavior tree 에셋 노드 기반이다(UE UBTNode의 설정 몫 — Docs/Design/AiRuntime 3.2절, AID12).
// 설정 필드와 참조를 가진 리플렉션 객체이고 BehaviorTree 에셋의 하위 객체다. 동작은 template
// 만들기가 CreateRuntimeNode로 만든 실행 노드(BtRuntimeNode)가 가진다.
//
// 사용 예(새 task 노드):
//   ROCKS_CLASS()
//   class MyWait final : public BtTaskNode {
//       ...
//       // 본문: return context.MakeNode<MyWaitRuntime>(waitTime);
//       Result<UniquePtr<BtRuntimeNode>>
//       CreateRuntimeNode(BtBuildContext& context) const noexcept override;
//       ROCKS_PROPERTY(Edit, Category = "Wait") float waitTime = 5.0f;
//   };
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtNode : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit BtNode(Allocator& allocator) noexcept : nodeName(allocator) {
    }

    // 실행 노드를 만든다(UE InitializeFromAsset 몫 포함 — 3.7절 4). context.NodeAllocator()로
    // 만들고, 노드 종류(composite·task·decorator·service)는 에셋 노드 종류와 같아야 한다. 순번·
    // 부모·깊이와 기반 클래스 필드(decorator 반전·중단 모드, service 간격…)는 만들기가 채운다.
    // 오류: 설정 오류 InvalidArgument, 할당 실패(만들기가 그 오류로 실패한다).
    virtual Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept = 0;

    // 노드 종류 조회다(template 만들기가 쓴다 — 기반 클래스가 자기를 돌려준다).
    virtual const BtCompositeNode* AsComposite() const noexcept {
        return nullptr;
    }

    virtual const BtTaskNode* AsTask() const noexcept {
        return nullptr;
    }

    virtual const BtDecorator* AsDecorator() const noexcept {
        return nullptr;
    }

    virtual const BtService* AsService() const noexcept {
        return nullptr;
    }

    // 노드 이름이다(UE NodeName — 비면 설명·로그는 클래스 이름).
    ROCKS_PROPERTY(Edit, Category = "Description") String nodeName;
};

} // namespace rocks
