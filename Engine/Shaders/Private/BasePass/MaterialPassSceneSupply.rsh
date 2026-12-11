// 머티리얼 pass의 scene 공급 함수다(Docs/Design/Renderer 28.7절 RS5f). 공급 기능 SCENE의 함수형 문맥
// 값(MaterialPass<이름>) 13개를 정의한다(생성 표 MaterialContext.rsh — 머티리얼 계약은 MaterialSchema
// MaterialContextValueTable). MATERIAL_SUPPLY_SCENE을 정의한 pass(투명 TranslucentPass.rsf, 굴절 누적
// DistortionPass.rsf)만 MeshPassCommon.rsh가 MaterialPassSupply.rsh 뒤에 include한다.
//
// 자원은 메시 pass 파라미터(MeshPassParameters)다: sceneDepth(reversed-Z, 1표본 — MSAA view는 resolve된
// 깊이, 정수 Load = UE point clamp 표본), sceneColorCopy(부호화 RGBA8 복사본 — bilinear clamp 짝
// 샘플러, 굴절 누적 pass는 1×1 검정이라 SceneColor가 0 — UE distortion pass에 SceneColorCopy가 없는
// 것과 같은 결과). 식과 UE 근거는 28.7절이고 CPU 기준은 C++ Renderer/SceneSupply.h다.
//
// UE 함수 경계를 그대로 둔다: ViewportUvToBufferUv(UE ViewportUVToBufferUV — clamp 없음)와
// ClampToBufferBilinear(UE ClampSceneTextureUV 비-PP 갈래)는 helper이고 문맥 함수는 계약대로 조합한다.
// GBuffer scene texture·실제 AO·DBuffer 조회는 RS5f2다(그 전에는 GBuffer·DBuffer 0, AO 1 — 공급 표의
// 미구현 범위).
#pragma once

#include "/Engine/Shared/SceneSupplyLayout.h"
#include "/Engine/Private/Translucency/SceneColorEncoding.rsh"

// UE View.ScreenPositionScaleBias다: NDC → buffer UV = ndc × xy + wz.
float4 MaterialPassScreenPositionScaleBias() {
    return float4(renderSize.x * invBufferSize.x * 0.5, -renderSize.y * invBufferSize.y * 0.5,
                  (renderSize.y * 0.5 + viewRectMin.y) * invBufferSize.y,
                  (renderSize.x * 0.5 + viewRectMin.x) * invBufferSize.x);
}

// UE View.BufferBilinearUVMinMax다(view 사각형 안 texel 중심 범위).
float4 MaterialPassBufferBilinearUvMinMax() {
    return float4((viewRectMin + 0.5) * invBufferSize, (viewRectMin + renderSize - 0.5) * invBufferSize);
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
    return (viewportUv * renderSize + viewRectMin) * invBufferSize;
}

// UE ClampSceneTextureUV(비-PP 갈래)다.
float2 MaterialPassClampToBufferBilinear(float2 bufferUv) {
    const float4 bounds = MaterialPassBufferBilinearUvMinMax();
    return clamp(bufferUv, bounds.xy, bounds.zw);
}

// device Z → view 깊이다(UE ConvertFromDeviceZ — View.invDeviceZToWorldZTransform).
float MaterialPassConvertFromDeviceZ(float deviceZ) {
    return deviceZ * invDeviceZToWorldZTransform.x + invDeviceZToWorldZTransform.y +
           1.0 / (deviceZ * invDeviceZToWorldZTransform.z - invDeviceZToWorldZTransform.w);
}

// UE CalcSceneDepth다: point clamp 표본(texel floor(uv × 크기)를 [0, 크기 − 1]로) = 정수 Load다.
float MaterialPassSceneDepthAtUv(float2 bufferUv) {
    uint width = 0u;
    uint height = 0u;
    sceneDepth.GetDimensions(width, height);
    const int2 size = int2(width, height);
    const int2 texel = clamp(int2(floor(bufferUv * float2(size))), int2(0, 0), size - int2(1, 1));
    return MaterialPassConvertFromDeviceZ(sceneDepth.Load(int3(texel, 0)));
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

// UE SceneTextureLookup의 RS5f1 값이다. SceneDepth는 깊이를 네 채널에 복제한다(UE float → float4 암묵
// 변환), CustomDepth는 custom depth가 없어 먼 깊이(UE DepthDummy device Z 0)를 복제한다,
// SeparateTranslucency는 1이다(UE "todo" 값), AmbientOcclusion은 1이다(UE 화면 AO가 없을 때의 흰
// 텍스처 — 실제 AO는 RS5f2), CustomStencil·나머지는 0이다(GBuffer는 RS5f2). 깊이는 UE처럼 filtered와
// 무관한 point 표본이다.
float4 MaterialPassSceneTextureLookupAt(float2 bufferUv, uint sceneTextureId, bool filtered) {
    if (sceneTextureId == SceneTextureIdSceneDepth) {
        return MaterialPassSceneDepthAtUv(bufferUv).xxxx;
    }

    if (sceneTextureId == SceneTextureIdCustomDepth) {
        return MaterialPassConvertFromDeviceZ(SceneCustomDepthDummyDeviceZ).xxxx;
    }

    if (sceneTextureId == SceneTextureIdSeparateTranslucency ||
        sceneTextureId == SceneTextureIdAmbientOcclusion) {
        return float4(1.0, 1.0, 1.0, 1.0);
    }

    return float4(0.0, 0.0, 0.0, 0.0);
}

#define MaterialPassScreenAlignedUv(c) MaterialPassScreenAlignedUvOf((c).screenPosition)
#define MaterialPassScreenUvFromOffsetFraction(c, a0) MaterialPassScreenUvFromOffsetFractionOf((c).screenPosition, (a0))
#define MaterialPassBufferUvFromViewportUv(c, a0) MaterialPassClampToBufferBilinear(MaterialPassViewportUvToBufferUv((a0)))
#define MaterialPassSceneDepthAt(c, a0) MaterialPassSceneDepthAtUv((a0))
#define MaterialPassSceneColorAt(c, a0) MaterialPassSceneColorAtUv((a0))
// UE SceneDepthWithoutWater의 water 없는 갈래(fallback 깊이)다 — Rocks에는 single layer water가 없다.
#define MaterialPassSceneDepthWithoutWaterAt(c, a0, a1) (a1)
#define MaterialPassSceneTextureDefaultUv(c, a0) MaterialPassSceneTextureDefaultUvOf((c))
// UE ClampSceneTextureUV(ViewportUVToSceneTextureUV(uv, id), id)다(비-PP 갈래는 id와 무관).
#define MaterialPassSceneTextureUvFromViewportUv(c, a0, a1) MaterialPassClampToBufferBilinear(MaterialPassViewportUvToBufferUv((a0)))
#define MaterialPassSceneTextureClampUv(c, a0, a1) MaterialPassClampToBufferBilinear((a0))
#define MaterialPassSceneTextureLookup(c, a0, a1, a2) MaterialPassSceneTextureLookupAt((a0), (uint)(a1), (a2))
// UE GetSceneTextureViewSize(비-PP 갈래)다: (view 크기, 역수).
#define MaterialPassSceneTextureViewSize(c, a0) float4(renderSize, invRenderSize)
// DBuffer 조회는 RS5f2다(그 전에는 0).
#define MaterialPassDBufferUvFromViewportUv(c, a0) float2(0.0, 0.0)
#define MaterialPassDBufferTextureLookup(c, a0, a1) float4(0.0, 0.0, 0.0, 0.0)
