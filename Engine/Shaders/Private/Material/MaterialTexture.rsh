// 머티리얼 텍스처 샘플 함수와 샘플 종류 처리다(Docs/Design/MaterialSystem 6.10절 MS2c3). 생성 원문이
// MaterialProcess*Lookup(MaterialSample<종류><방식>(텍스처, 샘플러, uv, …))로 부른다. 식은 UE 5.8
// SH/Private/Common.ush 샘플 함수(Texture2DSample·…Level·…Bias·…Grad·…_Decal·Gather)와
// SH/Private/MaterialTemplate.ush Process*TextureLookup·UnpackNormalMap과 같다.
//
// 사용 예(생성 원문):
//   const float4 m7 = MaterialUnpackNormalMap(MaterialSample2D(MaterialTexture0, MaterialTexture0Sampler, m5));
#pragma once

#include "/Engine/Shared/TextureResidentMip.h"

// decal 샘플을 mip 0으로 읽는 형식인가(UE Texture2DSample_Decal의 METAL_ES3_1_PROFILE·
// COMPILER_GLSL_ES3_1 — 형식 정의가 켠다).
#ifndef MATERIAL_DECAL_SAMPLE_LEVEL_ZERO
#define MATERIAL_DECAL_SAMPLE_LEVEL_ZERO 0
#endif

// 단일 채널 sRGB 형식이 없어 Grayscale을 수동으로 선형화하는 형식인가(UE
// ProcessMaterialGreyscaleTextureLookup의 ES3_1·Vulkan 경로 — 형식 정의가 켠다).
#ifndef MATERIAL_MANUAL_GRAYSCALE_SRGB
#define MATERIAL_MANUAL_GRAYSCALE_SRGB 0
#endif

// 하드웨어 미분 샘플을 mip 0으로 읽는가(UE USE_FORCE_TEXTURE_MIP — Common.ush:166–420, Docs/Design/Renderer
// 44.5b절). 루프 안에서 머티리얼을 여러 번 평가하는 PS(볼륨 구름 추적)가 켠다. 켜면 암묵 샘플은 mip 0, 2D
// bias 샘플은 mip = bias, 나머지 bias 샘플은 mip 0, Decal 샘플은 mip 0이다(UE ray cone LOD·전역 mip bias는
// 0). Level·Grad·Gather는 그대로다.
#ifndef MATERIAL_FORCE_TEXTURE_MIP
#define MATERIAL_FORCE_TEXTURE_MIP 0
#endif

// 화면 미분 대신 세 점에서 계산한 기울기로 표본하는가(광선 추적과 Polyte — MaterialSystem 7.9절)와, 그
// 가운데 변위 함수만 그렇게 하는가다. 이 파일을 먼저 읽는 셰이더가 있어 기본값을 여기에도 둔다.
#ifndef MATERIAL_ANALYTIC_DERIVATIVES
#define MATERIAL_ANALYTIC_DERIVATIVES 0
#endif
#ifndef MATERIAL_DISPLACEMENT_DERIVATIVES
#define MATERIAL_DISPLACEMENT_DERIVATIVES 0
#endif

#if MATERIAL_FORCE_TEXTURE_MIP && MATERIAL_DISPLACEMENT_DERIVATIVES
#error "MATERIAL_FORCE_TEXTURE_MIP reads a bias as a mip, but MATERIAL_DISPLACEMENT_DERIVATIVES reads it as a scale"
#endif

// 원본의 mip을 상주한 장치 텍스처의 mip으로 바꾼다(Docs/Design/TextureStreaming 5.8.1절). 생성 원문이
// 부른다. size는 상수 블록에 있는 원본의 크기, mip은 원본의 mip이다. 배열의 slice 수는 mip이
// 올라가도 줄지 않으므로 크기로 세지 않는다.
float MaterialResidentTextureMip(Texture2D t, float2 size, float mip) {
    uint width;
    uint height;
    t.GetDimensions(width, height);
    return TextureResidentMip(max(size.x, size.y), max(width, height), mip);
}

