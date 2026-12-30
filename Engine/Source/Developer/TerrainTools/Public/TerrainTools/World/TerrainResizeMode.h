#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// component의 크기를 바꿀 때 지형을 어떻게 맞출지다(Docs/Design/Terrain 8.9.8절, UE
// ELandscapeConvertMode).
ROCKS_ENUM()
enum class TerrainResizeMode : uint8 {
    // 정점 간격을 지키고, 지형을 새 component로 나누어떨어지게 넓힌다.
    Expand ROCKS_ENUMERATOR(DisplayName = "Expand") = 0,
    // 정점 간격을 지키고, 지형을 새 component로 나누어떨어지게 줄인다.
    Clip ROCKS_ENUMERATOR(DisplayName = "Clip") = 1,
    // component의 수와 지형의 크기를 지키고 정점 간격을 바꾼다. 높이와 weight를 다시 샘플한다.
    Resample ROCKS_ENUMERATOR(DisplayName = "Resample") = 2
};

} // namespace rocks
