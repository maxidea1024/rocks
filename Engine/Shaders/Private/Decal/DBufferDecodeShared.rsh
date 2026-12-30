// DBuffer 적용 식이다(Docs/Design/Renderer 30.5절 RS7d3 — UE DBufferDecalShared.ush ApplyDBufferData,
// DBS:508–527). base pass(BasePass/BasePassDecals.rsh·Layered/LayeredDecals.rsh)가 머티리얼 평가 뒤에 부른다.
// 생성 머티리얼 원문의 decal 응답 매크로를 읽으므로 머티리얼 원문 뒤에 include한다(해독은
// Decal/DBufferDecode.rsh). C++ CPU 참조는 Renderer/DecalRendering.h ApplyDBuffer다(같은 식).
#pragma once

#include "/Engine/Private/Decal/DBufferDecode.rsh"

// 셋 모두 머티리얼 decal 응답(생성 원문 MATERIAL_DECAL_RESPONSE_COLOR·_NORMAL·_ROUGHNESS)이 있는 값만 바꾼다.

// 법선은 정규화한다(UE — GGX가 커지지 않게, GBuffer 디코드와 같게).
void ApplyDBufferToNormal(DBufferData data, inout float3 worldNormal) {
#if MATERIAL_DECAL_RESPONSE_NORMAL
    worldNormal = normalize(worldNormal * data.normalOpacity + data.preMulWorldNormal);
#endif
}

void ApplyDBufferToSurface(DBufferData data, inout float3 subsurfaceColor, inout float roughness,
                           inout float3 baseColor, inout float metallic, inout float specular) {
#if MATERIAL_DECAL_RESPONSE_COLOR
    baseColor = baseColor * data.colorOpacity + data.preMulColor;
    subsurfaceColor *= data.colorOpacity;
#endif
#if MATERIAL_DECAL_RESPONSE_ROUGHNESS
    roughness = roughness * data.roughnessOpacity + data.preMulRoughness;
    metallic = metallic * data.roughnessOpacity + data.preMulMetallic;
    specular = specular * data.roughnessOpacity + data.preMulSpecular;
#endif
}

void ApplyDBufferData(DBufferData data, inout float3 worldNormal, inout float3 subsurfaceColor,
                      inout float roughness, inout float3 baseColor, inout float metallic,
                      inout float specular) {
    ApplyDBufferToNormal(data, worldNormal);
    ApplyDBufferToSurface(data, subsurfaceColor, roughness, baseColor, metallic, specular);
}
