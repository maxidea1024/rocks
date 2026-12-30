#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// TerrainEditHeightReader가 읽는 높이다.
enum class TerrainHeightReadKind : uint8 {
    // 그 edit layer의 값이다.
    Layer,
    // 맨 아래에서 그 edit layer까지 섞은 높이다.
    Combined,
    // 모든 edit layer를 병합한 높이다.
    Merged
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
