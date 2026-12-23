#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 크기가 지형과 다른 높이 파일을 어떻게 맞출지다(Docs/Design/Terrain 8.9.8절, UE
// ELandscapeImportTransformType).
ROCKS_ENUM()
enum class TerrainImportTransform : uint8 {
    // 파일을 놓은 자리의 정점만 바꾼다.
    Original
    ROCKS_ENUMERATOR(DisplayName = "Original",
                     Help = "Import the data at the gizmo location in the original size.") = 0,
    // 파일의 가장자리 값을 늘여 지형 전체를 채운다.
    Expand ROCKS_ENUMERATOR(
        DisplayName = "Expand",
        Help = "Import the data at the gizmo location and expand the data to fill the terrain.") =
        1,
    // 파일을 지형의 크기로 늘이거나 줄인다. 파일을 놓은 자리는 보지 않는다.
    Resample ROCKS_ENUMERATOR(DisplayName = "Resample",
                              Help = "Resample import data to fit the terrain.") = 2,
    // 파일 밖의 지형을 높이 0으로 되돌린다.
    Subregion ROCKS_ENUMERATOR(DisplayName = "Subregion",
                               Help = "Import a sub-region of the image to the terrain.") = 3
};

} // namespace rocks
