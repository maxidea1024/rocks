// 삼각형 하나를 brick에 voxel화하는 공용 함수다(Docs/Design/Renderer 36.2절 VC2b — 메시는 Voxelize.rsf, 지형은
// VoxelizeTerrain.rsf가 쓴다). include하는 쪽이 voxelBrickAtlas(RWTexture3D<float4>)를 먼저 선언한다. CPU 짝은
// Renderer/VoxelConeTracing.cpp VoxelTriangleOverlapsBox·ComputeVoxelizeReference다.
#pragma once

// brick 한 변의 voxel 수(Renderer/VoxelConeTracing.h VoxelBrickSize)다.
static const uint VoxelBrickSize = 16u;

// 축 하나에 세 꼭짓점을 투영한 범위가 상자 투영 반지름 r 밖이면 분리된다.
bool VoxelSeparated(float p0, float p1, float p2, float r) {
    return min(p0, min(p1, p2)) > r || max(p0, max(p1, p2)) < -r;
}

// 상자(중심 center, 반 크기 half — 모든 축 같다)와 삼각형이 겹치는가(Akenine-Möller 분리축 13개)다.
bool VoxelTriangleOverlapsBox(float3 a, float3 b, float3 c, float3 center, float half) {
    const float3 v0 = a - center;
    const float3 v1 = b - center;
    const float3 v2 = c - center;
    const float3 edges[3] = {v1 - v0, v2 - v1, v0 - v2};
    [unroll] for (uint e = 0u; e < 3u; ++e) {
        const float3 edge = edges[e];
        // 축 X × edge, Y × edge, Z × edge다.
        const float3 axes[3] = {float3(0.0, -edge.z, edge.y), float3(edge.z, 0.0, -edge.x),
                                float3(-edge.y, edge.x, 0.0)};
        [unroll] for (uint k = 0u; k < 3u; ++k) {
            const float3 axis = axes[k];
            const float r = half * (abs(axis.x) + abs(axis.y) + abs(axis.z));
            if (VoxelSeparated(dot(axis, v0), dot(axis, v1), dot(axis, v2), r)) {
                return false;
            }
        }
    }

    // 상자 면 축 셋이다.
    if (VoxelSeparated(v0.x, v1.x, v2.x, half) || VoxelSeparated(v0.y, v1.y, v2.y, half) ||
        VoxelSeparated(v0.z, v1.z, v2.z, half)) {
        return false;
    }

    // 삼각형 평면이다.
    const float3 normal = cross(edges[0], edges[1]);
    const float r = half * (abs(normal.x) + abs(normal.y) + abs(normal.z));
    return abs(dot(normal, v0)) <= r;
}

// brick voxel 좌표의 삼각형과 겹치는 voxel에 opacity 1을 쓴다(r = 1, 나머지 0 — 같은 값만 쓰므로 스레드 사이
// 경쟁은 무해하다). brick은 atlas 안 brick 원점 texel이다.
void VoxelizeTriangle(float3 a, float3 b, float3 c, uint3 brick) {
    const float limit = float(VoxelBrickSize - 1u);
    const float3 lo = max(floor(min(a, min(b, c))), float3(0.0, 0.0, 0.0));
    const float3 hi = min(floor(max(a, max(b, c))), float3(limit, limit, limit));
    if (lo.x > hi.x || lo.y > hi.y || lo.z > hi.z) {
        return;
    }

    for (uint z = uint(lo.z); z <= uint(hi.z); ++z) {
        for (uint y = uint(lo.y); y <= uint(hi.y); ++y) {
            for (uint x = uint(lo.x); x <= uint(hi.x); ++x) {
                const float3 center = float3(float(x), float(y), float(z)) + 0.5;
                if (VoxelTriangleOverlapsBox(a, b, c, center, 0.5)) {
                    voxelBrickAtlas[brick + uint3(x, y, z)] = float4(1.0, 0.0, 0.0, 0.0);
                }
            }
        }
    }
}
