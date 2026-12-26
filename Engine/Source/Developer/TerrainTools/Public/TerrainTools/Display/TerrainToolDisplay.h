#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// 지금 도구가 지형 위에 보일 것이다(Docs/Design/Terrain 7.8.2절 — UE ELandscapeEditRenderMode의
// bit). TerrainWorldDisplay::SetToolDisplay에 넘긴다.
//
// 사용 예:
//   display.SetToolDisplay({.showRegion = true, .useMask = true});   // mask가 막는 곳을 어둡게
struct TerrainToolDisplay {
    // 선택 영역을 보인다. useMask도 켜면 영역 대신 도구가 닿지 않는 곳을 어둡게 한다.
    bool showRegion = false;
    // 고른 component를 보인다.
    bool showComponents = false;
    // 도구가 영역을 mask로 쓴다.
    bool useMask = false;
    // mask를 뒤집는다(영역 밖에만 도구가 닿는다).
    bool invertMask = false;

    bool operator==(const TerrainToolDisplay&) const noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
