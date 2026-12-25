// 화면에서 거리장을 추적하는 CS의 카메라 광선과, 픽셀 묶음의 광선 다발이다(Docs/Design/Renderer 37.5d·37.5j절).
//
// include하기 전에 ViewConstants를 선언해야 한다. 픽셀은 view 사각형의 왼쪽 위에서 잰 렌더 해상도의 좌표(중심은
// + 0.5)이고 위치는 카메라에 상대적인 world(cm)다.
//
// 사용 예:
//   const DistanceFieldViewRay view = MakeDistanceFieldViewRay(float2(threadId.xy) + 0.5);
//   const DistanceFieldViewBeam beam = MakeDistanceFieldViewBeam(float2(groupId.xy) * 8.0, 8.0);
//   if (DistanceFieldViewBeamTouches(beam, center, radius)) { ... }     // 묶음의 어느 광선이든 닿을 수 있다
#pragma once

struct DistanceFieldViewRay {
    float3 start;
    float3 direction;
};

// 원근과 직교 투영에 모두 맞게 가까운 면의 점에서 시작한다.
DistanceFieldViewRay MakeDistanceFieldViewRay(float2 pixel) {
    const float2 uv = pixel * invRenderSize;
    const float2 clip = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    const float4 front = mul(float4(clip, 1.0, 1.0), clipToTranslatedWorld);
    const float4 behind = mul(float4(clip, 0.5, 1.0), clipToTranslatedWorld);
    DistanceFieldViewRay ray;
    ray.start = front.xyz / front.w;
    ray.direction = normalize(behind.xyz / behind.w - ray.start);
    return ray;
}

// 광선 다발을 감싸는 원뿔대다: 축에서의 반지름이 startRadius + 축을 따라간 거리 × slope이다.
struct DistanceFieldViewBeam {
    float3 start;
    float3 direction;
    float startRadius;
    float slope;
};

// corner에서 한 변이 side인 사각형의 광선 다발이다.
DistanceFieldViewBeam MakeDistanceFieldViewBeam(float2 corner, float side) {
    const DistanceFieldViewRay axis = MakeDistanceFieldViewRay(corner + 0.5 * side);
    DistanceFieldViewBeam beam;
    beam.start = axis.start;
    beam.direction = axis.direction;
    beam.startRadius = 0.0;
    beam.slope = 0.0;
    [unroll]
    for (uint index = 0u; index < 4u; ++index) {
        const float2 offset = float2(float(index & 1u), float(index >> 1u)) * side;
        const DistanceFieldViewRay edge = MakeDistanceFieldViewRay(corner + offset);
        const float cosine = max(dot(edge.direction, axis.direction), 1.0e-3);
        beam.startRadius = max(beam.startRadius, length(edge.start - axis.start));
        beam.slope = max(beam.slope, sqrt(max(1.0 - cosine * cosine, 0.0)) / cosine);
    }

    return beam;
}

// 구가 다발에 닿을 수 있는가다. 다발의 끝은 보지 않는다.
bool DistanceFieldViewBeamTouches(DistanceFieldViewBeam beam, float3 center, float radius) {
    const float3 relative = center - beam.start;
    const float along = dot(relative, beam.direction);
    const float across = length(relative - beam.direction * along);
    return along > -radius && across - radius <= beam.startRadius + max(along + radius, 0.0) * beam.slope;
}