float MaterialResidentTextureMip(Texture2DArray t, float3 size, float mip) {
    uint width;
    uint height;
    uint slices;
    t.GetDimensions(width, height, slices);
    return TextureResidentMip(max(size.x, size.y), max(width, height), mip);
}

float MaterialResidentTextureMip(Texture3D t, float3 size, float mip) {
    uint width;
    uint height;
    uint depth;
    t.GetDimensions(width, height, depth);
    return TextureResidentMip(max(size.x, max(size.y, size.z)), max(width, max(height, depth)), mip);
}

// 노드가 정한 mip bias다. bias를 mip으로 읽는 셰이더(MATERIAL_FORCE_TEXTURE_MIP)에서만 바꾼다. 분석
// 기울기를 쓰는 셰이더는 bias를 기울기의 배율로 쓰므로 받은 값 그대로다.
#if MATERIAL_FORCE_TEXTURE_MIP && !MATERIAL_ANALYTIC_DERIVATIVES
#define MATERIAL_RESIDENT_TEXTURE_BIAS(t, size, bias) MaterialResidentTextureMip(t, size, bias)
#else
#define MATERIAL_RESIDENT_TEXTURE_BIAS(t, size, bias) bias
#endif

float MaterialResidentTextureBias(Texture2D t, float2 size, float bias) {
    return MATERIAL_RESIDENT_TEXTURE_BIAS(t, size, bias);
}

#undef MATERIAL_RESIDENT_TEXTURE_BIAS

// 종류마다 같은 샘플 함수 묶음이다(Texture = HLSL 자원 타입, Name = 함수 이름 조각, Uv·Gradient =
// 좌표·미분 타입, BiasLevel = 강제 mip일 때 bias 샘플의 mip 식).
#if MATERIAL_FORCE_TEXTURE_MIP
#define MATERIAL_TEXTURE_IMPLICIT_SAMPLE(t, s, uv) t.SampleLevel(s, uv, 0.0)
#define MATERIAL_TEXTURE_BIAS_SAMPLE(t, s, uv, bias, BiasLevel) t.SampleLevel(s, uv, BiasLevel)
#else
#define MATERIAL_TEXTURE_IMPLICIT_SAMPLE(t, s, uv) t.Sample(s, uv)
#define MATERIAL_TEXTURE_BIAS_SAMPLE(t, s, uv, bias, BiasLevel) t.SampleBias(s, uv, bias)
#endif

// Decal 샘플이다. 전처리로 고른다: compute 단계(볼륨 구름 추적 CS — Renderer 44.5g절 VC8a)는
// 암묵 미분 샘플을 컴파일하지 못해 런타임 분기 안에도 t.Sample을 둘 수 없다.
#if MATERIAL_DECAL_SAMPLE_LEVEL_ZERO || MATERIAL_FORCE_TEXTURE_MIP
#define MATERIAL_TEXTURE_DECAL_SAMPLE(t, s, uv) t.SampleLevel(s, uv, 0.0)
#else
#define MATERIAL_TEXTURE_DECAL_SAMPLE(t, s, uv) t.Sample(s, uv)
#endif

#define MATERIAL_TEXTURE_SAMPLES(Texture, Name, Uv, Gradient, BiasLevel)                            \
    float4 MaterialSample##Name(Texture t, SamplerState s, Uv uv) {                                \
        return MATERIAL_TEXTURE_IMPLICIT_SAMPLE(t, s, uv);                                         \
    }                                                                                              \
                                                                                                   \
    float4 MaterialSample##Name##Level(Texture t, SamplerState s, Uv uv, float level) {             \
        return t.SampleLevel(s, uv, level);                                                        \
    }                                                                                              \
                                                                                                   \
    float4 MaterialSample##Name##Bias(Texture t, SamplerState s, Uv uv, float bias) {               \
        return MATERIAL_TEXTURE_BIAS_SAMPLE(t, s, uv, bias, BiasLevel);                            \
    }                                                                                              \
                                                                                                   \
    float4 MaterialSample##Name##Grad(Texture t, SamplerState s, Uv uv, Gradient dx, Gradient dy) { \
        return t.SampleGrad(s, uv, dx, dy);                                                        \
    }                                                                                              \
                                                                                                   \
    /* DeferredDecal 픽셀 샘플(UE *Sample_Decal). */                                               \
    float4 MaterialSample##Name##_Decal(Texture t, SamplerState s, Uv uv) {                        \
        return MATERIAL_TEXTURE_DECAL_SAMPLE(t, s, uv);                                            \
    }

