#pragma once

#include <Base/Types.h>

namespace rocks {

// 구멍 머티리얼 없이 구멍을 칠한 지형에서 지형 머티리얼이 구멍을 뚫는 방법이다(Docs/Design/Terrain
// 14.7.1절). ResolveTerrainHoleMasking이 정한다.
enum class TerrainHoleMasking : uint8 {
    // 이미 Opaque가 아니다. 머티리얼의 blend mode를 그대로 쓴다.
    Unchanged,
    // Opaque다. 조합이 Masked로 덮는다.
    OverrideToMasked,
    // 엔진 기본 머티리얼이거나 그 자식인 Opaque다. 구멍 mask가 없어 구멍이 보이지 않는다.
    Impossible,
};

} // namespace rocks
