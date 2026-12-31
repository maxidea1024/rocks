// 머티리얼 pass의 scene 공급 함수다(Docs/Design/Renderer 28.7절 RS5f). 공급 기능 SCENE의 함수형 문맥
// 값(MaterialPass<이름>) 13개를 정의한다(생성 표 MaterialContext.rsh — 머티리얼 계약은 MaterialSchema
// MaterialContextValueTable). MATERIAL_SUPPLY_SCENE을 정의한 pass(투명 TranslucentPass.rsf, 굴절 누적
// DistortionPass.rsf, Forward+ 불투명 ForwardOpaquePass.rsf — DBuffer 조회만, 28.7.2절)만
// MeshPassCommon.rsh가 MaterialPassSupply.rsh 뒤에 include한다.
//
// 자원은 메시 pass 파라미터(MeshPassParameters)다: sceneDepth(reversed-Z, 1표본 — MSAA view는 resolve된
// 깊이, 정수 Load = UE point clamp 표본), sceneColorCopy(부호화 RGBA8 복사본 — bilinear clamp 짝
// 샘플러, 굴절 누적 pass는 1×1 검정이라 SceneColor가 0 — UE distortion pass에 SceneColorCopy가 없는
// 것과 같은 결과), sceneGBufferA–D(Deferred view의 GBuffer, 그 밖은 1×1 검정 — 정수 Load),
// sceneAmbientOcclusion(화면 AO, 없으면 흰 1×1 — 정수 Load), sceneCustomDepth·sceneCustomStencil(custom
// depth, 없으면 0인 1×1 — 정수 Load, 51.9.5절). 식과 UE 근거는 28.7절·28.7.1절이고 CPU 기준은 C++
// Renderer/SceneSupply.h다.
//
// UE 함수 경계를 그대로 둔다: ViewportUvToBufferUv(UE ViewportUVToBufferUV — clamp 없음)와
// ClampToBufferBilinear(UE ClampSceneTextureUV 비-PP 갈래)는 helper이고 문맥 함수는 계약대로 조합한다.
//
// DBuffer 조회(28.7.2절 RS5f2b)는 pass 원문이 MATERIAL_SUPPLY_DBUFFER도 정의했을 때만이다(Forward+와 다층
// 표면 base pass — 메시 pass 파라미터 dbufferA·B·C, decal이 없는 view는 clear 값의 1×1). 그 밖의 scene 공급
// pass는 생성 표 기본값 (0, 0, 0, 1)이다(번역기가 투명 머티리얼의 DBuffer 노드를 막는다).
//
// decal pass(53.7절, Decal/DecalCommon.rsh — MATERIAL_PASS_DECAL)는 SceneDepth·CustomDepth·CustomStencil·
// WorldNormal만 낸다(번역기가 다른 id를 막는다). GBuffer 법선을 읽지 못하는 단계의 WorldNormal은 깊이로
// 되살린 면 법선이다(Decal/DecalSceneDepth.rsh).
#pragma once

#ifndef MATERIAL_SUPPLY_DBUFFER
#define MATERIAL_SUPPLY_DBUFFER 0
#endif

// 1이면 sceneDepth가 물을 그리기 전의 깊이다(물 pass만 — 32.13.6절).
#ifndef MATERIAL_PASS_SCENE_DEPTH_WITHOUT_WATER
#define MATERIAL_PASS_SCENE_DEPTH_WITHOUT_WATER 0
#endif

#include "/Engine/Shared/ShadingModelDefinitions.h"
#include "/Engine/Shared/SceneSupplyLayout.h"
// GBuffer 해독은 shading model 칸만 쓴다. GBuffer 인코딩 전체(Deferred/GBufferEncoding.rsh)는 ClearCoat 아래
// 법선 설정을 기본값으로 정의해 버려 이 파일(생성 Material.rsh 앞)이 include하면 안 된다.
#include "/Engine/Private/BasePass/MaterialPassView.rsh"
#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"
#include "/Engine/Private/Deferred/GBufferViewOcclusion.rsh"
#include "/Engine/Private/Translucency/SceneColorEncoding.rsh"
#include "/Engine/Private/Common/DeviceDepth.rsh"
#if MATERIAL_SUPPLY_DBUFFER
#include "/Engine/Shared/DecalDefinitions.h"
#include "/Engine/Private/Decal/DBufferDecode.rsh"
#endif

