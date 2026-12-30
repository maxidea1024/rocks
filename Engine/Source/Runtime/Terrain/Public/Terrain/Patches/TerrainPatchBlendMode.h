#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 텍스처 패치를 그 아래의 지형과 섞는 방식이다(Docs/Design/Terrain 15.5절 — UE
// ELandscapeTexturePatchBlendMode). 넷 모두 alpha만큼만 바꾼다.
ROCKS_ENUM()
enum class TerrainPatchBlendMode : uint8 {
    // 패치의 값으로 바꾼다.
    AlphaBlend,
    // 패치의 값을 더한다. 높이는 지형의 z 0(또는 zeroHeightMeaning이 정한 자리)에서 떨어진
    // 만큼이다.
    Additive,
    // 둘 가운데 작은 쪽이다. 파인 곳만 남길 때 쓴다.
    Min,
    // 둘 가운데 큰 쪽이다. 솟은 곳만 남길 때 쓴다.
    Max
};

} // namespace rocks
