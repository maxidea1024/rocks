#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <PlantGraphExport/PlantExportIssue.h>
#include <PlantGraphExport/PlantExportState.h>
#include <PlantGraphExport/PlantLeafIssue.h>
#include <PlantGraphTools/Export/PlantExportFault.h>

namespace rocks::plant {

// Export 노드 하나의 결과다.
struct PlantExportItem {
    explicit PlantExportItem(Allocator& allocator) noexcept
        : graphPath(allocator), meshPath(allocator), problem(allocator), warnings(allocator) {
    }

    AssetId graph{};
    String graphPath;
    // 그래프를 열 수 없거나 Export 노드가 없으면 0이다.
    Guid node{};
    PlantExportState state = PlantExportState::Failed;
    // 자리를 정하지 못했으면 비었다.
    String meshPath;
    // 쓰지 않았으면 이미 있던 메시다. 없으면 null이다.
    AssetId mesh{};

    // 실패한 까닭을 적은 영어 문장이다. 아래 셋은 그 종류이고, 그 밖의 까닭이면 모두 None이다.
    String problem;
    PlantExportIssue issue = PlantExportIssue::None;
    PlantLeafIssue leafIssue = PlantLeafIssue::None;
    PlantExportFault fault = PlantExportFault::None;
    // 영어 문장이다.
    Array<String> warnings;

    // 메시의 내용이다. 내용을 만들기 전에 끝났으면 0이다. 조립 메시면 triangles는 줄기의 것이다.
    usize triangles = 0;
    usize bones = 0;
    usize attachments = 0;
    usize capsules = 0;
    usize bodies = 0;
};

} // namespace rocks::plant