// UE View.ScreenPositionScaleBias다: NDC → buffer UV = ndc × xy + wz.
float4 MaterialPassScreenPositionScaleBias() {
    return float4(MaterialPassRenderSize.x * invBufferSize.x * 0.5, -MaterialPassRenderSize.y * invBufferSize.y * 0.5,
                  (MaterialPassRenderSize.y * 0.5 + MaterialPassViewRectMin.y) * invBufferSize.y,
                  (MaterialPassRenderSize.x * 0.5 + MaterialPassViewRectMin.x) * invBufferSize.x);
}

// UE View.BufferBilinearUVMinMax다(view 사각형 안 texel 중심 범위).
float4 MaterialPassBufferBilinearUvMinMax() {
    return float4((MaterialPassViewRectMin + 0.5) * invBufferSize, (MaterialPassViewRectMin + MaterialPassRenderSize - 0.5) * invBufferSize);
}

// UE ScreenAlignedPosition이다.
float2 MaterialPassScreenAlignedUvOf(float4 screenPosition) {
    const float4 scaleBias = MaterialPassScreenPositionScaleBias();
    return screenPosition.xy / screenPosition.w * scaleBias.xy + scaleBias.wz;
}

// UE CalcScreenUVFromOffsetFraction이다(NDC를 ±0.999로 자른다 — view 사각형 clamp가 아니다).
float2 MaterialPassScreenUvFromOffsetFractionOf(float4 screenPosition, float2 offsetFraction) {
    const float4 scaleBias = MaterialPassScreenPositionScaleBias();
    const float2 ndc = screenPosition.xy / screenPosition.w;
    const float2 ndcOffset = offsetFraction * float2(SceneScreenUvOffsetNdcScaleX, SceneScreenUvOffsetNdcScaleY);
    return clamp(ndc + ndcOffset, -SceneScreenUvOffsetNdcLimit, SceneScreenUvOffsetNdcLimit) * scaleBias.xy +
           scaleBias.wz;
}

// UE ViewportUVToBufferUV다(clamp 없음).
float2 MaterialPassViewportUvToBufferUv(float2 viewportUv) {
    return (viewportUv * MaterialPassRenderSize + MaterialPassViewRectMin) * invBufferSize;
}

// UE ClampSceneTextureUV(비-PP 갈래)다.
float2 MaterialPassClampToBufferBilinear(float2 bufferUv) {
    const float4 bounds = MaterialPassBufferBilinearUvMinMax();
    return clamp(bufferUv, bounds.xy, bounds.zw);
}

// device Z → view 깊이다(UE ConvertFromDeviceZ — View.invDeviceZToWorldZTransform).
float MaterialPassConvertFromDeviceZ(float deviceZ) {
    return ConvertFromDeviceZ(deviceZ);
}

// point clamp 표본의 texel이다(texel floor(uv × 크기)를 [0, 크기 − 1]로 — UE SF_Point·AM_Clamp).
int3 MaterialPassScenePointTexel(float2 bufferUv, uint width, uint height) {
    const int2 size = int2(width, height);
    return int3(clamp(int2(floor(bufferUv * float2(size))), int2(0, 0), size - int2(1, 1)), 0);
}

// UE CalcSceneDepth다: point clamp 표본 = 정수 Load다.
float MaterialPassSceneDepthAtUv(float2 bufferUv) {
    uint width = 0u;
    uint height = 0u;
    sceneDepth.GetDimensions(width, height);
    return MaterialPassConvertFromDeviceZ(sceneDepth.Load(MaterialPassScenePointTexel(bufferUv, width, height)));
}

#if MATERIAL_PASS_SCENE_DEPTH_WITHOUT_WATER
// 표본 넷이 view 사각형 밖을 읽지 않게 두는 안쪽 여백(texel)이다(UE GetSingleLayerWaterRefractionUVMinMax).
static const float MaterialPassWithoutWaterGuardBand = 0.55;

