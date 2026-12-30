#pragma once

#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>

// 문서에서 다른 그래프를 부르는 노드들이다(Docs/Design/AnimationGraph 23.7절). 편집기의 Preview
// Parameters가 부르는 그래프의 파라미터를 묶어 보인다.
namespace rocks {

class AnimationDocumentNodeRegistry;

// Call Graph나 Layer 노드 하나다.
struct AnimationGraphCallNode {
    explicit AnimationGraphCallNode(Allocator& allocator) noexcept
        : name(allocator), pins(allocator) {
    }

    AnimationGraphMemberNode place;
    // 경로에 쓰는 이름이다. 비어 있을 수 있다.
    String name;
    // 부르는 그래프다. 고르지 않았으면 null이다. Layer면 기본 그래프다.
    AssetId graph;
    // 핀으로 낸 파라미터다. 적힌 순서이고, 불린 그래프에 없는 것도 있을 수 있다.
    Array<Name> pins;
    // 그래프의 결과가 이 노드를 쓰는지다. 거짓이면 프로그램에 들지 않는다. 컴파일러와 같은 규칙으로
    // 선, 저장한 자세, 하위 그래프를 따라간다.
    bool isUsed = false;
    // 게임이 실행 중에 그래프를 바꿀 수 있는 Layer 노드인지다. 거짓이면 Call Graph다.
    bool isLayer = false;
};

// document의 부르는 노드를 out에 모은다. 하위 그래프의 것도 넣고, 결과에 이어지지 않은 것도
// 넣는다. 이름순이고, 이름이 같으면 노드 id 순이다. 옛 버전의 노드는 새 버전으로 옮겨 읽고, 읽을
// 수 없는 노드는 뺀다. 컴파일이 진단한다. out은 먼저 비운다.
//
// 사용 예:
//   Array<AnimationGraphCallNode> calls(allocator);
//   if (auto read = CollectAnimationCallNodes(graph.document, nodes, allocator, calls); !read) {
//       return read;
//   }
//   for (const AnimationGraphCallNode& call : calls) { ... call.name.View(), call.graph ... }
//
// 오류: 할당 실패. 그때 out은 비어 있다.
// 스레드: 문서의 소유 스레드.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
CollectAnimationCallNodes(const nodegraph::GraphDocument& document,
                          const AnimationDocumentNodeRegistry& nodes, Allocator& allocator,
                          Array<AnimationGraphCallNode>& out) noexcept;

} // namespace rocks
