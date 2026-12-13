// VoxelConeTracing 확산 GI 합성 함수다(Docs/Design/Renderer 36.4b절 VC4c). forwardLight 자원(ForwardLightResources —
// Forward+ base pass·Deferred 조명 파라미터)과 View 상수를 가진 셰이더만 include한다.
#pragma once
// 화면 간접 확산 irradiance(36.4b절 VC4c — VoxelConeTracing 모드 ≥ 1, 아니면 검은 1×1)를 diffuse color에 곱한 몫이다(두
// 경로 같은 함수 — Forward+ base pass·Deferred sky·반사 합성). texel 규칙은 Forward+ 화면 AO와 같다.
float3 ForwardVoxelIndirectDiffuse(float3 diffuseColor, float4 svPosition) {
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectIrradiance.GetDimensions(width, height);
    const int2 texel = int2(trunc(svPosition.xy * invBufferSize * float2(width, height)));
    return diffuseColor * forwardLight_indirectIrradiance.Load(int3(texel, 0)).rgb * indirectLightingColorScale.rgb;
}
