// GBuffer 인코딩·해독이다(Docs/Design/Renderer 7.1절·25.3절 RS2a — UE EncodeGBuffer·DecodeGBufferData·
// SetGBufferForUnlit·EncodeShadingModelIdAndSelectiveOutputMask, DeferredShadingCommon.ush:137–141·295–299·
// 526–530·968–1030·1076–, 데스크톱 경로). 기본 profile(UE r.GBufferFormat 1)의 배치:
//   A RGB10A2Unorm  rgb = 법선·0.5 + 0.5, a = 프리미티브 GBuffer 값(RS7 전에는 0)
//   B RGBA8Unorm    (metallic, specular, roughness, (shading model & 0xF) / 255)
//   C RGBA8UnormSrgb rgb = base color(형식이 sRGB 인코딩), a = 머티리얼 AO, 구운 조명이 있는 view는 간접 조도 × AO
//                   (Deferred/GBufferOcclusion.rsh — 30.6.8절 RS7e3)
//   D RGBA8Unorm    custom data(GBuffer D 모델만 — 32.3절 RS9a1, UE SetGBufferForShadingModel 배치):
//                   Subsurface·TwoSidedFoliage rgb = sqrt(subsurfaceColor), a = opacity,
//                   ClearCoat (customData0, customData1, 0, 0) — CLEAR_COAT_BOTTOM_NORMAL이면 z·a = 아래 법선
//                   차이(Shading/ClearCoatBottomNormal.rsh, 32.4절 RS9a2), Cloth rgb = sqrt(fuzz 색), a = customData0,
//                   SubsurfaceProfile (profile 행 / 255, 0, 0, opacity — UE EncodeSubsurfaceProfile, 32.6.5절)
// UNORM 형식이 [0, 1]로 자른다. Unlit은 A = 0, B = (0, 0, 0, Unlit), C = 0이다. D는 GBuffer D 모델이
// 아닌 픽셀에서 읽지 않는다(UE HasCustomGBufferData ? D : 0). 같은 식의 C++(Renderer/GBufferEncoding.h)가
// 양자화까지 흉내 내 시험·self-test 참조가 된다.
//
// 사용 예(GBuffer base pass PS):
//   GBufferData data = ...;
//   const GBufferTargets targets = EncodeGBuffer(data, ViewGBufferOcclusionDithered(svPosition.xy));
//   gbufferA = targets.a;
#pragma once

#include "/Engine/Private/Shading/SurfaceAttributes.rsh"
#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/IrisNormal.rsh"
#include "/Engine/Private/Shading/ToonSurface.rsh"
#include "/Engine/Private/Deferred/GBufferOcclusion.rsh"
#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"

// GBuffer가 담는 표면 값이다(UE FGBufferData의 기본 profile 몫).
struct GBufferData {
    // world 법선(정규화하지 않아도 된다 — 해독이 정규화한다, UE와 같다)이다.
    float3 normal;
    float3 baseColor;
    float metallic;
    float specular;
    float roughness;
    float ambientOcclusion;
    // base pass가 더한 구운 확산의 휘도다(확산 색을 곱하기 전). 담지 않는 view를 해독하면 1이다.
    float indirectIrradiance;
    uint shadingModel;
    // 프리미티브 GBuffer 값(UE PerObjectGBufferData — 간접 그림자 표지, RS7)이다.
    float perObjectData;
    // D 칸 값(UE CustomData — 인코딩한 값 그대로, GBuffer D 모델이 아니면 0)이다.
    float4 customData;
    // 정적 조명 표지(B a의 GBufferStaticLightingMarksMask bit — 30.6.10절 RS7e4)다. 구운 조명이 없으면 0이고 Unlit은 늘 0이다.
    uint staticLightingMarks;
};

// 렌더 타깃 넷의 값이다(d는 D를 쓰는 머티리얼만 내보낸다).
struct GBufferTargets {
    float4 a;
    float4 b;
    float4 c;
    float4 d;
};

// UE EncodeSubsurfaceColor·ExtractSubsurfaceColor(DeferredShadingCommon.ush:204–207·1188–1191)다.
float3 EncodeSubsurfaceColor(float3 color) {
    return sqrt(saturate(color));
}

float3 DecodeSubsurfaceColor(float3 encoded) {
    return encoded * encoded;
}

