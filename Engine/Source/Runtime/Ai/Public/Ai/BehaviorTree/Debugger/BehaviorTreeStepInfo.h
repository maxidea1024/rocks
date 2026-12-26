#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BehaviorTreeTemplate;

// 단계가 가리키는 노드 하나의 이름이다.
struct BehaviorTreeStepNode {
    explicit BehaviorTreeStepNode(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    // 부모 composite다. 뿌리는 InvalidBtExecutionIndex다.
    BtExecutionIndex parent = InvalidBtExecutionIndex;
    BtRuntimeNodeKind kind = BtRuntimeNodeKind::Composite;
};

// 단계가 가리키는 트리의 이름과 노드다(Docs/Design/AiRuntime 17.1절). template의 사본이라 에셋이나
// 모듈이 사라져도 읽을 수 있다.
struct ROCKS_AI_API BehaviorTreeStepInfo {
    explicit BehaviorTreeStepInfo(Allocator& allocator) noexcept
        : assetName(allocator), nodes(allocator) {
    }

    // tree의 사본을 만든다. 오류: 할당 실패.
    static Result<SharedPtr<const BehaviorTreeStepInfo>> Make(const BehaviorTreeTemplate& tree,
                                                              Allocator& allocator) noexcept;

    // 노드의 이름이다. 순번이 범위 밖이면 비었다.
    StringView NodeName(BtExecutionIndex node) const noexcept {
        return node < nodes.Size() ? nodes[node].name.View() : StringView();
    }

    // 트리 에셋이다.
    ObjectHandle asset;
    String assetName;
    // 실행 순번 순이다.
    Array<BehaviorTreeStepNode> nodes;
};

} // namespace rocks
