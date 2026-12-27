#pragma once

#include <Base/Types.h>

namespace rocks {

// 모서리를 나누거나 접을 때 코너 값을 섞는 방법이다(Docs/Design/DynamicMesh 5.5.1절).
enum class MeshOverlayBlend : uint8 {
    // 성분마다 비율대로 섞는다. UV와 색이다.
    Linear,
    // 섞은 뒤 길이를 1로 맞춘다. 길이가 0이면 가까운 쪽 값이다. 법선이다.
    Direction,
    // 앞의 세 성분은 Direction이고, 넷째(종법선의 부호)는 가까운 쪽 값이다. 접선이다.
    Tangent
};

} // namespace rocks