MATERIAL_TEXTURE_SAMPLES(Texture2D, 2D, float2, float2, bias)
MATERIAL_TEXTURE_SAMPLES(TextureCube, Cube, float3, float3, 0.0)
MATERIAL_TEXTURE_SAMPLES(Texture2DArray, 2DArray, float3, float2, 0.0)
MATERIAL_TEXTURE_SAMPLES(TextureCubeArray, CubeArray, float4, float3, 0.0)
MATERIAL_TEXTURE_SAMPLES(Texture3D, 3D, float3, float3, 0.0)

#undef MATERIAL_TEXTURE_SAMPLES
#undef MATERIAL_TEXTURE_IMPLICIT_SAMPLE
#undef MATERIAL_TEXTURE_BIAS_SAMPLE
#undef MATERIAL_TEXTURE_DECAL_SAMPLE

// gather 함수 묶음이다(UE Texture2DGatherRed 등 — 2D·Cube·2DArray·CubeArray).
#define MATERIAL_TEXTURE_GATHERS(Texture, Name, Uv)                                                 \
    float4 MaterialSample##Name##GatherRed(Texture t, SamplerState s, Uv uv) {                     \
        return t.GatherRed(s, uv);                                                                 \
    }                                                                                              \
                                                                                                   \
    float4 MaterialSample##Name##GatherGreen(Texture t, SamplerState s, Uv uv) {                   \
        return t.GatherGreen(s, uv);                                                               \
    }                                                                                              \
                                                                                                   \
    float4 MaterialSample##Name##GatherBlue(Texture t, SamplerState s, Uv uv) {                    \
        return t.GatherBlue(s, uv);                                                                \
    }                                                                                              \
                                                                                                   \
    float4 MaterialSample##Name##GatherAlpha(Texture t, SamplerState s, Uv uv) {                   \
        return t.GatherAlpha(s, uv);                                                               \
    }

MATERIAL_TEXTURE_GATHERS(Texture2D, 2D, float2)
MATERIAL_TEXTURE_GATHERS(TextureCube, Cube, float3)
MATERIAL_TEXTURE_GATHERS(Texture2DArray, 2DArray, float3)
MATERIAL_TEXTURE_GATHERS(TextureCubeArray, CubeArray, float4)

#undef MATERIAL_TEXTURE_GATHERS

// 샘플 종류 처리다(UE MaterialTemplate.ush Process*TextureLookup). Color·LinearColor는 그대로다.
float4 MaterialProcessColorLookup(float4 value) {
    return value;
}

float4 MaterialProcessLinearColorLookup(float4 value) {
    return value;
}

// Alpha·DistanceFieldFont: 단일 채널 형식의 r을 모든 채널로 편다.
float4 MaterialProcessAlphaLookup(float4 value) {
    return value.rrrr;
}

float4 MaterialProcessGrayscaleLookup(float4 value) {
    if (MATERIAL_MANUAL_GRAYSCALE_SRGB) {
        // UE: sRGB 단일 채널 형식이 없으면 감마 2.0 근사로 선형화한다.
        return (value.r * value.r).rrrr;
    }

    return value.rrrr;
}

float4 MaterialProcessLinearGrayscaleLookup(float4 value) {
    return value.rrrr;
}

// 노멀맵(XY를 RG 두 채널에 둔다 — 6.10절, 16절 MAS3)을 푼다(UE UnpackNormalMap).
float4 MaterialUnpackNormalMap(float4 value) {
    const float2 xy = value.rg * float2(2.0, 2.0) - float2(1.0, 1.0);
    const float z = sqrt(saturate(1.0 - dot(xy, xy)));
    return float4(xy, z, 1.0);
}
