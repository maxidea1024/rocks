#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>

// Export 노드가 쓰는 Bark Sheet 노드를 찾는다(Docs/Design/Foliage 20.7절).
namespace rocks::plant {

struct PlantBarkSheetNode {
    explicit PlantBarkSheetNode(Allocator& allocator) noexcept : settings(allocator) {
    }

    Guid node{};
    PlantBarkSheetSettings settings;
    // 설정을 읽지 못한 까닭이다. None이 아니면 settings를 쓰지 않는다.
    ErrorCode error = ErrorCode::None;
};

// target을 계산하는 데 쓰는 시트를 out 끝에 더한다. 접힌 노드와 재경유를 지난다. 닫힌 핀에 이은
// 것은 들지 않는다.
//
// 문서에 문제가 있으면 찾은 것까지만 더한다. 문제는 PlantGraphPlan::Build가 알린다.
//
// 오류: 할당 실패. 스레드: objects의 소유 스레드다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
ListPlantBarkSheets(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                    const ObjectAccessContext& access, const nodegraph::GraphDocument& document,
                    const Guid& target, Array<PlantBarkSheetNode>& out) noexcept;

} // namespace rocks::plant
