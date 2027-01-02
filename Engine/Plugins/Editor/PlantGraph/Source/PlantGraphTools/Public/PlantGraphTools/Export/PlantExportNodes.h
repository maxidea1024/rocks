#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>

// 그래프의 Export 노드를 찾는다(Docs/Design/Foliage 19.2절).
namespace rocks::plant {

struct PlantExportNode {
    explicit PlantExportNode(Allocator& allocator) noexcept : settings(allocator) {
    }

    Guid node{};
    PlantExportSettings settings;
    // 설정을 읽지 못한 까닭이다. None이 아니면 settings를 쓰지 않는다.
    ErrorCode error = ErrorCode::None;
};

// 접힌 노드 안의 것까지 문서의 차례로 out 끝에 더한다.
//
// 사용 예:
//   Array<PlantExportNode> exports(allocator);
//   auto listed = ListPlantExports(nodes, registry, registry.OwnerAccess(), document, exports);
//
// 오류: 할당 실패. 스레드: objects의 소유 스레드다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> ListPlantExports(const PlantGraphNodeRegistry& nodes,
                                                        ObjectRegistry& objects,
                                                        const ObjectAccessContext& access,
                                                        const nodegraph::GraphDocument& document,
                                                        Array<PlantExportNode>& out) noexcept;

} // namespace rocks::plant
