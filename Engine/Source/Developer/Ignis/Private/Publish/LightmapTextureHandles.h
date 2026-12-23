#pragma once

#include <Object/ObjectHandle.h>
#include <StaticLighting/Lightmap/LightmapTextureKind.h>

namespace rocks::bake_publish {

// 라이트맵 텍스처의 종류 수다(LightmapTextureKind의 끝).
inline constexpr uint32 LightmapTextureKindCount = 4;

// atlas 하나의 텍스처들이다. 순서는 LightmapTextureKind이고 없는 종류는 null이다.
struct LightmapTextureHandles {
    ObjectHandle textures[LightmapTextureKindCount];
};

} // namespace rocks::bake_publish
