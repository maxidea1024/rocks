#pragma once

#include <Base/Types.h>

namespace rocks {

// 고른 파일들을 쓸 수 없는 까닭이다(CheckTerrainExport).
enum class TerrainExportProblem : uint8 {
    None,
    // 쓸 수 없는 확장자가 있다.
    UnknownFormat,
    // 둘이 같은 파일을 쓴다.
    Clash,
};

} // namespace rocks
