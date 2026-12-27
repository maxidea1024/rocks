#pragma once

#include <Base/Types.h>

namespace rocks {

// 칠 layer마다의 파일 설정(TerrainLayerFileSettings) 가운데 어느 도구의 것인지다. 같은 layer라도
// 두 도구의 체크와 파일은 따로다(Docs/Design/Terrain 8.10.6절).
enum class TerrainLayerFileSet : uint8 {
    // Import/Export 도구다(TerrainToolSettings::layerFiles).
    Transfer,
    // Copy/Paste 도구의 상자다(TerrainToolSettings::regionLayerFiles).
    Region,
};

} // namespace rocks
