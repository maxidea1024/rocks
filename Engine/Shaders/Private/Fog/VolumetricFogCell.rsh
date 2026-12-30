// 볼륨 안개 셀 위치다(Docs/Design/Renderer 40.5c절 VF3 — UE ComputeCellTranslatedWorldPosition). 볼륨 안개 CS와
// 볼륨 머티리얼 voxel화(40.5i절 VF5)가 같이 쓴다. include하는 쪽이 ViewConstants와 VolumetricFogCommon.rsh를 먼저
// include한다.
#ifndef ROCKS_VOLUMETRIC_FOG_CELL_RSH
#define ROCKS_VOLUMETRIC_FOG_CELL_RSH

// froxel 안 위치 offset(셀 단위 0–1)의 translated world 위치다(UE ComputeCellTranslatedWorldPosition — view 사각형
// 기준 픽셀 → NDC, 깊이 → device Z, jitter 없는 clip → translated world 40.5c절).
float3 VolumetricFogCellPositionAt(uint3 cell, float3 offset, out float viewDepth) {
    const float2 pixel = (float2(cell.xy) + offset.xy) * float(volumetricFogGridSize.w);
    const float2 uv = pixel * invRenderSize;
    const float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    viewDepth = VolumetricFogDepthFromSlice(max(float(cell.z) + offset.z, 0.0));
    const float4 clip = mul(float4(0.0, 0.0, viewDepth, 1.0), viewToClip);
    const float4 position = mul(float4(ndc, clip.z / clip.w, 1.0), volumetricFogClipToTranslatedWorld);
    return position.xyz / position.w;
}

#endif
