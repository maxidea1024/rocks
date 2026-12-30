#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class BehaviorTreeComponent;
class BehaviorTreeTemplate;
class BtRuntimeComposite;

// 실행 노드 종류다(에셋 노드 종류와 같다 — template 만들기가 맞는지 본다).
enum class BtRuntimeNodeKind : uint8 {
    Composite,
    Task,
    Decorator,
    Service
};

// behavior tree 실행 노드 기반이다(UE UBTNode의 동작 몫 — Docs/Design/AiRuntime 3.5절, AID12).
// 에셋 노드의 CreateRuntimeNode가 만들고 template이 가진다. 만든 뒤 바뀌지 않으며 const로만
// 부른다(UE 비-instance 노드). component마다의 상태는 node memory(MemoryOffset 위치의 byte
// 블록)에 둔다.
//
// 사용 예(memory를 쓰는 task):
//   class WaitRuntime final : public BtRuntimeTask {
//       usize InstanceMemorySize() const noexcept override {
//           return BtNodeMemory<WaitMemory>::Size;
//       }
//       usize InstanceMemoryAlignment() const noexcept override {
//           return BtNodeMemory<WaitMemory>::Alignment;
//       }
//       void InitializeMemory(BehaviorTreeComponent&, uint8* memory,
//                             BtMemoryInit reason) const noexcept override {
//           BtNodeMemory<WaitMemory>::Initialize(memory, reason);
//       }
//   };
//
// 스레드: 불변이라 어느 스레드에서나 읽는다. 실행 함수는 실행기(component) 스레드에서 부른다.
class ROCKS_AI_API BtRuntimeNode {
public:
    BtRuntimeNode(const BtRuntimeNode&) = delete;
    BtRuntimeNode& operator=(const BtRuntimeNode&) = delete;
    virtual ~BtRuntimeNode() noexcept;

    BtRuntimeNodeKind Kind() const noexcept {
        return kind_;
    }

    // 실행 순번이다(template 노드 배열 번호 — UE GetExecutionIndex).
    BtExecutionIndex ExecutionIndex() const noexcept {
        return executionIndex_;
    }

    // 트리 깊이다(뿌리 0 — 보조 노드는 부모 composite 깊이, UE GetTreeDepth).
    uint8 TreeDepth() const noexcept {
        return treeDepth_;
    }

    // 부모 composite 실행 순번이다(뿌리는 InvalidBtExecutionIndex — UE GetParentNode). 보조
    // 노드는 그 가지를 가진 composite다(주입 decorator는 부모 트리의 composite).
    BtExecutionIndex Parent() const noexcept {
        return parent_;
    }

    // instance memory 위치(byte, instance memory 블록 시작부터)다(UE GetMemoryOffset).
    uint32 MemoryOffset() const noexcept {
        return memoryOffset_;
    }

    // special memory 위치다(UE GetSpecialNodeMemory — SpecialMemorySize가 0이면 MemoryOffset과
    // 같다).
    uint32 SpecialMemoryOffset() const noexcept {
        return specialMemoryOffset_;
    }

    // instance memory 위치에서 special memory 위치를 구한다(UE GetSpecialNodeMemory).
    uint8* SpecialMemoryFrom(uint8* memory) const noexcept {
        return memory - (memoryOffset_ - specialMemoryOffset_);
    }

    // 이 노드를 가진 template이다(만들기 뒤 늘 있다 — UE GetTreeAsset).
    const BehaviorTreeTemplate& OwnerTemplate() const noexcept {
        return *ownerTemplate_;
    }

    // 부모 composite다(뿌리는 null — UE GetParentNode).
    const BtRuntimeComposite* ParentNode() const noexcept;

    // 노드 이름이다(에셋 nodeName, 비면 클래스 이름 — UE GetNodeName).
    StringView NodeName() const noexcept {
        return nodeName_;
    }

    // 에셋 노드 클래스다(설명·디버깅).
    TypeId NodeType() const noexcept {
        return nodeType_;
    }

    // 에셋 노드 클래스 이름이다.
    StringView NodeTypeName() const noexcept {
        return nodeTypeName_;
    }

    // node memory 형식이다(UE GetInstanceMemorySize — 정렬은 2의 거듭제곱).
    virtual usize InstanceMemorySize() const noexcept {
        return 0;
    }

    virtual usize InstanceMemoryAlignment() const noexcept {
        return 1;
    }

    // 기반 클래스가 쓰는 special memory다(UE GetSpecialMemorySize — 3.5절).
    virtual usize SpecialMemorySize() const noexcept {
        return 0;
    }

    virtual usize SpecialMemoryAlignment() const noexcept {
        return 1;
    }

    // node memory를 제자리 생성·소멸한다(UE InitializeMemory·CleanupMemory — 기본은 할 일 없음).
    virtual void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                  BtMemoryInit reason) const noexcept {
        (void)owner;
        (void)memory;
        (void)reason;
    }

    virtual void CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                               BtMemoryClear reason) const noexcept {
        (void)owner;
        (void)memory;
        (void)reason;
    }

    // 설정 설명을 out 끝에 붙인다(UE GetStaticDescription — 기본은 클래스 이름). 오류: 할당 실패.
    virtual Result<void> StaticDescription(String& out) const noexcept;

    // 실행 값 설명을 out 끝에 붙인다(UE DescribeRuntimeValues — 기본은 없음). 오류: 할당 실패.
    virtual Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                               const uint8* memory, String& out) const noexcept {
        (void)owner;
        (void)memory;
        (void)out;
        return Result<void>::Success();
    }

protected:
    explicit BtRuntimeNode(BtRuntimeNodeKind kind) noexcept : kind_(kind) {
    }

private:
    // template 만들기가 순번·위치·이름을
    // 채운다(Private/BehaviorTree/BehaviorTreeTemplateBuild.cpp).
    friend class BehaviorTreeTemplateBuilder;

    const BehaviorTreeTemplate* ownerTemplate_ = nullptr;
    StringView nodeName_;
    StringView nodeTypeName_;
    TypeId nodeType_;
    uint32 memoryOffset_ = 0;
    uint32 specialMemoryOffset_ = 0;
    BtExecutionIndex executionIndex_ = InvalidBtExecutionIndex;
    BtExecutionIndex parent_ = InvalidBtExecutionIndex;
    uint8 treeDepth_ = 0;
    BtRuntimeNodeKind kind_;
};

} // namespace rocks
