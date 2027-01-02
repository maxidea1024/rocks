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

// Export 노드나 그것이 쓰는 Bark Sheet 노드 하나의 결과다.
struct PlantExportItem {
    explicit PlantExportItem(Allocator& allocator) noexcept
        : graphPath(allocator), sheetPath(allocator), meshPath(allocator), problem(allocator),
          warnings(allocator) {
    }

    AssetId graph{};
    String graphPath;
    // 그래프를 열 수 없거나 Export 노드가 없으면 0이다.
    Guid node{};
    // 시트가 Subgraph 안의 것이면 그래프에 있는 그 Subgraph 노드다. 아니면 0이다.
    Guid subgraph{};
    PlantExportState state = PlantExportState::Failed;
    // 나무껍질 시트면 구운 그림들의 이름의 앞부분이고, 아니면 비었다.
    String sheetPath;
    // 시트의 그림의 수다.
    usize textures = 0;
    // 자리를 정하지 못했으면 비었다.
    String meshPath;
    // 쓰지 않았으면 이미 있던 메시다. 없으면 null이다.
    AssetId mesh{};
    // 이 그래프가 마지막으로 내보낸 뒤에 누가 메시를 저장했다.
    bool isMeshEdited = false;

    // 실패한 까닭을 적은 영어 문장이다. 아래 셋은 그 종류이고, 그 밖의 까닭이면 모두 None이다.
    String problem;
    PlantExportIssue issue = PlantExportIssue::None;
    PlantLeafIssue leafIssue = PlantLeafIssue::None;
    PlantExportFault fault = PlantExportFault::None;
    // 영어 문장이다.
    Array<String> warnings;

    // 그래프에서 보여 줄 노드다.
    Guid ShownNode() const noexcept {
        return subgraph == Guid{} ? node : subgraph;
    }

    bool IsBarkSheet() const noexcept {
        return !sheetPath.IsEmpty();
    }

    // 메시의 내용이다. 내용을 만들기 전에 끝났으면 0이다. 조립 메시면 triangles는 줄기의 것이다.
    usize triangles = 0;
    usize bones = 0;
    usize attachments = 0;
    usize capsules = 0;
    usize bodies = 0;
};

} // namespace rocks::plant
