#pragma once

#include <Base/Types.h>

namespace rocks {

// 두 segment 사이의 점을 지울 때 묻는 것의 답이다(Docs/Design/Terrain 8.12.5절).
enum class TerrainSplineJoinAnswer : uint8 {
    // 점을 지우고 두 이웃을 잇는다.
    Join,
    // 점과 두 segment를 지운다.
    Delete,
    // 이 점은 남긴다.
    Keep
};

} // namespace rocks
