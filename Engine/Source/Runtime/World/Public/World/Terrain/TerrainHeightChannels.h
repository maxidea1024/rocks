#pragma once

#include <Base/Types.h>

namespace rocks {

// 높이를 render target의 채널에 담는 방법이다(Docs/Design/Terrain 17.4절).
enum class TerrainHeightChannels : uint8 {
    // R이 위 8 bit, G가 아래 8 bit다. 값을 잃지 않는다.
    RedGreen,
    // R이 높이 그대로(0–65535)다. 16 bit float은 2048보다 큰 값을 가까운 값으로 담는다.
    Red
};

} // namespace rocks
