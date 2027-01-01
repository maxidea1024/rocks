#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>

namespace rocks {

// 지형 하나가 같은 땅을 나타내는 새 지형으로 바뀐 알림이다(Docs/Design/Terrain 6.7절, 8.9.8절 —
// UE는 옛 지형을 지우기 전에 foliage의 바닥을 옮긴다). 받는 법은
// TerrainWorldSubsystem::OnTerrainReplaced에 있다.
//
// 에디터 데이터 빌드에만 있다.
struct TerrainReplacement {
    // 지우는 지형이다. Actor를 지우기로 했을 뿐이라, World의 다음 Tick까지는 FindInfo가 아직 찾을
    // 수 있다.
    Guid oldTerrain{};
    // 대신하는 지형이다. component가 모두 놓여 있다.
    Guid newTerrain{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
