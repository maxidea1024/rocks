#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>

// 펼친 Subgraph의 노드가 원래 어디의 것인지와, 펼치지 못한 Subgraph의 까닭이다(Docs/Design/Foliage
// 21.10절). 계산의 문제를 사람이 아는 노드의 것으로 바꿀 때 쓴다.
//
// 사용 예:
//   for (PlantGraphProblem& problem : problems) { origins.Explain(problem); }
namespace rocks::plant {

class PlantNodeOrigins {
public:
    struct Entry {
        // 펼친 문서의 Guid다.
        Guid node{};
        // 보는 그래프에 있는 Subgraph 노드와 그 노드가 든 그래프다. 겹쳐 넣었으면 가장 바깥의
        // 것이다.
        Guid rootNode{};
        Guid rootGraph{};
        // 노드가 든 식물 그래프와 그 안의 노드다. 경계를 나타내려고 더한 노드면 insideNode가 0이다.
        AssetId asset{};
        Guid insideNode{};
        Guid insideGraph{};
    };

    // 펼치지 못한 Subgraph다. node는 펼친 문서의 Guid다.
    struct Unopened {
        Guid node{};
        PlantGraphProblemKind kind = PlantGraphProblemKind::None;
        ErrorCode error = ErrorCode::None;
    };

    explicit PlantNodeOrigins(Allocator& allocator) noexcept
        : entries_(allocator), unopened_(allocator) {
    }

    Result<void> Add(const Entry& entry) noexcept {
        return entries_.TryPushBack(entry);
    }

    Result<void> Add(const Unopened& unopened) noexcept {
        return unopened_.TryPushBack(unopened);
    }

    // node가 펼친 Subgraph에서 온 것이면 그 자리다. 아니면 null이다.
    ROCKS_PLANTGRAPHTOOLS_API const Entry* Find(const Guid& node) const noexcept;

    // 안쪽 노드의 문제면 node와 graph를 보는 그래프의 Subgraph 노드로 바꾸고 안쪽의 자리를
    // inside에 적는다. 펼치지 못한 Subgraph의 UnknownNode는 그 까닭으로 바꾼다. 그 밖은 그대로
    // 둔다.
    ROCKS_PLANTGRAPHTOOLS_API void Explain(PlantGraphProblem& problem) const noexcept;

private:
    Array<Entry> entries_;
    Array<Unopened> unopened_;
};

} // namespace rocks::plant
