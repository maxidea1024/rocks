#pragma once

#include <Base/Types.h>
#include <Terrain/Patches/TerrainPatchTextureChannel.h>

namespace rocks {

// 텍스처에서 풀 값이다(Docs/Design/Terrain 15.5절). 앞의 다섯은 TerrainPatchTextureChannel과 같은
// 선형 값이고, PackedHeight는 감마를 풀지 않은 RGBA8의 R · 256 + G다.
enum class TerrainPatchImageChannel : uint8 {
    Red,
    Green,
    Blue,
    Alpha,
    Luminance,
    PackedHeight
};

constexpr TerrainPatchImageChannel
ToTerrainPatchImageChannel(TerrainPatchTextureChannel channel) noexcept {
    switch (channel) {
    case TerrainPatchTextureChannel::Green:
        return TerrainPatchImageChannel::Green;
    case TerrainPatchTextureChannel::Blue:
        return TerrainPatchImageChannel::Blue;
    case TerrainPatchTextureChannel::Alpha:
        return TerrainPatchImageChannel::Alpha;
    case TerrainPatchTextureChannel::Luminance:
        return TerrainPatchImageChannel::Luminance;
    case TerrainPatchTextureChannel::Red:
        break;
    }

    return TerrainPatchImageChannel::Red;
}

} // namespace rocks