// 표면의 D 칸 값이다(UE SetGBufferForShadingModel — ShadingModelsMaterial.ush:48–160, 표면은
// ApplyShadingModelSurfaceRules를 거친 값). GBuffer D 모델이 아니면 0이다. topNormal은 GBuffer A에 쓰는 픽셀
// 법선(양자화 전 — ClearCoat 아래 법선 차이의 기준)이다.
float4 EncodeGBufferCustomData(SurfaceAttributes surface, float3 topNormal) {
    if (surface.shadingModel == ShadingModelSubsurface || surface.shadingModel == ShadingModelTwoSidedFoliage) {
        return float4(EncodeSubsurfaceColor(surface.subsurfaceColor), surface.opacity);
    }

    if (surface.shadingModel == ShadingModelClearCoat) {
#if CLEAR_COAT_BOTTOM_NORMAL
        // UE ShadingModelsMaterial.ush:102–121 — CustomData.a = oct3.x, CustomData.z = oct3.y.
        const float2 bottom = EncodeClearCoatBottomNormal(surface.clearCoatBottomNormal, topNormal);
        return float4(surface.customData0, surface.customData1, bottom.y, bottom.x);
#else
        return float4(surface.customData0, surface.customData1, 0.0, 0.0);
#endif
    }

    if (surface.shadingModel == ShadingModelCloth) {
        return float4(EncodeSubsurfaceColor(surface.subsurfaceColor), surface.customData0);
    }

    if (surface.shadingModel == ShadingModelSubsurfaceProfile) {
        // UE EncodeSubsurfaceProfile(DeferredShadingCommon.ush:210–213) — 문턱 이하는 위 규칙이 이미
        // DefaultLit로 바꿨다.
        return float4(surface.subsurfaceProfile, 0.0, 0.0, surface.opacity);
    }

    if (surface.shadingModel == ShadingModelHair) {
        // UE ShadingModelsMaterial.ush:132–137(32.11절 RS9c): xy = octahedron(픽셀 법선 — hair tangent) × 0.5 + 0.5,
        // z = Backlit, w = 0.
        return float4(EncodeOctahedral(topNormal) * 0.5 + 0.5, surface.customData0, 0.0);
    }

    if (surface.shadingModel == ShadingModelEye) {
        // UE ShadingModelsMaterial.ush:148–196(IRIS_NORMAL 0 — 32.10절 RS9b5a): (profile, IrisPlaneNormal 팔면체
        // 코드, 1 − IrisMask).
        return float4(surface.subsurfaceProfile, surface.irisPlaneNormalCode, 1.0 - surface.customData0);
    }

    if (surface.shadingModel == ShadingModelToon) {
        // 네 바이트에 패턴 UV 12 bit씩과 profile 8 bit를 묶는다(ToonShading 6.4절).
        return UnpackRGBA8Unorm(
            PackToonPattern(float2(surface.customData0, surface.customData1), surface.subsurfaceProfile));
    }

    return float4(0.0, 0.0, 0.0, 0.0);
}

// A.a의 per-object 값(2 bit unorm)이다: bit 0 contact shadow 시전(Docs/Design/Renderer 34.2절 RS10e1), bit 1 자기 전용
// 물체별 그림자를 받음(53.3절).
float EncodeGBufferPerObjectData(bool castsContactShadow, bool selfShadowOnly) {
    return ((castsContactShadow ? 1.0 : 0.0) + (selfShadowOnly ? 2.0 : 0.0)) / 3.0;
}

bool GBufferSelfShadowOnly(float perObjectData) {
    return perObjectData > 0.5;
}

// GBuffer B r·g에 쓰는 metallic·specular다: Eye는 IrisDistance·specular(UE GBuffer.Metallic = IrisDistance — 32.10절
// RS9b5a), IRIS_NORMAL Eye는 caustic 법선 차이 코드(32.10.4절 RS9b5b), 나머지는 표면 값이다.
float GBufferStoredMetallic(SurfaceAttributes surface) {
    if (surface.shadingModel != ShadingModelEye) {
        return surface.metallic;
    }

#if IRIS_NORMAL
    return surface.irisCausticCode.x;
#else
    return surface.customData1;
#endif
}

float GBufferStoredSpecular(SurfaceAttributes surface) {
#if IRIS_NORMAL
    if (surface.shadingModel == ShadingModelEye) {
        return surface.irisCausticCode.y;
    }
#endif
    return surface.specular;
}

