#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 지형 조합 머티리얼의 layer 하나다(Docs/Design/Terrain 14.5.1절). 쓰는 법은
// TerrainMaterialCombinationText.h에 있다.
struct TerrainCombinationLayer {
    // layer 이름이다(빌림 — 대소문자를 구분하지 않는다).
    StringView name;
    // weight가 든 weightmap의 번호다.
    uint32 weightmapIndex = 0;
};

} // namespace rocks
