// 재투영 field의 순수 함수다(Docs/Design/Renderer 54.4절 3항 — UE 5.8 TSRReprojectionField.ush·
// TSRSpatialAntiAliasing.ush ComputeReprojectionBoundary): 이웃 화소로 갈 때 벡터가 바뀌는 양(jacobian)과 물체 윤곽이
// 화소를 자르는 자리(경계)의 부호화·해석이다. 상수를 읽지 않아서 셰이더 probe가 그대로 쓴다.
//
// 사용 예:
//   const uint bits = SuperResolutionEncodeJacobian(float4(alongX, alongY));
//   const float2 moved = motionPixels + SuperResolutionApplyJacobian(SuperResolutionDecodeJacobian(bits), delta);
#pragma once

#include "/Engine/Private/PostProcess/SuperResolution/SuperResolutionEncoding.rsh"

// jacobian 칸마다 8 bit다(가운데 128이 0, 범위 ±2).
static const float SuperResolutionJacobianScale = 127.0;
static const int SuperResolutionJacobianBias = 128;
// 경계 벡터 축마다 11 bit다(가운데 1024가 0, 범위 ±1).
static const float SuperResolutionBoundaryScale = 1023.0;
static const int SuperResolutionBoundaryBias = 1024;
static const uint SuperResolutionBoundaryMask = 2047u;
// 화소 전체가 이웃 쪽인 경계 벡터다.
static const float2 SuperResolutionFullBoundary = float2(0.0, 1.0);

// ---- jacobian ----

// xy는 가로로, zw는 세로로 한 화소 갈 때 벡터(render 화소)의 변화다.
uint SuperResolutionEncodeJacobian(float4 jacobian) {
    const float4 magnitude = sqrt(min(abs(jacobian) * 0.5, 1.0));
    const float4 signs = float4(jacobian.x < 0.0 ? -1.0 : 1.0, jacobian.y < 0.0 ? -1.0 : 1.0,
                                jacobian.z < 0.0 ? -1.0 : 1.0, jacobian.w < 0.0 ? -1.0 : 1.0);
    const int4 steps = int4(round(magnitude * signs * SuperResolutionJacobianScale));
    const uint4 packed = uint4(steps + SuperResolutionJacobianBias);
    return packed.x | (packed.y << 8u) | (packed.z << 16u) | (packed.w << 24u);
}

float4 SuperResolutionDecodeJacobian(uint bits) {
    const uint4 packed = uint4(bits, bits >> 8u, bits >> 16u, bits >> 24u) & 255u;
    const float4 root = float4(int4(packed) - SuperResolutionJacobianBias) / SuperResolutionJacobianScale;
    return root * abs(root) * 2.0;
}

float2 SuperResolutionApplyJacobian(float4 jacobian, float2 delta) {
    return delta.x * jacobian.xy + delta.y * jacobian.zw;
}

// 다가가는 면에서 이력 texel 하나가 퍼지는 배율의 역수([.., 1])다. 벡터는 이전 − 현재다.
float SuperResolutionMagnifyShare(float4 jacobian) {
    const float2 alongX = float2(1.0, 0.0) - jacobian.xy;
    const float2 alongY = float2(0.0, 1.0) - jacobian.zw;
    return 1.0 / sqrt(max(dot(alongX, alongX), 1.0) * max(dot(alongY, alongY), 1.0));
}

// ---- 경계 ----

// offset은 가까운 표면의 이웃(축마다 −1–1), boundary는 윤곽선에서 이웃 쪽 화소 모서리까지의 수직 벡터다.
uint SuperResolutionEncodeBoundary(int2 offset, float2 boundary) {
    const uint2 neighbor = uint2(offset + 1);
    const uint2 packed = uint2(clamp(int2(round(boundary * SuperResolutionBoundaryScale)) + SuperResolutionBoundaryBias,
                                     int2(1, 1), int2(2047, 2047)));
    return neighbor.x | (neighbor.y << 2u) | (packed.x << 4u) | (packed.y << 15u);
}

