// 굴절 offset 공용 식이다(Docs/Design/Renderer 28.4절 RS5c·32.13절 RS9d3b — UE DistortionCommon.ush
// ComputeBufferUVDistortion·PostProcessUVDistortion). 굴절 누적 pass와 물 pass가 같이 쓴다. 굴절 방식은
// 머티리얼 정의(MATERIAL_REFRACTION_* — 굴절 투명·물 머티리얼만 있다)이고 없으면 offset 0이다.
#pragma once

// UE 굴절 offset 보정 계수(OffsetFudgeFactor)·누적 배율(DistortionScaleBias)·깊이 가중 폭 상한(cm)이다.
static const float DistortionOffsetFudge = 0.00023;
static const float DistortionScaleBias = 4.0;
static const float DistortionMaxDepthRange = 50.0;

// 머티리얼 굴절 방식의 viewport offset이다(UE ComputeBufferUVDistortion 앞 부분). iorFromF0은
// IndexOfRefractionFromF0 방식의 IOR(호출자가 UE처럼 고른다 — 굴절 누적은 표면 F0, 물은 specular)이다.
float2 DistortionViewportOffset(MaterialInputs inputs, float3 viewNormal, float iorFromF0) {
    float2 viewportOffset = float2(0.0, 0.0);
#if defined(MATERIAL_REFRACTION_DEPTH_BIAS)
    const float2 data = EvaluateMaterialRefractionInput(inputs).xy;
#if MATERIAL_REFRACTION_PIXEL_NORMAL_OFFSET
    const float3 vertexViewNormal = mul(float4(inputs.tangentToWorld[2], 0.0), translatedWorldToView).xyz;
    viewportOffset = (vertexViewNormal.xy - viewNormal.xy) * (data.x - 1.0);
#elif MATERIAL_REFRACTION_INDEX_OF_REFRACTION
    viewportOffset = viewNormal.xy * (data.x - 1.0);
#elif MATERIAL_REFRACTION_INDEX_OF_REFRACTION_FROM_F0
    viewportOffset = viewNormal.xy * (iorFromF0 - 1.0);
#elif MATERIAL_REFRACTION_2D_OFFSET
    viewportOffset = data;
#endif
#endif
    return viewportOffset;
}

// IndexOfRefractionFromF0 방식의 IOR이다(UE DielectricF0RGBToIor(ComputeF0(Specular, BaseColor,
// Metallic)) — 굴절 누적 pass와 반투명 holdout 덮개(46.8절 HO5)가 같이 쓴다).
float DistortionIorFromF0(SurfaceAttributes surface) {
    const float3 f0 = lerp((0.08 * surface.specular).xxx, surface.baseColor, surface.metallic);
    return 2.0 / (1.0 - sqrt(min(max(f0.r, max(f0.g, f0.b)), 0.99))) - 1.0;
}

// 머티리얼 굴절 depth bias다(굴절 방식이 없으면 0).
float DistortionDepthBias() {
#if defined(MATERIAL_REFRACTION_DEPTH_BIAS)
    return MATERIAL_REFRACTION_DEPTH_BIAS;
#else
    return 0.0;
#endif
}

// viewport offset → 버퍼 UV offset(clip 판정 전 — UE BufferUVDistortion)이다.
float2 DistortionBufferUvOffset(float2 viewportOffset) {
    return viewportOffset * renderSize * invBufferSize;
}

// FOV·화면비 보정과 보정 계수를 곱한다(UE DistortionParameters.zw × (fudge, −fudge) × FovFix). 크기는
// 렌더 크기가 아니라 출력 크기다(UE SetupDistortionParams의 UnscaledViewRect): 렌더 배율이 달라도
// 화면에서 휘는 거리가 같다.
float2 DistortionFovFix(float2 bufferUvOffset) {
    const float invTanHalfFov = viewToClip[0][0];
    const float2 outputSize = renderSize * resolutionFraction.y;
    const float ratio = outputSize.x / outputSize.y;
    return bufferUvOffset * outputSize * float2(DistortionOffsetFudge, -DistortionOffsetFudge) *
           float2(invTanHalfFov, ratio * invTanHalfFov);
}

// UE PostProcessUVDistortion의 깊이 가중(soft threshold)이다. 누적 배율(× 4)은 호출자가 곱한다.
float DistortionDepthWeight(float sceneViewDepth, float pixelViewDepth, float depthBias) {
    const float bias = -depthBias;
    const float range = clamp(abs(bias * 0.5), 0.0, DistortionMaxDepthRange);
    return saturate((sceneViewDepth - pixelViewDepth) / max(1.0, range) + bias);
}
