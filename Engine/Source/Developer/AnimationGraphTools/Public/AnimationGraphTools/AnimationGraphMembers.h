#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

// 문서의 멤버 목록이다(Docs/Design/AnimationGraph 24.7절). 편집기의 Members 탭이 보인다. 파라미터는
// 문서가 아니라 AnimationGraph::parameters에 있어 여기 없다.
namespace rocks {

class AnimationGraphCatalog;

// 그래프 하나다.
struct AnimationGraphMemberGraph {
    // 주 그래프의 parent다.
    static constexpr uint32 NoParent = NumericLimits<uint32>::Max();

    Guid graph;
    // 이 그래프를 가진 노드다. 주 그래프면 빈 id다. 노드는 parent의 그래프에 있다.
    Guid owner;
    // AnimationGraphMemberList::graphs의 번호다. 늘 자기보다 앞이다.
    uint32 parent = NoParent;
};

// 노드 하나의 자리다.
struct AnimationGraphMemberNode {
    Guid graph;
    Guid node;
};

// 이름이 있는 노드다.
struct AnimationGraphNamedNode {
    explicit AnimationGraphNamedNode(Allocator& allocator) noexcept : name(allocator) {
    }

    AnimationGraphMemberNode place;
    // 비어 있을 수 있다. 이름을 주거나 지울 수 있게 목록에 둔다.
    String name;
};

struct AnimationGraphMemberList {
    explicit AnimationGraphMemberList(Allocator& allocator) noexcept
        : graphs(allocator), inputPoses(allocator), layers(allocator) {
    }

    // 주 그래프가 처음이고, 깊이가 얕은 것이 앞이다. 한 그래프의 하위 그래프는 주인 노드의 차례고,
    // 한 노드가 가진 것은 역할의 차례다. 주 그래프에서 닿지 않는 그래프는 없다.
    Array<AnimationGraphMemberGraph> graphs;
    // 이름순이다. 이름이 같으면 노드 id 순이다.
    Array<AnimationGraphNamedNode> inputPoses;
    Array<AnimationGraphNamedNode> layers;
};

// document의 멤버를 out에 모은다. out은 먼저 비운다. 이름을 읽을 수 없는 노드는 뺀다. 컴파일이
// 진단한다. 글은 복사하므로 문서가 바뀐 뒤에도 읽을 수 있다.
//
// 사용 예:
//   AnimationGraphMemberList members(allocator);
//   if (auto read = CollectAnimationGraphMembers(document, catalog, allocator, members); !read) {
//       return read;
//   }
//   for (const AnimationGraphNamedNode& input : members.inputPoses) { ... input.name.View() ... }
//
// 오류: 할당 실패. 그때 out은 비어 있다.
// 스레드: 문서의 소유 스레드.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
CollectAnimationGraphMembers(const nodegraph::GraphDocument& document,
                             const AnimationGraphCatalog& catalog, Allocator& allocator,
                             AnimationGraphMemberList& out) noexcept;

// 파라미터 name을 읽는 노드를 out에 모은다. 하위 그래프의 것도 넣고, 결과에 이어지지 않은 것도
// 넣는다. 노드의 타입이 파라미터와 다른 것도 넣는다. 문서의 차례다. out은 먼저 비운다. name이
// 비었거나 "None"이면 out이 비어 있다.
//
// 오류: 할당 실패.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void> CollectAnimationParameterReaders(
    const nodegraph::GraphDocument& document, const AnimationGraphCatalog& catalog, StringView name,
    Allocator& allocator, Array<AnimationGraphMemberNode>& out) noexcept;

} // namespace rocks
