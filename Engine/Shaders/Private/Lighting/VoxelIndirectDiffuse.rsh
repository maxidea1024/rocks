// VoxelConeTracing 확산 GI 합성 함수다(Docs/Design/Renderer 36.4b절 VC4c). forwardLight 자원(ForwardLightResources —
// Forward+ base pass·Deferred 조명 파라미터)과 View 상수를 가진 셰이더만 include한다.
#pragma once
#include "/Engine/Private/VoxelConeTracing/VoxelTranslucencyVolume.rsh"
// 화면 간접 확산 irradiance(36.4b절 VC4c — VoxelConeTracing 모드 ≥ 1, 아니면 검은 1×1)를 diffuse color에 곱한 몫이다(두
// 경로 같은 함수 — Forward+ base pass·Deferred sky·반사 합성). texel 규칙은 Forward+ 화면 AO와 같다.
float3 ForwardVoxelIndirectDiffuse(float3 diffuseColor, float4 svPosition) {
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectIrradiance.GetDimensions(width, height);
    const int2 texel = int2(trunc(svPosition.xy * invBufferSize * float2(width, height)));
    return diffuseColor * forwardLight_indirectIrradiance.Load(int3(texel, 0)).rgb * indirectLightingColorScale.rgb;
}

// 반투명 GI 볼륨 확산 몫이다(36.4e절 VC7a — 반투명 pass가 indirectIrradiance 칸에 볼륨을 묶는다, 없으면 검은 1×1이라 0).
// froxel 좌표(화면 위치 / 32, view 깊이 → 슬라이스, 셀 중심 기준 −½)를 clamp하고 정수 Load 여덟로 trilinear한다.
float3 ForwardVoxelTranslucencyDiffuse(float3 diffuseColor, float4 svPosition, float3 translatedWorldPosition) {
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectIrradiance.GetDimensions(width, height);
    const uint gridX = width / VoxelTranslucencySliceCount;
    if (gridX == 0u) {
        return float3(0.0, 0.0, 0.0);
    }

    const float viewDepth = mul(float4(translatedWorldPosition, 1.0), translatedWorldToView).z;
    const float3 limit = float3(float(gridX - 1u), float(height - 1u), float(VoxelTranslucencySliceCount - 1u));
    const float3 coordinate =
        clamp(float3((svPosition.xy - viewRectMin) / VoxelTranslucencyPixelSize - 0.5,
                     VoxelTranslucencySliceOf(viewDepth) - 0.5),
              float3(0.0, 0.0, 0.0), limit);
    const float3 baseFloor = floor(coordinate);
    const float3 fraction = coordinate - baseFloor;
    const uint3 base = uint3(baseFloor);
    const uint3 maximum = uint3(limit);
    float3 irradiance = float3(0.0, 0.0, 0.0);
    [unroll] for (uint corner = 0u; corner < 8u; ++corner) {
        const uint3 bits = uint3(corner & 1u, (corner >> 1) & 1u, (corner >> 2) & 1u);
        const uint3 c = min(base + bits, maximum);
        const float wx = bits.x != 0u ? fraction.x : 1.0 - fraction.x;
        const float wy = bits.y != 0u ? fraction.y : 1.0 - fraction.y;
        const float wz = bits.z != 0u ? fraction.z : 1.0 - fraction.z;
        irradiance += wx * wy * wz * forwardLight_indirectIrradiance.Load(int3(int(c.z * gridX + c.x), int(c.y), 0)).rgb;
    }

    return diffuseColor * irradiance * indirectLightingColorScale.rgb;
}
