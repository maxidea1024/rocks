#pragma once

#include <Base/Types.h>

namespace rocks {

// ray가 지형의 구멍 칸을 어떻게 보는지다(Docs/Design/Terrain 8.9.6절).
enum class TerrainRayHoles : uint8 {
    // 지나간다. 충돌과 같다.
    PassThrough,
    // 구멍이 없는 것처럼 막힌다. 뚫은 자리를 다시 고쳐야 하는 편집 도구가 쓴다.
    Solid
};

} // namespace rocks
