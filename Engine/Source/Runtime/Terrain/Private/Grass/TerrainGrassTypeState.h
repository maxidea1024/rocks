#pragma once

#include <Base/Types.h>

namespace rocks {

// grass 종류 하나를 읽은 상태다.
enum class TerrainGrassTypeState : uint8 {
    Loading,
    Ready,
    // 읽지 못했다. Flush까지 다시 하지 않는다.
    Failed,
};

} // namespace rocks
