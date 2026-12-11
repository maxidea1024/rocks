// DBuffer 읽기·적용 식이다(Docs/Design/Renderer 30.5절 RS7d3 — UE DBufferDecalShared.ush
// DecodeDBufferData·ApplyDBufferData, DBS:417–440·508–527). Forward+ base pass(BasePass/
// ForwardOpaquePass.rsf)가 머티리얼 평가 뒤·조명 전에 부른다. C++ CPU 참조는 Renderer/DecalRendering.h
// ApplyDBuffer다(같은 식).
//
// DBuffer 값은 블렌드가 끝난 값이다: rgb는 decal 값 × 누적 opacity(premultiplied), alpha는 1 − 누적
// opacity다(clear 값 alpha 1이면 표면을 바꾸지 않는다).
#pragma once

struct DBufferData {
    // 0..1, 색 opacity가 곱해진 base color다.
    float3 preMulColor;
    // 0이면 덮음, 1이면 그대로다.
    float colorOpacity;
    // -1..1, 법선 opacity가 곱해진 world 법선이다.
    float3 preMulWorldNormal;
    float normalOpacity;
    float preMulRoughness;
    float preMulMetallic;
    float preMulSpecular;
    float roughnessOpacity;
};

// DBuffer 세 값을 푼다(B의 128/255가 법선 0이다).
DBufferData DecodeDBufferData(float4 dbufferA, float4 dbufferB, float4 dbufferC) {
    DBufferData data;
    data.preMulColor = dbufferA.rgb;
    data.colorOpacity = dbufferA.a;
    data.preMulWorldNormal = dbufferB.rgb * 2.0 - 256.0 / 255.0;
    data.normalOpacity = dbufferB.a;
    data.preMulMetallic = dbufferC.r;
    data.preMulSpecular = dbufferC.g;
    data.preMulRoughness = dbufferC.b;
    data.roughnessOpacity = dbufferC.a;
    return data;
}

// 머티리얼 decal 응답(생성 원문 MATERIAL_DECAL_RESPONSE_COLOR·_NORMAL·_ROUGHNESS)마다 표면에 적용한다.
// 법선은 정규화한다(UE — GGX가 커지지 않게, GBuffer 디코드와 같게).
void ApplyDBufferData(DBufferData data, inout float3 worldNormal, inout float3 subsurfaceColor,
                      inout float roughness, inout float3 baseColor, inout float metallic,
                      inout float specular) {
#if MATERIAL_DECAL_RESPONSE_COLOR
    baseColor = baseColor * data.colorOpacity + data.preMulColor;
    subsurfaceColor *= data.colorOpacity;
#endif
#if MATERIAL_DECAL_RESPONSE_NORMAL
    worldNormal = normalize(worldNormal * data.normalOpacity + data.preMulWorldNormal);
#endif
#if MATERIAL_DECAL_RESPONSE_ROUGHNESS
    roughness = roughness * data.roughnessOpacity + data.preMulRoughness;
    metallic = metallic * data.roughnessOpacity + data.preMulMetallic;
    specular = specular * data.roughnessOpacity + data.preMulSpecular;
#endif
}