// UE WaterSampleSceneDepthWithoutWater다: device Z를 bilinear로 섞은 뒤 view 깊이로 바꾼다. 정수 Load 넷이
// bilinear clamp 표본과 같다.
float MaterialPassSceneDepthWithoutWaterAtUv(float2 bufferUv) {
    const float2 minimumUv = (MaterialPassViewRectMin + MaterialPassWithoutWaterGuardBand) * invBufferSize;
    const float2 maximumUv = (MaterialPassViewRectMin + MaterialPassRenderSize - MaterialPassWithoutWaterGuardBand) * invBufferSize;
    uint width = 0u;
    uint height = 0u;
    sceneDepth.GetDimensions(width, height);
    const float2 position = clamp(bufferUv, minimumUv, maximumUv) * float2(width, height) - 0.5;
    const int2 base = int2(floor(position));
    const float2 f = position - float2(base);
    const int2 last = int2(width, height) - int2(1, 1);
    const int2 low = clamp(base, int2(0, 0), last);
    const int2 high = clamp(base + int2(1, 1), int2(0, 0), last);
    const float top = lerp(sceneDepth.Load(int3(low.x, low.y, 0)), sceneDepth.Load(int3(high.x, low.y, 0)), f.x);
    const float bottom = lerp(sceneDepth.Load(int3(low.x, high.y, 0)), sceneDepth.Load(int3(high.x, high.y, 0)), f.x);
    return MaterialPassConvertFromDeviceZ(lerp(top, bottom, f.y));
}
#endif

// UE CalcSceneAO다(화면 AO r — point clamp, SceneTexturesCommon.ush:148–155).
float MaterialPassSceneAmbientOcclusionAtUv(float2 bufferUv) {
    uint width = 0u;
    uint height = 0u;
    sceneAmbientOcclusion.GetDimensions(width, height);
    return sceneAmbientOcclusion.Load(MaterialPassScenePointTexel(bufferUv, width, height)).r;
}

// UE CalcSceneCustomDepth다(point clamp — custom depth가 없는 view는 먼 깊이).
float MaterialPassSceneCustomDepthAtUv(float2 bufferUv) {
    uint width = 0u;
    uint height = 0u;
    sceneCustomDepth.GetDimensions(width, height);
    return MaterialPassConvertFromDeviceZ(
        sceneCustomDepth.Load(MaterialPassScenePointTexel(bufferUv, width, height)));
}

// UE CalcSceneCustomStencil이다(정수 0–255를 실수로 — 스텐실 view의 값은 G 채널).
float MaterialPassSceneCustomStencilAtUv(float2 bufferUv) {
    uint width = 0u;
    uint height = 0u;
    sceneCustomStencil.GetDimensions(width, height);
    return float(sceneCustomStencil.Load(MaterialPassScenePointTexel(bufferUv, width, height)).g);
}

// GBuffer 넷의 point 표본이다(UE GetGBufferData — PointClampSampler). D는 1×1일 수 있어 크기를 따로
// 읽는다.
struct MaterialPassSceneGBufferSample {
    float4 a;
    float4 b;
    float4 c;
    float4 d;
};

MaterialPassSceneGBufferSample MaterialPassSceneGBufferAtUv(float2 bufferUv) {
    MaterialPassSceneGBufferSample sample;
    uint width = 0u;
    uint height = 0u;
    sceneGBufferA.GetDimensions(width, height);
    const int3 texel = MaterialPassScenePointTexel(bufferUv, width, height);
    sample.a = sceneGBufferA.Load(texel);
    sample.b = sceneGBufferB.Load(texel);
    sample.c = sceneGBufferC.Load(texel);
    uint layers = 0u;
    sceneGBufferD.GetDimensions(width, height, layers);
    sample.d = sceneGBufferD.Load(
        int4(MaterialPassScenePointTexel(bufferUv, width, height).xy, GBufferCustomDataLayer, 0));
    return sample;
}

// 1 << bit가 mask에 있는가다.
bool MaterialPassSceneInMask(uint mask, uint bit) {
    return bit < 32u && ((mask >> bit) & 1u) != 0u;
}

// UE GetShadingModelColor다(Shared/SceneSupplyLayout.h 표, 그 밖은 흰색).
float3 MaterialPassSceneShadingModelColor(uint shadingModel) {
    return shadingModel < SceneShadingModelColorCount ? SceneShadingModelColors[shadingModel] : float3(1.0, 1.0, 1.0);
}

