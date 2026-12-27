#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::nodegraph::detail {

// 주인 하나와 그 하위 그래프 하나다.
struct GraphOwnerLink {
    Guid owner;
    GraphRole role = GraphRole::Main;
    uint32 domainRole = 0;
    // 하위 그래프의 문서 안 순번이다.
    uint32 graph = 0;
};

// 문서 전체의 주인 관계를 한 번 훑어 만든 표다(Docs/Design/NodeGraph 10.2절 — GI16·GI17 검사).
// 그래프마다 모든 그래프를 훑지 않게 한다. 문서가 바뀌면 다시 만든다.
class GraphOwnerTable {
public:
    explicit GraphOwnerTable(Allocator& allocator) noexcept;

    // 오류: 할당 실패.
    Result<void> Build(const GraphDocument& document) noexcept;

    // owner가 가진 하위 그래프다. (역할, 도메인 역할) 순이다.
    Span<const GraphOwnerLink> OwnedBy(const Guid& owner) const noexcept;

    // 주인 노드가 있는 그래프의 순번이다. 주인이 없거나 문서에 없으면 IndexNone이다.
    usize ParentOf(usize graph) const noexcept;

    // 주인 노드다. ParentOf가 IndexNone이면 nullptr이다.
    const GraphNode* OwnerNode(usize graph) const noexcept;

    // 주인을 따라 올라가면 주인이 없는(또는 문서에 없는) 그래프에서 끝나는지다. 거짓이면 순환이다.
    bool EndsAtRoot(usize graph) const noexcept;

private:
    struct Parent {
        uint32 graph = 0;
        uint32 node = 0;
        bool found = false;
        bool rooted = false;
    };

    Result<void> MarkRooted() noexcept;

    const GraphDocument* document_ = nullptr;
    Array<GraphOwnerLink> links_;
    Array<Parent> parents_;
};

} // namespace rocks::nodegraph::detail
