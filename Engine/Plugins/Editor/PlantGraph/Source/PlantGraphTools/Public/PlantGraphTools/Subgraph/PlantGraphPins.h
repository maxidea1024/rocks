#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Subgraph/PlantSubgraphPin.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>

namespace rocks::plant {

// 식물 그래프를 다른 그래프에 넣을 때의 핀이다(Docs/Design/Foliage 21.10절).
struct PlantGraphPins {
    explicit PlantGraphPins(Allocator& allocator) noexcept : inputs(allocator), outputs(allocator) {
    }

    // sortPriority, 이름, Guid의 차례다.
    Array<PlantSubgraphPin> inputs;
    Array<PlantSubgraphPin> outputs;
    // 접은 노드 안에 Graph Input이나 Graph Output이 있는지다. 그것은 핀이 되지 못한다.
    bool hasCollapsedPins = false;
};

// document의 주 그래프에 있는 Graph Input과 Graph Output을 out에 적는다. out은 빈 값이다.
//
// 사용 예(편집기가 Subgraph 노드의 설정에 적기):
//   PlantGraphPins pins(allocator);
//   if (auto listed = ListPlantGraphPins(nodes, objects, access, graph.document, pins); listed) {
//       ... settings.inputs = Move(pins.inputs) ...
//   }
//
// 오류: 읽을 수 없는 설정 InvalidArgument 등, 할당 실패. 스레드: objects의 소유 스레드에서 부른다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> ListPlantGraphPins(const PlantGraphNodeRegistry& nodes,
                                                          ObjectRegistry& objects,
                                                          const ObjectAccessContext& access,
                                                          const nodegraph::GraphDocument& document,
                                                          PlantGraphPins& out) noexcept;

// 두 목록의 Guid와 형식이 차례와 상관없이 같은지다. 이름은 보지 않는다.
ROCKS_PLANTGRAPHTOOLS_API bool AreSamePlantPins(const Array<PlantSubgraphPin>& left,
                                                const Array<PlantSubgraphPin>& right) noexcept;

} // namespace rocks::plant