// GBuffer id의 값이다(UE DecodeGBufferData(bGetNormalizedNormal 거짓)와 SceneTextureLookup 비-Substrate
// 갈래 — MaterialTemplate.ush:3391–3418, 28.7.1절). Rocks DecodeGBuffer는 법선을 정규화하므로 쓰지
// 않는다. 투명 pass라 SubsurfaceProfile 색 조정이 없다(UE MATERIALBLENDING_TRANSLUCENT).
float4 MaterialPassSceneGBufferLookup(uint sceneTextureId, MaterialPassSceneGBufferSample sample) {
    const float3 normal = sample.a.xyz * 2.0 - 1.0;
    const uint shadingModel = DecodeGBufferShadingModel(sample.b.w);
    const float storedSpecular = sample.b.y;
    const float3 baseColor = sample.c.rgb;
    // UE IsEyeModel이면 metallic 0이다(Stored 값은 그 전).
    const float metallic = shadingModel == SHADINGMODEL_EYE ? 0.0 : sample.b.x;
    const float specular = storedSpecular;
    const float4 customData =
        MaterialPassSceneInMask(SHADINGMODEL_CUSTOM_DATA_MASK, shadingModel) ? sample.d : float4(0.0, 0.0, 0.0, 0.0);
    const float3 specularColor = lerp((SceneGBufferDielectricF0Scale * specular).xxx, baseColor, metallic);
    const float3 diffuseColor = baseColor - baseColor * metallic;

    if (sceneTextureId == SceneTextureIdDiffuseColor) {
        return float4(diffuseColor, 0.0);
    }

    if (sceneTextureId == SceneTextureIdSpecularColor) {
        return float4(specularColor, 0.0);
    }

    if (sceneTextureId == SceneTextureIdSubsurfaceColor) {
        return MaterialPassSceneInMask(SceneSubsurfaceModelMask, shadingModel)
                   ? float4(customData.rgb * customData.rgb, customData.a)
                   : customData;
    }

    if (sceneTextureId == SceneTextureIdBaseColor || sceneTextureId == SceneTextureIdStoredBaseColor) {
        return float4(baseColor, 0.0);
    }

    if (sceneTextureId == SceneTextureIdSpecular) {
        return specular.xxxx;
    }

    if (sceneTextureId == SceneTextureIdMetallic) {
        return metallic.xxxx;
    }

    if (sceneTextureId == SceneTextureIdWorldNormal) {
        return float4(normal, 0.0);
    }

    if (sceneTextureId == SceneTextureIdOpacity) {
        return customData.aaaa;
    }

    if (sceneTextureId == SceneTextureIdRoughness) {
        return sample.b.zzzz;
    }

    if (sceneTextureId == SceneTextureIdMaterialAO) {
        // 구운 조명이 있는 view의 GBuffer에는 AO가 없다(30.6.8절 RS7e3 — UE도 1이다).
        return DecodeGBufferOcclusion(sample.c.a, ViewGBufferOcclusion()).xxxx;
    }

    if (sceneTextureId == SceneTextureIdShadingModelColor) {
        return float4(MaterialPassSceneShadingModelColor(shadingModel), 1.0);
    }

    if (sceneTextureId == SceneTextureIdShadingModelId) {
        return float4((float)shadingModel, 0.0, 0.0, 0.0);
    }

    if (sceneTextureId == SceneTextureIdStoredSpecular) {
        return float4(storedSpecular.xxx, 0.0);
    }

    // WorldTangent·Anisotropy(GBuffer F 없음)·IsFirstPerson(선택 출력 mask 없음)·DecalMask·Velocity는 0이다.
    return float4(0.0, 0.0, 0.0, 0.0);
}

// UE DecodeSceneColorAndAlpharForMaterialNode다(bilinear clamp — 짝 샘플러).
float4 MaterialPassSceneColorAtUv(float2 bufferUv) {
    return SceneColorCopyDecode(sceneColorCopy.Sample(sceneColorCopySampler, bufferUv), oneOverPreExposure);
}

