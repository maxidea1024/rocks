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
