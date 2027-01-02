#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Subgraph/PlantPinType.h>

namespace rocks::plant {

// Subgraph 노드의 핀 하나다(Docs/Design/Foliage 21.10절). 안쪽 그래프의 Graph Input이나 Graph
// Output 노드에서 옮겨 적는다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantSubgraphPin {
    ROCKS_GENERATED_BODY()

    explicit PlantSubgraphPin(Allocator& allocator) noexcept : name(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantSubgraphPin& other) noexcept;

    // 안쪽 노드의 Guid다. 이름을 바꿔도 연결이 남는다.
    ROCKS_PROPERTY() Guid id;
    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() PlantPinType type = PlantPinType::Skeleton;
};

} // namespace rocks::plant
