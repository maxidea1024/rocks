#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::render {

// 구름 기둥(VolumetricCloudColumn)의 구간 하나다. 매질이 있는 표본마다 하나이고 카메라에서 먼
// 순서로 놓인다. 모든 값은 이 구간의 뒤끝까지 쌓은 것이다. 하늘 한 면이 수백만 개를 담으므로
// float32다.
struct VolumetricCloudColumnSegment {
    // 표본 거리(cm)다.
    float distanceCm = 0.0f;
    Vec3 luminance;
    Vec3 transmittance;
    // tAP의 가중 합 Σ(거리 × 가중)과 Σ(가중)이다.
    float weightedDistance = 0.0f;
    float weights = 0.0f;
};

} // namespace rocks::render
