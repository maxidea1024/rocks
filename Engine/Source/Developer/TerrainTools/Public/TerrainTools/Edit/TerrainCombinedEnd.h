#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 아래부터 고른 edit layer까지 병합할 때 그 layer의 어디까지 넣는지다(Docs/Design/Terrain 18.5절).
// 고른 layer에 스크립트 brush가 없으면 둘은 같다. 아래 layer들의 brush는 늘 넣는다.
enum class TerrainCombinedEnd : uint8 {
    // layer의 데이터까지다. 그 layer를 고치는 도구가 보는 값이고, 그 layer의 brush가 받는 입력이다.
    LayerData,
    // layer의 brush가 낸 결과까지다. 바로 위 layer가 받는 값이다.
    LayerResult,
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
