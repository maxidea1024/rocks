#pragma once

#include <Base/Types.h>

namespace rocks {

// 라이트맵 atlas 텍스처의 종류다(Docs/Design/Ignis 14.6.4절 — LightmapAtlas의 칸 넷). 텍스처
// 패키지 이름 `<레벨>_LightingData_<종류><n>`의 종류 마디와 텍스처 설정 규칙
// (ConfigureLightmapTexture)이 쓴다.
enum class LightmapTextureKind : uint8 {
    HqCoefficients = 0,
    LqCoefficients = 1,
    SkyOcclusion = 2,
    StaticShadow = 3,
};

} // namespace rocks
