#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 조합 머티리얼이 무엇을 그리는지다(Docs/Design/Terrain 14.5.1·16.5절). 하나의 조합은 하나만
// 한다.
enum class TerrainCombinationKind : uint8 {
    // heightmap 지형이다.
    Heightmap,
    // 구멍을 뚫어야 하는데 구멍 머티리얼이 없는 heightmap 지형이다. 원본이 Opaque면 Masked로
    // 덮는다.
    HeightmapHoles,
    // Polyte 메시다. 구멍은 메시가 이미 갖고 있고, weightmap 좌표의 배치는 파라미터가 준다.
    Polyte,
};

} // namespace rocks
