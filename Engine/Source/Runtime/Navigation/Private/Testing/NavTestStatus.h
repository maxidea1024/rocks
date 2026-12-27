#pragma once

#include <Base/Types.h>

namespace rocks::navigation {

// 시험용 Actor의 경로 찾기가 어떻게 되었는지다(Docs/Design/Navigation 10.4절의 글자).
enum class NavTestStatus : uint8 {
    // 경로를 찾는 Actor가 아니다.
    Idle,
    NoNavMesh,
    NoPartner,
    // 시작점이 navmesh 위가 아니다.
    NoStart,
    NoPath,
    PartialPath,
    Path
};

} // namespace rocks::navigation