// return은 하나다 — FXC는 inline된 이른 return의 합류점에서 X4000(초기화 안 된 변수)을 낸다.
GBufferTargets EncodeGBuffer(GBufferData data, GBufferOcclusionStorage storage) {
    GBufferTargets targets;
    if (data.shadingModel == ShadingModelUnlit) {
        // UE SetGBufferForUnlit — 조명 pass가 B.a로 건너뛴다.
        targets.a = float4(0.0, 0.0, 0.0, 0.0);
        targets.b = float4(0.0, 0.0, 0.0, EncodeGBufferShadingModel(ShadingModelUnlit));
        targets.c = float4(0.0, 0.0, 0.0, 0.0);
        targets.d = float4(0.0, 0.0, 0.0, 0.0);
    } else {
        targets.a = float4(data.normal * 0.5 + 0.5, data.perObjectData);
        targets.b = float4(data.metallic, data.specular, data.roughness, EncodeGBufferShadingModel(data.shadingModel));
        targets.b.w = AddGBufferStaticLightingMarks(targets.b.w, data.staticLightingMarks);
        targets.c = float4(data.baseColor,
                           EncodeGBufferOcclusion(data.ambientOcclusion, data.indirectIrradiance, storage));
        targets.d = data.customData;
    }

    return targets;
}

// d는 D 칸 표본이다 — D가 없는 프레임은 호출자가 0을 넘긴다(그 프레임에 GBuffer D 모델 픽셀은 없다).
GBufferData DecodeGBuffer(float4 a, float4 b, float4 c, float4 d, GBufferOcclusionStorage storage) {
    GBufferData data;
    data.normal = normalize(a.xyz * 2.0 - 1.0);
    data.perObjectData = a.w;
    data.metallic = b.x;
    data.specular = b.y;
    data.roughness = b.z;
    data.shadingModel = DecodeGBufferShadingModel(b.w);
    data.baseColor = c.xyz;
    const float2 occlusion = DecodeGBufferOcclusion(c.w, storage);
    data.ambientOcclusion = occlusion.x;
    data.indirectIrradiance = occlusion.y;
    data.customData = ShadingModelUsesCustomData(data.shadingModel) ? d : float4(0.0, 0.0, 0.0, 0.0);
    data.staticLightingMarks = DecodeGBufferStaticLightingMarks(b.w);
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
    surface.clearCoatBottomNormal = data.normal;
    // D 칸을 표면 필드로 되돌린다(EncodeGBufferCustomData의 역).
    if (data.shadingModel == ShadingModelSubsurface || data.shadingModel == ShadingModelTwoSidedFoliage) {
        surface.subsurfaceColor = DecodeSubsurfaceColor(data.customData.rgb);
        surface.opacity = data.customData.a;
    } else if (data.shadingModel == ShadingModelClearCoat) {
        surface.customData0 = data.customData.x;
        surface.customData1 = data.customData.y;
#if CLEAR_COAT_BOTTOM_NORMAL
        // UE GetClearCoatBottomNormal — 위 법선은 GBuffer A에서 해독한 법선이다.
        surface.clearCoatBottomNormal = DecodeClearCoatBottomNormal(data.customData.wz, data.normal);
#endif
    } else if (data.shadingModel == ShadingModelCloth) {
        surface.subsurfaceColor = DecodeSubsurfaceColor(data.customData.rgb);
        surface.customData0 = data.customData.a;
    } else if (data.shadingModel == ShadingModelSubsurfaceProfile) {
        surface.subsurfaceProfile = data.customData.r;
        surface.opacity = data.customData.a;
    } else if (data.shadingModel == ShadingModelHair) {
        // Backlit만 되돌린다(조명은 GBuffer A 법선을 쓴다 — UE도 D.xy를 읽지 않는다).
        surface.customData0 = data.customData.z;
    } else if (data.shadingModel == ShadingModelEye) {
        // EncodeGBufferCustomData Eye의 역(IrisMask = 1 − D.a, IrisDistance = B r — 조명 metallic 0은
        // MakeShadingParameters가 정한다).
        surface.subsurfaceProfile = data.customData.r;
        surface.irisPlaneNormalCode = data.customData.yz;
        surface.customData0 = 1.0 - data.customData.a;
        surface.opacity = data.customData.a;
#if IRIS_NORMAL
        // B r·g는 caustic 법선 코드, 조명 specular는 0.25다(32.10.4절 RS9b5b — IrisDistance는 저장하지 않는다).
        surface.irisCausticCode = float2(data.metallic, data.specular);
        surface.specular = IrisNormalSpecular;
        surface.customData1 = 0.0;
#else
        surface.customData1 = data.metallic;
#endif
    } else if (data.shadingModel == ShadingModelToon) {
        const uint packed = PackRGBA8Unorm(data.customData);
        const float2 patternUv = UnpackToonPatternUv(packed);
        surface.customData0 = patternUv.x;
        surface.customData1 = patternUv.y;
        surface.subsurfaceProfile = UnpackToonProfile(packed);
    }

    return surface;
}
