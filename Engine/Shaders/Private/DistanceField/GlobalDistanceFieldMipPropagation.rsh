// 거친 거리장에서 거리를 이웃으로 한 칸 퍼뜨린다(Docs/Design/Renderer 37.5c절 3.3 — UE GlobalDistanceFieldMip.usf).
// 값은 부호화한 거리이고(0.5가 표면, 1이 폭의 끝), 칸 하나의 거리가 GlobalFieldMipStep이다.
//
// 사용 예:
//   const float3 nearest = min(값(−1), 값(+1))을 축마다;
//   target[texel] = PropagateGlobalFieldDistance(값, nearest);
#pragma once

#include "/Engine/Shared/GlobalDistanceFieldLayout.h"

// mip의 texel은 배율만큼 크고 폭도 그만큼 넓으므로 배율과 상관없이 같다.
static const float GlobalFieldMipStep = 1.0 / (2.0 * float(GlobalDistanceFieldInfluenceVoxels));

// |∇d| = 1을 만족하는 값이다. nearest는 축마다 두 이웃의 작은 값이다.
float PropagateGlobalFieldDistance(float center, float3 nearest) {
    const float smallest = min(nearest.x, min(nearest.y, nearest.z));
    const float largest = max(nearest.x, max(nearest.y, nearest.z));
    const float middle = max(min(nearest.x, nearest.y), min(max(nearest.x, nearest.y), nearest.z));
    const float squaredStep = GlobalFieldMipStep * GlobalFieldMipStep;
    float value = min(center, smallest + GlobalFieldMipStep);

    // 축 둘과 셋을 쓰는 해다. 이웃의 차이가 칸보다 크면 해가 없다.
    const float2 pair = float2(smallest, middle);
    const float pairSum = pair.x + pair.y;
    const float pairRoot = pairSum * pairSum - 2.0 * (dot(pair, pair) - squaredStep);
    if (pairRoot >= 0.0) {
        value = min(value, 0.5 * (pairSum + sqrt(pairRoot)));
    }

    const float3 all3 = float3(pair, largest);
    const float sum = all3.x + all3.y + all3.z;
    const float root = sum * sum - 3.0 * (dot(all3, all3) - squaredStep);
    if (root >= 0.0) {
        value = min(value, (sum + sqrt(root)) / 3.0);
    }

    return value;
}