// UE GetSceneTextureUV다: 정점은 ScreenAlignedPosition(GetScreenPosition), 픽셀은 SvPositionToBufferUV다.
float2 MaterialPassSceneTextureDefaultUvOf(MaterialVertexInputs c) {
    return MaterialPassScreenAlignedUvOf(c.screenPosition);
}

float2 MaterialPassSceneTextureDefaultUvOf(MaterialInputs c) {
    return c.svPosition.xy * invBufferSize;
}

// UE SceneTextureLookup이다. SceneDepth는 깊이를 네 채널에 복제한다(UE float → float4 암묵 변환),
// CustomDepth·CustomStencil은 custom depth pass의 값을 복제한다(없으면 먼 깊이와 0), AmbientOcclusion은
// 화면 AO를 복제한다, SeparateTranslucency는 1이다(UE "todo" 값), GBuffer id는 묶인 GBuffer의 해독
// 값이다(Forward+ view는 1×1 검정이라 UE 대체 값 — 28.7.1절), 나머지는 0이다. 모든 표본은 UE처럼
// filtered와 무관한 point다.
#if MATERIAL_PASS_DECAL
// decal이 읽는 world 법선이다. 저장된 법선이 있으면 그 값(w 0), 없으면 면 법선(w 1)이다. DBuffer decal은
// GBuffer 앞이라 늘 면 법선이고, GBuffer A를 묶지 못한 pass는 검정을 묶는다.
float4 MaterialPassDecalWorldNormalAt(float2 bufferUv) {
    uint width = 0u;
    uint height = 0u;
    float4 result = float4(0.0, 0.0, 0.0, 1.0);
#if DECAL_RENDERSTAGE != DECAL_RENDERSTAGE_BEFOREBASEPASS
    sceneGBufferA.GetDimensions(width, height);
    const float3 stored = sceneGBufferA.Load(MaterialPassScenePointTexel(bufferUv, width, height)).rgb;
    const bool written = any(stored != 0.0);
    result = written ? float4(stored * 2.0 - 1.0, 0.0) : result;
    [branch] if (!written)
#endif
    {
        sceneDepth.GetDimensions(width, height);
        result.xyz = DecalGeometricNormal(MaterialPassScenePointTexel(bufferUv, width, height).xy);
    }

    return result;
}

float4 MaterialPassSceneTextureLookupAt(float2 bufferUv, uint sceneTextureId, bool filtered) {
    if (sceneTextureId == SceneTextureIdSceneDepth) {
        return MaterialPassSceneDepthAtUv(bufferUv).xxxx;
    }

    if (sceneTextureId == SceneTextureIdCustomDepth) {
        return MaterialPassSceneCustomDepthAtUv(bufferUv).xxxx;
    }

    if (sceneTextureId == SceneTextureIdCustomStencil) {
        return MaterialPassSceneCustomStencilAtUv(bufferUv).xxxx;
    }

    if (sceneTextureId == SceneTextureIdWorldNormal) {
        return MaterialPassDecalWorldNormalAt(bufferUv);
    }

    return float4(0.0, 0.0, 0.0, 0.0);
}
#else
float4 MaterialPassSceneTextureLookupAt(float2 bufferUv, uint sceneTextureId, bool filtered) {
    if (sceneTextureId == SceneTextureIdSceneDepth) {
        return MaterialPassSceneDepthAtUv(bufferUv).xxxx;
    }

    if (sceneTextureId == SceneTextureIdCustomDepth) {
        return MaterialPassSceneCustomDepthAtUv(bufferUv).xxxx;
    }

    if (sceneTextureId == SceneTextureIdCustomStencil) {
        return MaterialPassSceneCustomStencilAtUv(bufferUv).xxxx;
    }

    if (sceneTextureId == SceneTextureIdAmbientOcclusion) {
        return MaterialPassSceneAmbientOcclusionAtUv(bufferUv).xxxx;
    }

    if (sceneTextureId == SceneTextureIdSeparateTranslucency) {
        return float4(1.0, 1.0, 1.0, 1.0);
    }

    if (MaterialPassSceneInMask(SceneTextureGBufferMask, sceneTextureId)) {
        return MaterialPassSceneGBufferLookup(sceneTextureId, MaterialPassSceneGBufferAtUv(bufferUv));
    }

    return float4(0.0, 0.0, 0.0, 0.0);
}
#endif

