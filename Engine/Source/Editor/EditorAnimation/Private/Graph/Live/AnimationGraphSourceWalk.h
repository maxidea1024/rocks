#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

// 선을 거슬러 올라가 자세나 값을 내는 노드를 찾는다(Docs/Design/AnimationGraph 26.2, 26.4절).
// 재경유 점과 접은 그래프의 노드와 입출구를 지난다. 문서를 읽는 동안만 쓴다.
//
// 사용 예:
//   AnimationGraphSourceWalk walk(allocator);
//   if (walk.Build(view)) {
//       const AnimationGraphSourceWalk::End end = walk.Follow(graph, edge);
//       if (end.node != nullptr) { ... end.node->id, end.pin ... }
//   }
class AnimationGraphSourceWalk final {
public:
    // 거슬러 올라간 끝이다.
    struct End {
        // 자세나 값을 내는 노드와 그 출력 핀이다. 끝에 아무것도 이어지지 않았으면 null이다.
        const nodegraph::GraphNode* node = nullptr;
        Name pin;
        // 문서가 깨져 고리가 있다. 그때 node는 null이다.
        bool isLoop = false;
    };

    explicit AnimationGraphSourceWalk(Allocator& allocator) noexcept
        : collapsed_(allocator), byOwner_(allocator) {
    }

    AnimationGraphSourceWalk(const AnimationGraphSourceWalk&) = delete;
    AnimationGraphSourceWalk& operator=(const AnimationGraphSourceWalk&) = delete;

    // 문서의 접은 그래프들을 적는다. view는 마지막 Follow까지 산다. 한 번만 부른다. 오류: 할당
    // 실패.
    Result<void> Build(const nodegraph::GraphReadView& view) noexcept;

    // graph의 edge로 들어오는 것의 끝이다. Build가 성공한 뒤에 부른다.
    End Follow(const nodegraph::Graph& graph, const nodegraph::GraphEdge& edge) const noexcept;

    // node의 pin으로 들어오는 선이다. 없으면 null이다.
    static const nodegraph::GraphEdge* FindInto(const nodegraph::GraphReadView& view,
                                                const nodegraph::Graph& graph, Guid node,
                                                Name pin) noexcept;

private:
    // 접은 그래프 하나다. 문서가 깨졌으면 null이나 빈 id가 있다.
    struct Collapsed {
        const nodegraph::Graph* inside = nullptr;
        const nodegraph::Graph* outside = nullptr;
        Guid output;
    };

    const nodegraph::GraphReadView* view_ = nullptr;
    Array<Collapsed> collapsed_;
    // 접은 그래프의 노드로 collapsed_의 번호를 찾는다.
    HashMap<Guid, uint32> byOwner_;
    usize nodeCount_ = 0;
};

} // namespace rocks::editor
