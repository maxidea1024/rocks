#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 나무껍질 시트의 그림 하나가 나타내는 것이다(Docs/Design/Foliage 20.5절 — UE EPVTextureType).
ROCKS_ENUM()
enum class PlantBarkChannel : uint8 {
    BaseColor,
    AmbientOcclusion,
    Normal,
    Displacement,
    Bump,
    Cavity,
    Gloss,
    Roughness,
    Specular,
    // 이름은 PlantBarkTexture::customName이다.
    Custom
};

} // namespace rocks::plant
