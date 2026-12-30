// Radia view의 거친 반사다(Docs/Design/Renderer 37.5o절 4.3, UE DiffuseIndirectComposite.usf). 반사 capture와 sky 반사를
// 대신한다. Lighting/SkyLighting.rsh가 SKY_LIGHTING_SPECULAR_FROM_SCREEN이 1일 때 넣는다.
#pragma once

#include "/Engine/Private/Lighting/RadiaGatherLoad.rsh"
#include "/Engine/Private/Lighting/RadiaSpecularOcclusion.rsh"

// 화면 probe의 빛으로 구한 반사(노출을 뺀 값)다. 가림을 곱하기 전이다.
float3 ScreenIndirectRoughReflection(float4 svPosition) {
    return LoadRadiaGatherRow(svPosition, RadiaGatherRoughRow);
}

// 확산 간접광 ÷ π다. 더 거친 lobe가 읽는다.
float3 ScreenIndirectDiffuseRadiance(float4 svPosition) {
    return LoadRadiaGatherRow(svPosition, 0u);
}

// 짧은 거리 AO가 반사를 가리고 남는 비율이다.
float ScreenIndirectSpecularVisibility(float3 reflection, float roughness, float4 svPosition) {
    const float4 occlusion = LoadRadiaGatherOcclusion(svPosition);
    return lerp(1.0, RadiaSpecularVisibility(occlusion.rgb, reflection, roughness), occlusion.a);
}
