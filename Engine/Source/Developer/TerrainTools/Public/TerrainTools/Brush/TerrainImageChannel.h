#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 붓 그림으로 쓸 텍스처의 channel이다(UE ELandscapeTextureColorChannel).
ROCKS_ENUM()
enum class TerrainImageChannel : uint8 {
    Red ROCKS_ENUMERATOR(DisplayName = "Red") = 0,
    Green ROCKS_ENUMERATOR(DisplayName = "Green") = 1,
    Blue ROCKS_ENUMERATOR(DisplayName = "Blue") = 2,
    Alpha ROCKS_ENUMERATOR(DisplayName = "Alpha") = 3
};

} // namespace rocks
