#pragma once

#include <Base/Types.h>

namespace rocks::plant {

// Export 노드나 Bark Sheet 노드 하나가 어떻게 끝났는지다.
enum class PlantExportState : uint8 {
    Failed,
    // 에셋을 쓰고 저장했다.
    Written,
    // 내용이 마지막으로 내보낸 것과 같아 쓰지 않았다.
    Unchanged,
    // 메시가 이미 있어 쓰지 않았다(PlantExportPolicy::Skip). 시트면 쓰는 메시를 하나도 내보내지
    // 않아 굽지 않았다.
    Skipped,
    // 쓰지 않고 보기만 했다(PlantExportOptions::isCheck).
    Planned,
    // 그래프에 Export 노드가 없다.
    NoExportNode,
    // 내보낼 노드로 고르지 않았다(PlantExportJob::Start의 chosen).
    NotChosen
};

} // namespace rocks::plant
