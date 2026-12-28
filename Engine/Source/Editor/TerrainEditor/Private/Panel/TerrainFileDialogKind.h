#pragma once

#include <Base/Types.h>

namespace rocks {

// TerrainFileDialog가 고르는 파일이다. 창의 제목과 보이는 형식을 정한다.
enum class TerrainFileDialogKind : uint8 {
    Heightmap,
    // 칠 layer 하나의 weight 파일이다.
    Layer
};

} // namespace rocks
