#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/BtDecoratorLogic.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeChild.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// behavior tree 하나의 불변 실행 사본이다(UE LoadTree가 만든 template — Docs/Design/AiRuntime
// 3.6절). 실행 노드를 실행 순번 순으로 가진다(뿌리 = 0번). 에셋 객체를 가리키지 않으므로 lease와
// 수명이 무관하다. BehaviorTreeTemplateSet 안에서만 산다.
//
// 사용 예:
//   const BehaviorTreeTemplate& tree = set->Template(0);
//   for (usize index = 0; index < tree.NodeCount(); ++index) { tree.Node(index)->NodeName(); }
//
// 스레드: 불변이라 어느 스레드에서나 읽는다.
class ROCKS_AI_API BehaviorTreeTemplate {
public:
    explicit BehaviorTreeTemplate(Allocator& allocator) noexcept
        : nodes_(allocator), children_(allocator), auxiliaries_(allocator), operations_(allocator),
          text_(allocator), assetName_(allocator) {
    }

    BehaviorTreeTemplate(const BehaviorTreeTemplate&) = delete;
    BehaviorTreeTemplate& operator=(const BehaviorTreeTemplate&) = delete;

    // 실행할 수 있는지다(뿌리가 있다 — 3.7절 5).
    bool IsRunnable() const noexcept {
        return !nodes_.IsEmpty();
    }

    usize NodeCount() const noexcept {
        return nodes_.Size();
    }

    // 실행 순번의 노드다(범위 밖은 null).
    const BtRuntimeNode* Node(usize executionIndex) const noexcept {
        return executionIndex < nodes_.Size() ? nodes_[executionIndex].Get() : nullptr;
    }

    // 뿌리 composite다(실행할 수 없으면 null).
    const BtRuntimeComposite* Root() const noexcept {
        return nodes_.IsEmpty() ? nullptr : static_cast<const BtRuntimeComposite*>(nodes_[0].Get());
    }

    // 실행 instance 하나의 node memory 크기·정렬(byte)이다(3.7절 7).
    uint32 InstanceMemorySize() const noexcept {
        return memorySize_;
    }

    usize InstanceMemoryAlignment() const noexcept {
        return memoryAlignment_;
    }

    // 트리 blackboard 사본이다(트리에 blackboard가 없으면 null).
    const SharedPtr<const BlackboardLayout>& Blackboard() const noexcept {
        return blackboard_;
    }

    // 뿌리 노드의 decorator 수다(UE RootDecorators.Num() — 빈 참조 포함). 이 decorator는 이
    // template 안에 없다: 정적 하위 트리는 부모 가지에 주입하고, 동적 하위 트리는 무시한다(6.3절).
    uint32 RootDecoratorCount() const noexcept {
        return rootDecoratorCount_;
    }

    // 트리 에셋 handle이다(같은 트리 판정 — BlackboardLayout::Asset과 같은 뜻).
    ObjectHandle Asset() const noexcept {
        return asset_;
    }

    // 트리 에셋 이름이다(설명·로그 — 이름 없는 에셋은 "(unnamed behavior tree)").
    StringView AssetName() const noexcept {
        return assetName_.View();
    }

private:
    friend class BehaviorTreeTemplateBuilder;

    Array<UniquePtr<BtRuntimeNode>> nodes_;
    // composite 실행 노드의 가지·보조 노드 순번·논리 연산이 가리키는 배열이다.
    Array<BtRuntimeChild> children_;
    Array<BtExecutionIndex> auxiliaries_;
    Array<BtDecoratorLogic> operations_;
    // 노드 이름·클래스 이름 글자다(노드의 StringView가 가리킨다).
    String text_;
    SharedPtr<const BlackboardLayout> blackboard_;
    ObjectHandle asset_;
    String assetName_;
    uint32 memorySize_ = 0;
    uint32 rootDecoratorCount_ = 0;
    usize memoryAlignment_ = 1;
};

} // namespace rocks