// UE MaterialExpressionDBufferTextureLookup이 decal을 받지 않는 그리기·없는 색인에 내는 값이다.
#define MaterialPassDBufferNone float4(0.0, 0.0, 0.0, 1.0)

#if MATERIAL_SUPPLY_DBUFFER
// UE MaterialExpressionDBufferTextureLookup이다(28.7.2절): decal을 받는 그리기만 DBuffer A·B·C를 point
// clamp로 읽어(UE PixelPos = BufferUV × 크기 — 세 target을 늘 읽는 0x07 mask 갈래) 해독하고 색인의
// 값을 낸다. 해독은 base pass 적용과 같은 DecodeDBufferData다.
float4 MaterialPassDBufferTextureLookupAt(float2 bufferUv, uint dbufferIndex) {
    if ((MeshDraw.drawFlags & MESH_DRAW_FLAG_RECEIVES_DECALS) == 0u) {
        return MaterialPassDBufferNone;
    }

    uint width = 0u;
    uint height = 0u;
    dbufferA.GetDimensions(width, height);
    const int3 texel = MaterialPassScenePointTexel(bufferUv, width, height);
    return SelectDBufferValue(
        DecodeDBufferData(dbufferA.Load(texel), dbufferB.Load(texel), dbufferC.Load(texel)), dbufferIndex);
}
#endif

#define MaterialPassScreenAlignedUv(c) MaterialPassScreenAlignedUvOf((c).screenPosition)
#define MaterialPassScreenUvFromOffsetFraction(c, a0) MaterialPassScreenUvFromOffsetFractionOf((c).screenPosition, (a0))
#define MaterialPassBufferUvFromViewportUv(c, a0) \
    MaterialPassClampToBufferBilinear(MaterialPassViewportUvToBufferUv((a0)))
#define MaterialPassSceneDepthAt(c, a0) MaterialPassSceneDepthAtUv((a0))
#define MaterialPassSceneColorAt(c, a0) MaterialPassSceneColorAtUv((a0))
// UE MaterialExpressionSceneDepthWithoutWater다: 물 pass는 물 없는 깊이, 그 밖의 pass는 노드의 대체 깊이다.
#if MATERIAL_PASS_SCENE_DEPTH_WITHOUT_WATER
#define MaterialPassSceneDepthWithoutWaterAt(c, a0, a1) MaterialPassSceneDepthWithoutWaterAtUv((a0))
#else
#define MaterialPassSceneDepthWithoutWaterAt(c, a0, a1) (a1)
#endif
#define MaterialPassSceneTextureDefaultUv(c, a0) MaterialPassSceneTextureDefaultUvOf((c))
// UE ClampSceneTextureUV(ViewportUVToSceneTextureUV(uv, id), id)다(비-PP 갈래는 id와 무관).
#define MaterialPassSceneTextureUvFromViewportUv(c, a0, a1) \
    MaterialPassClampToBufferBilinear(MaterialPassViewportUvToBufferUv((a0)))
#define MaterialPassSceneTextureClampUv(c, a0, a1) MaterialPassClampToBufferBilinear((a0))
#define MaterialPassSceneTextureLookup(c, a0, a1, a2) MaterialPassSceneTextureLookupAt((a0), (uint)(a1), (a2))
// UE GetSceneTextureViewSize(비-PP 갈래)다: (view 크기, 역수).
#define MaterialPassSceneTextureViewSize(c, a0) float4(MaterialPassRenderSize, MaterialPassInvRenderSize)
// UE ClampSceneTextureUV(ViewportUVToBufferUV(uv), 0)다(28.7.2절 — DBuffer 노드의 좌표 입력).
#define MaterialPassDBufferUvFromViewportUv(c, a0) \
    MaterialPassClampToBufferBilinear(MaterialPassViewportUvToBufferUv((a0)))
#if MATERIAL_SUPPLY_DBUFFER
#define MaterialPassDBufferTextureLookup(c, a0, a1) MaterialPassDBufferTextureLookupAt((a0), (uint)(a1))
#else
#define MaterialPassDBufferTextureLookup(c, a0, a1) MaterialPassDBufferNone
#endif
