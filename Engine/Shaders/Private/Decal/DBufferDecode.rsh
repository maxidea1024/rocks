// DBuffer 해독 식이다(Docs/Design/Renderer 30.5절 RS7d3·28.7.2절 RS5f2b — UE DBufferDecalShared.ush
// DecodeDBufferData, DBS:416–438). 생성 머티리얼 원문의 매크로에 기대지 않아 머티리얼 원문보다 먼저
// include해도 된다: base pass 적용(Decal/DBufferDecodeShared.rsh ApplyDBufferData)과 머티리얼 DBuffer
// 조회(BasePass/MaterialPassSceneSupply.rsh)가 같이 쓴다. C++ CPU 참조는 Renderer/DecalRendering.h
// ApplyDBuffer와 Renderer/SceneSupply.h SceneDBufferLookupValue다(같은 식).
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
