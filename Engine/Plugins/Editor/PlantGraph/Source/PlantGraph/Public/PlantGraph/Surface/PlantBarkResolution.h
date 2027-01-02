#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 나무껍질 시트의 변의 픽셀 수다.
ROCKS_ENUM()
enum class PlantBarkResolution : uint8 {
    Size512 ROCKS_ENUMERATOR(DisplayName = "512"),
    Size1024 ROCKS_ENUMERATOR(DisplayName = "1024"),
    Size2048 ROCKS_ENUMERATOR(DisplayName = "2048"),
    Size4096 ROCKS_ENUMERATOR(DisplayName = "4096"),
    Size8192 ROCKS_ENUMERATOR(DisplayName = "8192"),
    Size16384 ROCKS_ENUMERATOR(DisplayName = "16384")
};

constexpr uint32 PixelsOf(PlantBarkResolution resolution) noexcept {
    return 512u << static_cast<uint32>(resolution);
}

} // namespace rocks::plant