int2 SuperResolutionBoundaryOffset(uint bits) {
    return int2(uint2(bits, bits >> 2u) & 3u) - 1;
}

float2 SuperResolutionBoundaryVector(uint bits) {
    const uint2 packed = uint2(bits >> 4u, bits >> 15u) & SuperResolutionBoundaryMask;
    return float2(int2(packed) - SuperResolutionBoundaryBias) / SuperResolutionBoundaryScale;
}

// 이력 화소가 윤곽선의 이웃 쪽에 조금이라도 걸치는가다. center는 render 화소 중심에서 이력 화소 중심까지(render 화소),
// size는 이력 화소의 크기(render 화소)다.
bool SuperResolutionInsideBoundary(float2 center, float2 boundary, float size) {
    const float2 corner = float2(boundary.x < 0.0 ? -0.5 : 0.5, boundary.y < 0.0 ? -0.5 : 0.5);
    return dot(boundary - corner + center + corner * size, boundary) > 0.0;
}

// ---- 가장자리 탐색의 해석 ----

// 가장자리를 따라 한쪽으로 간 결과다: 화소 수, 가장자리 쪽 값이 되어 멈췄는가, 제 쪽 값이 되어 멈췄는가.
struct SuperResolutionEdgeSearch {
    float steps;
    bool intoEdge;
    bool intoOwn;
};

// 윤곽선이 화소를 자르는 자리의 경계 벡터다. side는 가장자리 쪽(한 축만 ±1), forward는 탐색 축의 + 방향, longest는
// 한쪽으로 가장 멀리 본 화소 수다. 이웃 쪽 몫은 절반을 목표로 하고 탐색이 허락하는 범위로 자른다.
float2 SuperResolutionEdgeBoundary(SuperResolutionEdgeSearch forward, SuperResolutionEdgeSearch backward, int2 side,
                                   float longest) {
    const float shortest = 1.0 / (longest + 1.0);
    const float slope = max(1.0 / (1.0 + forward.steps + backward.steps), shortest);
    const float nearer = min(forward.steps, backward.steps) + 0.5;
    const float lean = forward.steps == backward.steps ? 0.0 : (forward.steps < backward.steps ? -1.0 : 1.0);

    // 이웃 쪽 몫의 상한과 그때의 기울기다(제 쪽으로 물러나는 가장자리).
    float most = 1.0;
    float mostSlope = 0.0;
    if (forward.intoOwn && backward.intoOwn) {
        most = nearer * shortest;
        mostSlope = lean * shortest;
    } else if (forward.intoOwn) {
        most = (forward.steps + 0.5) * slope;
        mostSlope = -slope;
    } else if (backward.intoOwn) {
        most = (backward.steps + 0.5) * slope;
        mostSlope = slope;
    }

    // 하한과 그때의 기울기다(제 쪽으로 파고드는 가장자리).
    float least = 0.0;
    float leastSlope = 0.0;
    if (forward.intoEdge && backward.intoEdge) {
        least = 1.0 - nearer * shortest;
        leastSlope = -lean * shortest;
    } else if (forward.intoEdge) {
        least = 1.0 - (forward.steps + 0.5) * slope;
        leastSlope = slope;
    } else if (backward.intoEdge) {
        least = 1.0 - (backward.steps + 0.5) * slope;
        leastSlope = -slope;
    }

    // 벡터가 0이 되면 방향을 잃는다.
    least = max(least, 1.0 / SuperResolutionBoundaryScale);
    const float share = max(least, min(most, 0.5));
    const float inclination = least > 0.5 ? leastSlope : (most <= 0.5 ? mostSlope : 0.0);
    const float2 toward = float2(side);
    const float2 across = toward + abs(toward.yx) * inclination;
    const float2 direction = across / sqrt(dot(across, across));
    const float2 corner = float2(direction.x > 0.0 ? 1.0 : 0.0, direction.y > 0.0 ? 1.0 : 0.0);
    const float2 onEdge = 0.5 + toward * (0.5 - share);
    return direction * dot(corner - onEdge, direction);
}
