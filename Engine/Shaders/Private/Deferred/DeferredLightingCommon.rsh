// Deferred 조명 pass PS들이 같이 쓰는 자원 이름·표면 해독이다(Docs/Design/Renderer 25.4절 RS2b). GBuffer 픽셀 조명
// (Deferred/DeferredLighting.rsf)과 closure 조명(Layered/LayeredClosureLighting.rsf — 넣기 전에 LAYERED_SLAB_SHADING을
// 1로 정의한다), Toon 조명(Deferred/DeferredToonLighting.rsf — 넣기 전에 TOON_SHADING을 1로 정의한다)이 넣는다.
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Generated/RendererShaders/DeferredLightingParameters.rsh"
#include "/Engine/Generated/RendererShaders/CloudShadowSamplingConstants.rsh"
#include "/Engine/Private/Fog/VolumetricCloudShadowSample.rsh"

#define DIRECT_LIGHTING_LIGHT_DATA forwardLight_lightData
#define DIRECT_LIGHTING_LIGHT_GRID forwardLight_lightGrid
#define DIRECT_LIGHTING_SHADOW_ATLAS forwardLight_shadowAtlas
#define DIRECT_LIGHTING_SHADOW_SAMPLER forwardLight_shadowAtlasSampler
#define SUBSURFACE_PROFILE_ATLAS forwardLight_subsurfaceProfileAtlas
#define TOON_PROFILE_ATLAS forwardLight_toonProfileAtlas
#define SPECULAR_PROFILE_ATLAS forwardLight_specularProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS forwardLight_lightProfileAtlas
#define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER forwardLight_lightProfileAtlasSampler
#define DIRECT_LIGHTING_RECT_ATLAS forwardLight_rectLightAtlas
#define DIRECT_LIGHTING_RECT_ATLAS_SAMPLER forwardLight_rectLightAtlasSampler
#define DIRECT_LIGHTING_VIRTUAL_SHADOW_PAGES forwardLight_virtualShadowPages
#define DIRECT_LIGHTING_VIRTUAL_SHADOW_POOL forwardLight_virtualShadowPool
#define DIRECT_LIGHTING_VIRTUAL_SHADOWS 1
#define DIRECT_LIGHTING_VIRTUAL_SHADOW_MASKS 1
// UE Deferred 수신자 bias(26.7절 — Forward+는 쓰지 않는다).
#define DIRECT_LIGHTING_RECEIVER_BIAS 1
// UE USE_TRANSMISSION — profile 픽셀의 투과 광원 투과(32.6.19절 — Forward+는 UE FORWARD_SHADING처럼 쓰지 않는다).
#define DIRECT_LIGHTING_TRANSMISSION 1
// UE SUPPORT_CONTACT_SHADOWS — 광원별 pass 광원의 contact shadow(34.2절 RS10e — Forward+·반투명은 없다, UE).
#define DIRECT_LIGHTING_CONTACT_SHADOWS 1
// 광선 추적 그림자(Docs/Design/RayScene 7.2절)다. 하드웨어 광선 추적이 있는 형식만 마스크를 만든다.
#if ROCKS_FEATURE_RAY_QUERY
#define DIRECT_LIGHTING_RAY_SHADOWS 1
#define DIRECT_LIGHTING_RAY_SHADOW_MASK rayShadowMask
#endif
// 물체별 반투명 그림자 받기(52.12절 TLV6c4 — UE TShadowProjectionFromTranslucencyPS)다.
#define DIRECT_LIGHTING_TRANSLUCENT_SHADOWS 1
#define CONTACT_SHADOW_DEPTH sceneDepth
#define CONTACT_SHADOW_GBUFFER_A gbufferA
#define CONTACT_SHADOW_GBUFFER_B gbufferB
#define CONTACT_SHADOW_ORTHOGRAPHIC() DeferredIsOrthographicView()
// 대기 광원 directional의 표면 구름 그림자(44.5d절 VC4b3 — UE USE_CLOUD_TRANSMITTANCE, Forward+는 쓰지 않는다)다.
#define DIRECT_LIGHTING_CLOUD_SHADOW 1
// 대기 광원의 화소별 대기 투과율(53.6절 — UE USE_ATMOSPHERE_TRANSMITTANCE)이다.
#define DIRECT_LIGHTING_ATMOSPHERE_TRANSMITTANCE 1
// 이종 볼륨 Beer 그림자(47.5e절 HV6a — UE RenderVolumetricShadowMaskForLight)다.
#define DIRECT_LIGHTING_HETEROGENEOUS_VOLUME_SHADOW 1

