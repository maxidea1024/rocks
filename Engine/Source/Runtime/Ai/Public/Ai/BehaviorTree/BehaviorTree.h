#pragma once

#include <Ai/BehaviorTree/BtCompositeNode.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <AssetRuntime/Package.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// behavior tree 에셋이다(UE UBehaviorTree — Docs/Design/AiRuntime 3.3절). 노드는 이 에셋의 하위
// 객체다. 실행기는 이 객체를 쥐지 않고 BuildBehaviorTreeTemplates가 만든 template 묶음을 쓴다.
// root decorator(UE RootDecorators·RootDecoratorOps)는 뿌리 composite의 decorators·
// decoratorOps다 — 트리를 하위 트리로 쓸 때 부모 가지에 주입되고, 직접 실행하면 무시한다(UE).
//
// 사용 예(코드로 만들기):
//   auto tree = registry.NewObject<BehaviorTree>(access, TypeIdOf<BehaviorTree>(), package, "");
//   auto root = registry.NewObject<BtSelector>(access, TypeIdOf<BtSelector>(),
//                                              tree.Value().Handle(), "Root");
//   // 쓰기 Borrow 안에서 registry.SetReference(access, tree, data.rootNode, root).
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_AI_API BehaviorTree final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit BehaviorTree(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 뿌리 composite다(UE RootNode — 비면 실행할 수 없는 트리).
    ROCKS_PROPERTY(Edit, Category = "BehaviorTree") ObjectRef<BtCompositeNode> rootNode;
    // 트리가 쓰는 blackboard다(UE BlackboardAsset — 다른 패키지면 Hard 의존).
    ROCKS_PROPERTY(Edit, Category = "BehaviorTree") ObjectRef<BlackboardData> blackboardAsset;
};

} // namespace rocks
