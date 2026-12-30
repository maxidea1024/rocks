#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/IntVector.h>

namespace rocks {

// 만들어야 할 grass map이 남은 component 하나다(TerrainGrassBuilder::CollectOutdated —
// Docs/Design/Terrain 6.8.2절).
struct TerrainGrassOutdated {
    enum class Reason : uint8 {
        // 아직 그리지 않았거나, 취소했거나, 렌더러가 끝내 준비되지 않았다.
        NotBuilt,
        // 지형이 숨어 있어 그릴 수 없다.
        Hidden,
        // 머티리얼에 저장하지 않은 편집이 있거나 읽을 수 없다.
        Material,
        // 그리지 못했다. 까닭은 로그에 있다.
        Failed,
    };

    Guid terrain{};
    // 지형 안의 component 칸이다.
    IntVec2 cell{};
    Reason reason = Reason::NotBuilt;
    // 저장된 map은 지금 입력의 것이다. RebuildAll이 시킨 다시 만들기만 남았다.
    bool hasCurrentMap = false;
};

} // namespace rocks