// 직교 투영인가(UE IsOrthoProjection — viewToClip._44 ≥ 1)다. contact shadow 길이도 읽는다.
bool DeferredIsOrthographicView() {
    return viewToClip._44 >= 1.0;
}

#include "/Engine/Private/Lighting/DirectLighting.rsh"
// Radia view의 불투명 표면은 sky 확산을 화면 간접광으로 받는다(37.5m절 6).
#define SKY_LIGHTING_DIFFUSE_FROM_SCREEN 1
// 반사 capture와 sky 반사도 화면 간접광의 거친 반사로 바꾼다(37.5o절 4.3).
#define SKY_LIGHTING_SPECULAR_FROM_SCREEN 1
#define SKY_LIGHTING_CUBE forwardLight_skyLightCube
#define SKY_LIGHTING_CUBE_SAMPLER forwardLight_skyLightCubeSampler
#define SKY_LIGHTING_IRRADIANCE forwardLight_skyIrradiance
#define SKY_LIGHTING_PREINTEGRATED_GF forwardLight_preintegratedGf
#define REFLECTION_CAPTURES_CUBE_ARRAY forwardLight_reflectionCubeArray
#define REFLECTION_CAPTURES_CUBE_ARRAY_SAMPLER forwardLight_reflectionCubeArraySampler
#include "/Engine/Private/Lighting/SkyLighting.rsh"
#include "/Engine/Private/Lighting/ScreenIndirectDiffuse.rsh"
#include "/Engine/Private/Lighting/CaptureFaceSurface.rsh"
#include "/Engine/Private/Deferred/GBufferEncoding.rsh"
#include "/Engine/Private/Deferred/GBufferViewOcclusion.rsh"
#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Common/ViewMode.rsh"
#include "/Engine/Private/StaticLighting/StaticLightingMarks.rsh"
#if LAYERED_SLAB_SHADING
#include "/Engine/Private/Layered/LayeredStaticLightingState.rsh"
#endif

// 화면 AO(30.4절 RS7c1 — R, 장면 크기. 꺼지면 1×1 흰 텍스처라 좌표를 크기 안으로 자른다 — UE는 bilinear
// BufferUV 표본이지만 같은 크기 1:1이라 Load와 같다)다.
float DeferredScreenAmbientOcclusion(int2 pixel) {
    uint width = 0u;
    uint height = 0u;
    screenAmbientOcclusion.GetDimensions(width, height);
    return screenAmbientOcclusion.Load(int3(min(pixel, int2(width, height) - int2(1, 1)), 0)).r;
}

// GBuffer D(32.3절 RS9a1)다. D 모델 픽셀만 분기 안에서 읽고 좌표는 크기 안으로 자른다(D가 없는 view는 1×1 0 —
// 범위 밖 Load는 Vulkan·GL에서 정의되지 않는다). 나머지 모델은 0이다(UE HasCustomGBufferData ? D : 0).
float4 DeferredGBufferCustomData(uint shadingModel, int2 pixel) {
    float4 customData = float4(0.0, 0.0, 0.0, 0.0);
#if !LAYERED_SLAB_SHADING
    // closure 조명은 모델 값을 단어에서 읽는다(D 자리를 단어 배열이 쓴다).
    [branch] if (ShadingModelUsesCustomData(shadingModel)) {
        uint width = 0u;
        uint height = 0u;
        uint layers = 0u;
        gbufferD.GetDimensions(width, height, layers);
        customData = gbufferD.Load(int4(min(pixel, int2(width, height) - int2(1, 1)), GBufferCustomDataLayer, 0));
    }
#endif

    return customData;
}

