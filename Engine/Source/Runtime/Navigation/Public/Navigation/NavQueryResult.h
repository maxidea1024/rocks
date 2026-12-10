#pragma once

#include <Base/Types.h>

namespace rocks {

// navmesh 질의 결과 상태다(Docs/Design/Navigation 3.1절 — UE ENavigationQueryResult).
// - Invalid: 인자가 잘못됐다(비유한 위치·음수 범위·음수 비용 상한).
// - Error: navmesh가 없거나 내부 오류다(원인은 Warning 로그). 경로 찾기의 시작점이 navmesh
//   밖일 때도 Error다(결과 표지 startNotNavigable).
// - Fail: 찾지 못했다(끝점이 navmesh 밖, 부분 경로를 허락하지 않음).
// - Success: 찾았다. 부분 경로는 결과 표지로 따로 알린다.
enum class NavQueryResult : uint8 {
    Invalid,
    Error,
    Fail,
    Success
};

} // namespace rocks
