#pragma once

#include "BakeHlodRoots.h"

#include <Core/Math/Vector3.h>

namespace rocks::bake_material {

// 점 하나의 머티리얼 값이다(Docs/Design/Ignis 14.9.12절 "결과 읽기"). 기본값은 셰이더
// DefaultSurfaceAttributes와 같다.
struct BakeHlodSurface {
    // base color, metallic, roughness, specular, AO는 [0, 1]이다.
    Vec3 baseColor{0.0f, 0.0f, 0.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    float specular = 0.5f;
    float ambientOcclusion = 1.0f;
    // 0 이상이다.
    Vec3 emissive{0.0f, 0.0f, 0.0f};
    // 보이는 쪽의 단위 벡터다.
    Vec3 normal{0.0f, 0.0f, 1.0f};
    BakeHlodNormalSpace normalSpace = BakeHlodNormalSpace::Tangent;
    // 잘림 기준을 지난 점이면 1, 뚫린 점이면 0이다.
    float opacityMask = 1.0f;
    bool isUnlit = false;
};

} // namespace rocks::bake_material