// 정적 그림자 채널 넷(GBuffer E — 30.6.7절 RS7e2b)이다. 채널을 갖는 표지의 화소만 읽는다(표지가 없는 화소는 뒤에 그린 물체가
// 남긴 값일 수 있다). E가 없는 형식의 view에서는 mask를 쓰는 광원이 없어 값이 쓰이지 않는다.
float4 DeferredStaticShadows(uint marks, int2 pixel) {
#if LAYERED_SLAB_SHADING
    // closure 조명은 D와 E 자리를 단어 배열이 쓰므로 그 끝 장에서 읽는다.
    return LoadLayeredStaticShadows(layeredSurface, marks, uint2(pixel));
#else
    float4 shadows = float4(1.0, 1.0, 1.0, 1.0);
    [branch] if ((marks & GBufferStaticLightingMarksMask) != 0u) {
        uint width = 0u;
        uint height = 0u;
        uint layers = 0u;
        gbufferD.GetDimensions(width, height, layers);
        if (layers > GBufferStaticShadowLayer) {
            shadows = gbufferD.Load(int4(pixel, GBufferStaticShadowLayer, 0));
        }
    }

    return shadows;
#endif
}

// 이 pass가 조명하지 않는 픽셀이다: 하늘, Unlit, 그리고 closure마다 평가하는 pass가 맡는 픽셀(LayeredSurface 8.7절 —
// LAYERED_SLAB_SHADING이면 반대로 그 픽셀만 조명한다)과 Toon 픽셀(ToonShading 6.5절 — TOON_SHADING이면 반대로 Toon
// 픽셀만 조명한다)이다. 진입점이 먼저 걸러낸다. 해독 함수에 조기 return을 두면 FXC가 struct를 초기화되지 않은 값으로 본다(X4000).
bool DeferredPixelSkipped(float4 svPosition) {
    const int3 pixel = int3(int2(svPosition.xy), 0);
    if (!(sceneDepth.Load(pixel) > 0.0)) {
        return true;
    }

    const float packedModel = gbufferB.Load(pixel).w;
    const uint shadingModel = DecodeGBufferShadingModel(packedModel);
    return shadingModel == ShadingModelUnlit || IsGBufferLayeredPixel(packedModel) != (LAYERED_SLAB_SHADING != 0) ||
           (shadingModel == ShadingModelToon) != (TOON_SHADING != 0);
}

// 진입점(조명·반사 합성)들이 같이 쓰는 픽셀 해독이다(DeferredPixelSkipped가 거짓인 픽셀).
struct DeferredPixel {
    GBufferData gbuffer;
    SurfaceAttributes surface;
    DirectLightingSurface lit;
    float3 position;
    float3 cameraVector;
    float screenAo;
    bool scattering;
};

