#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 하늘 가림 texel 하나를 디코딩한 값이다(Docs/Design/Ignis 9.4·14.6.5절 — UE
// GetSkyBentNormalAndOcclusion). bentNormal은 (rgb × 2 − 1)이고 단위 길이로 다시 맞추지 않는다.
// occlusion은 a²이며 보이는 하늘의 비율이다(1이면 가림 없음 — UE 이름을 따른다).
struct SkyOcclusionSample {
    Vec3 bentNormal;
    float occlusion = 1.0f;
};

} // namespace rocks
