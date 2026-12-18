#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 라이트맵 texel 하나를 디코딩한 조도다(Docs/Design/Ignis 14.6.5절 — UE OutDiffuseLighting·
// OutSubsurfaceLighting). subsurface는 evaluateBackface가 거짓이면 0이다.
struct LightmapLighting {
    Vec3 diffuse;
    Vec3 subsurface;
};

} // namespace rocks
