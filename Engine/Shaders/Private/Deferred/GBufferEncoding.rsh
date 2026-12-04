// GBuffer 인코딩·해독이다(Docs/Design/Renderer 7.1절·25.3절 RS2a — UE EncodeGBuffer·DecodeGBufferData·
// SetGBufferForUnlit·EncodeShadingModelIdAndSelectiveOutputMask, DeferredShadingCommon.ush:137–141·295–299·
// 526–530·968–1030·1076–, 데스크톱 경로). 기본 profile(UE r.GBufferFormat 1)의 배치:
//   A RGB10A2Unorm  rgb = 법선·0.5 + 0.5, a = 프리미티브 GBuffer 값(RS7 전에는 0)
//   B RGBA8Unorm    (metallic, specular, roughness, (shading model & 0xF) / 255)
//   C RGBA8UnormSrgb rgb = base color(형식이 sRGB 인코딩), a = 머티리얼 AO
// UNORM 형식이 [0, 1]로 자른다. Unlit은 A = 0, B = (0, 0, 0, Unlit), C = 0이다. 같은 식의 C++
// (Renderer/GBufferEncoding.h)가 양자화까지 흉내 내 시험·self-test 참조가 된다.
//
// 사용 예(GBuffer base pass PS):
//   GBufferData data = ...;
//   const GBufferTargets targets = EncodeGBuffer(data);
//   gbufferA = targets.a;
#pragma once

#include "/Engine/Private/Shading/SurfaceAttributes.rsh"

// shading model 칸의 bit mask(4 bit — RenderData MaxShadingModelCount)와 B.a의 정수 배율이다.
static const uint GBufferShadingModelMask = 0xFu;
static const float GBufferShadingModelScale = 255.0;

// GBuffer가 담는 표면 값이다(UE FGBufferData의 기본 profile 몫).
struct GBufferData {
    // world 법선(정규화하지 않아도 된다 — 해독이 정규화한다, UE와 같다)이다.
    float3 normal;
    float3 baseColor;
    float metallic;
    float specular;
    float roughness;
    float ambientOcclusion;
    uint shadingModel;
    // 프리미티브 GBuffer 값(UE PerObjectGBufferData — 간접 그림자 표지, RS7)이다.
    float perObjectData;
};

// 렌더 타깃 셋의 값이다.
struct GBufferTargets {
    float4 a;
    float4 b;
    float4 c;
};

// UE EncodeShadingModelIdAndSelectiveOutputMask(선택 출력 mask 0)다.
float EncodeGBufferShadingModel(uint shadingModel) {
    return (float)(shadingModel & GBufferShadingModelMask) / GBufferShadingModelScale;
}

// UE DecodeShadingModelId다.
uint DecodeGBufferShadingModel(float packed) {
    return ((uint)round(packed * GBufferShadingModelScale)) & GBufferShadingModelMask;
}

GBufferTargets EncodeGBuffer(GBufferData data) {
    GBufferTargets targets;
    if (data.shadingModel == ShadingModelUnlit) {
        // UE SetGBufferForUnlit — 조명 pass가 B.a로 건너뛴다.
        targets.a = float4(0.0, 0.0, 0.0, 0.0);
        targets.b = float4(0.0, 0.0, 0.0, EncodeGBufferShadingModel(ShadingModelUnlit));
        targets.c = float4(0.0, 0.0, 0.0, 0.0);
        return targets;
    }

    targets.a = float4(data.normal * 0.5 + 0.5, data.perObjectData);
    targets.b = float4(data.metallic, data.specular, data.roughness, EncodeGBufferShadingModel(data.shadingModel));
    targets.c = float4(data.baseColor, data.ambientOcclusion);
    return targets;
}

GBufferData DecodeGBuffer(float4 a, float4 b, float4 c) {
    GBufferData data;
    data.normal = normalize(a.xyz * 2.0 - 1.0);
    data.perObjectData = a.w;
    data.metallic = b.x;
    data.specular = b.y;
    data.roughness = b.z;
    data.shadingModel = DecodeGBufferShadingModel(b.w);
    data.baseColor = c.xyz;
    data.ambientOcclusion = c.w;
    return data;
}

// 해독한 값의 표면 속성이다(조명 함수 입력 — MakeShadingParameters). 나머지 필드는 기본값이다.
SurfaceAttributes GBufferSurfaceAttributes(GBufferData data) {
    SurfaceAttributes surface = DefaultSurfaceAttributes();
    surface.baseColor = data.baseColor;
    surface.metallic = data.metallic;
    surface.specular = data.specular;
    surface.roughness = data.roughness;
    surface.normal = data.normal;
    surface.ambientOcclusion = data.ambientOcclusion;
    surface.shadingModel = data.shadingModel;
    return surface;
}
