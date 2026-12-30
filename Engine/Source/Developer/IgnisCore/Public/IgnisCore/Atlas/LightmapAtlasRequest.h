#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// atlas에 넣을 할당 하나다.
struct LightmapAtlasRequest {
    // 테두리를 포함한 할당의 크기다.
    uint32 width = 0;
    uint32 height = 0;
    // Baked…Layer bit다. 0이면 넣지 않는다.
    uint32 layers = 0;
    // 결과를 게시할 Level의 번호다. 번호가 다른 할당은 같은 atlas에 들어가지 않는다.
    uint32 level = 0;
    // Level 안의 묶음이다. 묶음이 다른 할당도 같은 atlas에 들어가지 않는다(스트리밍 셀 —
    // Docs/Design/Ignis 14.17.3절).
    uint32 group = 0;
};

} // namespace rocks::ignis
