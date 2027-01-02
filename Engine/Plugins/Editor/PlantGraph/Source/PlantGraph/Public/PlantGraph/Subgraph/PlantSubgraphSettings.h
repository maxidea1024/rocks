#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Parameters/PlantParameterOverride.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraph/Subgraph/PlantSubgraphPin.h>

namespace rocks::plant {

// Subgraph 노드의 설정이다(Docs/Design/Foliage 21.10절 — UE UPVSubgraphSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantSubgraphSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantSubgraphSettings(Allocator& allocator) noexcept
        : graph(allocator), overrides(allocator), inputs(allocator), outputs(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantSubgraphSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 늘 성공한다.
    static Result<void> Validate(const PlantSubgraphSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Subgraph",
                   Help = "The plant graph that runs inside this node. Its Graph Input and Graph "
                          "Output nodes are the pins of this node.")
    SoftObjectRef<PlantGraph> graph;
    // 그래프가 밖으로 낸 값 가운데 이 노드에서 바꾼 것이다.
    ROCKS_PROPERTY(Edit, Category = "Parameters", FixedSize)
    Array<PlantParameterOverride> overrides;
    // graph에서 옮겨 적은 핀이다. 보이는 차례다.
    ROCKS_PROPERTY() Array<PlantSubgraphPin> inputs;
    ROCKS_PROPERTY() Array<PlantSubgraphPin> outputs;
};

} // namespace rocks::plant
