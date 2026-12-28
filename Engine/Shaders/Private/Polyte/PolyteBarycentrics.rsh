// 픽셀에서 삼각형의 정점 값을 되찾는 무게중심 좌표다(Docs/Design/Polyte 5.6.1절).
#pragma once

// 두 정점의 (x, y)가 만드는 넓이다.
float PolyteEdgeArea(float2 first, float2 second) {
    precise const float area = first.x * second.y - first.y * second.x;
    return area;
}

// clip 위치 셋의 삼각형이 ndc를 지나는 자리의 원근 보정 무게다. 합은 1이다. 정점을 픽셀 기준으로 먼저 옮겨서 픽셀보다
// 작은 삼각형에서도 정밀도가 남고, w가 음수인 정점이 있어도 맞다. 넓이가 없는 삼각형은 세 정점을 같게 본다.
float3 PolyteBarycentrics(float4 clip0, float4 clip1, float4 clip2, float2 ndc) {
    precise const float2 offset0 = clip0.xy - ndc * clip0.w;
    precise const float2 offset1 = clip1.xy - ndc * clip1.w;
    precise const float2 offset2 = clip2.xy - ndc * clip2.w;
    const float3 areas =
        float3(PolyteEdgeArea(offset1, offset2), PolyteEdgeArea(offset2, offset0), PolyteEdgeArea(offset0, offset1));
    const float total = areas.x + areas.y + areas.z;
    float3 weights = (1.0 / 3.0).xxx;
    if (total != 0.0) {
        weights = areas / total;
    }

    return weights;
}

// 삼각형 안의 weights 자리에서 본 앞면인가(화면에서 정점이 반시계 방향으로 도는가)다. 그 자리는 카메라 앞에 있어야 한다.
bool IsPolyteTriangleFront(float4 clip0, float4 clip1, float4 clip2, float3 weights) {
    const float4 clip = clip0 * weights.x + clip1 * weights.y + clip2 * weights.z;
    const float2 ndc = clip.xy / clip.w;
    precise const float2 offset0 = clip0.xy - ndc * clip0.w;
    precise const float2 offset1 = clip1.xy - ndc * clip1.w;
    precise const float2 offset2 = clip2.xy - ndc * clip2.w;
    return PolyteEdgeArea(offset1, offset2) + PolyteEdgeArea(offset2, offset0) + PolyteEdgeArea(offset0, offset1) >=
           0.0;
}

struct PolyteWeights {
    // 이 픽셀, 오른쪽, 아래의 무게다. 이웃은 이 픽셀에서 편 1차식이라 늘 같은 평면 위에 있고, 삼각형이 지평선을 넘는
    // 자리에서도 값이 튀지 않는다. 합은 모두 1이다.
    float3 center;
    float3 right;
    float3 below;
    // 화면에서 정점이 반시계 방향으로 돈다.
    bool isFrontFace;
};

// 무게와 화면 기울기다. step은 픽셀 하나의 ndc 이동(오른쪽 x, 아래 y)이다.
PolyteWeights PolyteBarycentricsWithNeighbors(float4 clip0, float4 clip1, float4 clip2, float2 ndc, float2 pixelStep) {
    precise const float2 offset0 = clip0.xy - ndc * clip0.w;
    precise const float2 offset1 = clip1.xy - ndc * clip1.w;
    precise const float2 offset2 = clip2.xy - ndc * clip2.w;
    const float3 areas =
        float3(PolyteEdgeArea(offset1, offset2), PolyteEdgeArea(offset2, offset0), PolyteEdgeArea(offset0, offset1));
    // 넓이를 ndc의 x와 y로 미분한 값이다.
    const float3 areasX = float3(offset1.y * clip2.w - offset2.y * clip1.w, offset2.y * clip0.w - offset0.y * clip2.w,
                                 offset0.y * clip1.w - offset1.y * clip0.w);
    const float3 areasY = float3(offset2.x * clip1.w - offset1.x * clip2.w, offset0.x * clip2.w - offset2.x * clip0.w,
                                 offset1.x * clip0.w - offset0.x * clip1.w);
    const float total = areas.x + areas.y + areas.z;
    PolyteWeights weights;
    weights.center = (1.0 / 3.0).xxx;
    weights.right = weights.center;
    weights.below = weights.center;
    weights.isFrontFace = total >= 0.0;
    if (total != 0.0) {
        weights.center = areas / total;
        const float3 slopeX = (areasX - weights.center * (areasX.x + areasX.y + areasX.z)) / total;
        const float3 slopeY = (areasY - weights.center * (areasY.x + areasY.y + areasY.z)) / total;
        weights.right = weights.center + slopeX * pixelStep.x;
        weights.below = weights.center + slopeY * pixelStep.y;
    }

    return weights;
}
