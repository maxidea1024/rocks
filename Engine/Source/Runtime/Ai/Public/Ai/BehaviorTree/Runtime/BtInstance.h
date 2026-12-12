#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtMemoryBlock.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>

namespace rocks {

class BehaviorTreeTemplate;
class BtRuntimeAuxiliary;
class BtRuntimeComposite;
class BtRuntimeNode;
struct BtSearchData;

// instance stack의 실행 instance 하나다(UE FBehaviorTreeInstance — Docs/Design/AiRuntime 4.2절).
// template 하나를 돌리는 상태(활성 노드·활성 보조 노드·node memory)다.
//
// 스레드: component(World 게임 스레드) 전용이다.
struct ROCKS_AI_API BtInstance {
    explicit BtInstance(Allocator& allocator) noexcept : activeAuxNodes(allocator) {
    }

    BtInstance(BtInstance&&) noexcept = default;
    BtInstance& operator=(BtInstance&&) noexcept = default;

    // 활성 노드가 그 실행 순번의 실행 중 task이거나 활성 보조 노드인지다(UE HasActiveNode — 병렬
    // task는 AI2c).
    bool HasActiveNode(BtExecutionIndex executionIndex) const noexcept;

    // 이 instance의 Add 대기를 지우고 활성 보조 노드마다 Remove를 넣는다(UE DeactivateNodes).
    void DeactivateNodes(BtSearchData& search, uint16 instanceIndex) const noexcept;

    // 활성 보조 노드 목록이다(UE ActiveAuxNodes — 순회 중 바꾸지 않는다).
    Span<const BtRuntimeAuxiliary* const> ActiveAuxNodes() const noexcept {
        return activeAuxNodes.View();
    }

    bool IsAuxNodeActive(const BtRuntimeAuxiliary& node) const noexcept;

    // 목록에 넣고 뺀다(용량은 push 때 template 보조 노드 수만큼 잡는다 — 4.11절).
    void AddToActiveAuxNodes(const BtRuntimeAuxiliary& node) noexcept;
    void RemoveFromActiveAuxNodes(const BtRuntimeAuxiliary& node) noexcept;

    void ResetActiveAuxNodes() noexcept {
        activeAuxNodes.Clear();
    }

    // node의 instance memory·special memory다.
    uint8* NodeMemory(const BtRuntimeNode& node) const noexcept;
    uint8* SpecialMemory(const BtRuntimeNode& node) const noexcept;

    const BehaviorTreeTemplate* tree = nullptr;
    const BtRuntimeComposite* rootNode = nullptr;
    // 활성 노드다(없으면 null — 처음·반복 시작).
    const BtRuntimeNode* activeNode = nullptr;
    BtActiveNode activeNodeType = BtActiveNode::Composite;
    Array<const BtRuntimeAuxiliary*> activeAuxNodes;
    BtMemoryBlock instanceMemory;
    // BtInstanceId 기록 번호다.
    uint16 instanceIdIndex = 0;
    // 보조 노드 목록 순회 중이다(순회 중 변경 검사 — 계약 위반).
    bool iteratingAuxNodes = false;
};

} // namespace rocks
