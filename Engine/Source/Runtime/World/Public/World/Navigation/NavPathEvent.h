#pragma once

#include <Base/Types.h>

namespace rocks {

// 관찰한 경로의 사건이다(Docs/Design/Navigation 6.4절 NV6b — UE ENavPathEvent 대응은 차이 37).
enum class NavPathEvent : uint8 {
    // 통로 다각형이 죽었다(tile이 바뀌었거나 navmesh를 새로 지었다). 다시 찾기 질의가 없으면
    // 관찰이 끝난다.
    Invalidated,
    // 다시 찾았다(성공·부분 경로 — 결과 인자). 새 통로로 관찰을 잇는다(UE
    // UpdatedDueToNavigationChanged).
    Repathed,
    // 다시 찾지 못했다(결과 인자). 관찰이 끝난다(UE RePathFailed).
    RepathFailed,
};

} // namespace rocks
