// 거친 굴절 적용 PS 공용 식이다(Docs/Design/Renderer 53.10절 FU10, UE DistortApplyScreenPS.usf의
// USE_ROUGH_REFRACTION 경로). include 전에 View 상수, 파라미터와 DISTORTION_APPLY_LOAD를 둔다
// (DistortionApplyCommon.rsh와 같다).
#pragma once

#include "/Engine/Generated/RendererShaders/RoughRefractionApplyConstants.rsh"
#include "/Engine/Private/Distortion/DistortionApplyCommon.rsh"
#include "/Engine/Private/Distortion/RoughRefractionCommon.rsh"
#include "/Engine/Private/Math/ScreenNoise.rsh"

// 장면 거리(m)에서 픽셀 하나의 반경(cm)이다. 직교 투영은 거리와 상관없다.
float RoughRefractionPixelRadius(float sceneDistance) {
    const float2 halfExtent = float2(1.0 / viewToClip[0][0], 1.0 / viewToClip[1][1]) * invRenderSize;
    const float scale = viewToClip[3][3] >= 1.0 ? 1.0 : sceneDistance / RoughRefractionCentimeterToMeter;
    return scale * min(abs(halfExtent.x), abs(halfExtent.y));
}

// pixelCenter는 픽셀 중심(SV_Position 꼴), sampleIndex는 표본 번호(1표본 판은 0 — 쓰지 않는다)다.
float4 RoughRefractionShade(float2 pixelCenter, int sampleIndex) {
    const int2 pixel = int2(pixelCenter);
    const float2 sourceUv = DistortionSourceUv(pixelCenter, DistortionAccumulatedOffset(pixel, sampleIndex));
    const float4 refracted = DISTORTION_APPLY_LOAD(sceneColorCopy, DistortionSourceTexel(sourceUv), sampleIndex);
    const float2 varianceCoverage = DISTORTION_APPLY_LOAD(refractionVarianceCoverage, pixel, sampleIndex).xy;
    const float surfaceDistance = DISTORTION_APPLY_LOAD(refractionDistance, pixel, sampleIndex).x;

    float2 uv = (sourceUv / invBufferSize - viewRectMin) * invRenderSize;
    const float nearDistance = refractionBackground.SampleLevel(refractionBackgroundSampler, uv, 0.0).a;
    const float blurredDistance =
        refractionBackground.SampleLevel(refractionBackgroundSampler, uv, RoughRefractionDistanceMip).a;
    const float sceneDistance = min(nearDistance, blurredDistance);
    const float behind = max(0.0, sceneDistance - surfaceDistance) / RoughRefractionCentimeterToMeter;
    const float roughness = saturate(LobeVarianceToRoughness(varianceCoverage.x));
    const float deviation =
        RoughRefractionDeviation(roughness) * behind / max(RoughRefractionPixelRadius(sceneDistance), 1.0e-6);
    // 밉의 texel이 드러나지 않게 흔든다.
    const uint2 noisePixel = uint2(pixel);
    const float2 noise = float2(BlueNoiseScalar(refractionBlueNoise, noisePixel, frameIndexMod8),
                                BlueNoiseScalar(refractionBlueNoise, noisePixel + uint2(64u, 64u), frameIndexMod8));
    const float4 blur = RoughRefractionApplyRoot.refractionBlur;
    uv += (noise - 0.5) * blur.y * deviation * invRenderSize;

    const float mip = clamp(log2(max(deviation, 1.0e-6) / RoughRefractionMipDeviation), 0.0, blur.x);
    float3 color = refractionBackground.SampleLevel(refractionBackgroundSampler, uv, mip).rgb;
#if defined(MSAA_SAMPLE_COUNT)
    // 흐리지 않는 화소는 같은 표본을 읽어 가장자리를 지킨다.
    color = mip < 0.001 ? refracted.rgb : color;
#endif
    const float coverage = varianceCoverage.y;
    if (coverage < 1.0) {
        const float3 original = DISTORTION_APPLY_LOAD(sceneColorCopy, pixel, sampleIndex).rgb;
        color = lerp(original, color, coverage);
    }

    return float4(color, refracted.a);
}
