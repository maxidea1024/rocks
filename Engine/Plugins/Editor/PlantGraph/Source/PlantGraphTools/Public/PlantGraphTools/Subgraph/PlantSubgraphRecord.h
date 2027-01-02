#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.h>

// Subgraph에 쓰는 노드의 설정을 읽고 쓴다(Docs/Design/Foliage 21.10절). 편집기가 핀과 값의 목록을
// 고칠 때 쓴다.
//
// 사용 예:
//   PlantSubgraphSettings settings(allocator);
//   if (auto read = LoadPlantSubgraph(objects, access, node, settings); !read) { return read; }
//   settings.overrides.Clear();
//   Array<uint8> record(allocator);
//   if (auto saved = SavePlantSubgraph(objects, access, settings, record); !saved) { ... }
//   ... commands.SetNodeProperties(graph, node.id, record.View()) ...
//
// 스레드: objects의 소유 스레드에서 부른다.
namespace rocks::plant {

// node는 Subgraph 노드다. 오류: 읽을 수 없는 설정 InvalidArgument 등, 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void> LoadPlantSubgraph(ObjectRegistry& objects,
                                                         const ObjectAccessContext& access,
                                                         const nodegraph::GraphNode& node,
                                                         PlantSubgraphSettings& out) noexcept;

// node는 Graph Input이나 Graph Output 노드다. 오류는 LoadPlantSubgraph와 같다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> LoadPlantGraphPin(ObjectRegistry& objects,
                                                         const ObjectAccessContext& access,
                                                         const nodegraph::GraphNode& node,
                                                         PlantGraphPinSettings& out) noexcept;

// settings를 노드에 쓸 Record로 out에 적는다. 오류: 할당 실패, 저장의 오류.
ROCKS_PLANTGRAPHTOOLS_API Result<void> SavePlantSubgraph(ObjectRegistry& objects,
                                                         const ObjectAccessContext& access,
                                                         const PlantSubgraphSettings& settings,
                                                         Array<uint8>& out) noexcept;

} // namespace rocks::plant