DeferredPixel DecodeDeferredPixel(float4 svPosition) {
    DeferredPixel out_;
    const int3 pixel = int3(int2(svPosition.xy), 0);
    const float depth = sceneDepth.Load(pixel);
    const float4 encodedB = gbufferB.Load(pixel);
    const float4 customData = DeferredGBufferCustomData(DecodeGBufferShadingModel(encodedB.w), pixel.xy);
    const GBufferData gbuffer = DecodeGBuffer(gbufferA.Load(pixel), encodedB, gbufferC.Load(pixel), customData,
                                              ViewGBufferOcclusion());
    // 픽셀 중심 → view 사각형 안 ndc(위가 +y) → clip → translated world.
    const float2 viewUv = (svPosition.xy - viewRectMin) * invRenderSize;
    const float4 clip = float4(viewUv.x * 2.0 - 1.0, 1.0 - viewUv.y * 2.0, depth, 1.0);
    const float4 homogeneous = mul(clip, clipToTranslatedWorld);
    const float3 position = homogeneous.xyz / homogeneous.w;
    const float3 viewForward =
        float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z);
    // 카메라는 translated world 원점이다.
    const float3 cameraVector = DeferredIsOrthographicView() ? -viewForward : normalize(-position);

    DirectLightingSurface lit;
    lit.translatedWorldPosition = position;
    lit.normal = gbuffer.normal;
    lit.cameraVector = cameraVector;
    lit.svPosition = svPosition;
    SurfaceAttributes surface = GBufferSurfaceAttributes(gbuffer);
    lit.shading = MakeShadingParameters(surface);
    lit.shading.objectShadowReceiver =
        GBufferSelfShadowOnly(gbuffer.perObjectData) ? ObjectShadowReceiverSelf : ObjectShadowReceiverInset;
    lit.shading.staticShadows = DeferredStaticShadows(gbuffer.staticLightingMarks, pixel.xy);
    ApplyStaticLightingMarks(lit.shading, gbuffer.staticLightingMarks);
    lit.shading.indirectIrradiance = gbuffer.indirectIrradiance;
    // 산란 켬 view의 profile 픽셀은 base color 1이다(UE DeferredShadingCommon.ush:1151–1156 — F0는 위에서 실제 base
    // color로 만들었다, sky 확산 색·AO multi-bounce도 이 값).
    const bool scattering = ShadingModelUsesSubsurfaceProfile(gbuffer.shadingModel) &&
                            (viewFlags & SubsurfaceViewScattering) != 0u;
    if (scattering) {
        lit.shading.baseColor = float3(1.0, 1.0, 1.0);
        lit.shading.diffuseColor = float3(1.0, 1.0, 1.0) * (1.0 - lit.shading.metallic);
    }

    // 보기 모드 재정의(42.5b절 RN6b — UE GBuffer 해독 DeferredShadingCommon.ush:1160–1165)다.
    ApplyViewModeShadingOverride(lit.shading);
#if TOON_SHADING
    ApplyToonSurface(lit.shading, surface);
#endif
    if (IsCaptureFaceView()) {
        ApplyCaptureFaceSurface(lit.shading);
        surface.roughness = 1.0;
    }

    // 그림자 없는 광원은 화면 AO를 곱한다(UE SurfaceShadow 시작값 — 30.4절 개정 121).
    const float screenAo = DeferredScreenAmbientOcclusion(pixel.xy);
    lit.ambientOcclusion = screenAo;
    lit.gbufferAmbientOcclusion = gbuffer.ambientOcclusion;
    out_.gbuffer = gbuffer;
    out_.surface = surface;
    out_.lit = lit;
    out_.position = position;
    out_.cameraVector = cameraVector;
    out_.screenAo = screenAo;
    out_.scattering = scattering;
    return out_;
}

// SSR 텍스처 texel이다(SSR 없는 view는 1×1 0 — 크기 안으로 자른다).
int2 DeferredSsrTexel(float4 svPosition) {
    uint width = 0u;
    uint height = 0u;
    screenSpaceReflections.GetDimensions(width, height);
    return min(int2(svPosition.xy), int2(width, height) - int2(1, 1));
}

// 화면 반사(rgb는 preExposure 곱, a는 덮는 비율)다. voxel 반사(36.4d절 VC6 — premultiplied, 모드 2가 아니면 0)를 SSR 뒤
// 층으로 얹는다(UE CompositeReflections 꼴 — 반사 capture·sky 반사는 남은 (1 − a)만큼).
float4 DeferredScreenReflections(float4 svPosition) {
    const float4 ssr = screenSpaceReflections.Load(int3(DeferredSsrTexel(svPosition), 0));
    uint voxelWidth = 0u;
    uint voxelHeight = 0u;
    screenVoxelSpecular.GetDimensions(voxelWidth, voxelHeight);
    const float4 voxelSpecular =
        screenVoxelSpecular.Load(int3(min(int2(svPosition.xy), int2(voxelWidth, voxelHeight) - int2(1, 1)), 0));
    return ssr + (1.0 - ssr.a) * float4(voxelSpecular.rgb * preExposure, voxelSpecular.a);
}
