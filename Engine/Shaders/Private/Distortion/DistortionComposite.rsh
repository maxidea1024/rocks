// 휜 장면 색 위에 분리 반투명을 합성하는 식이다(Docs/Design/Renderer 28.4.1절 RS5c2 — UE
// DistortApplyScreenPS Merge). include 전에 translucentColor·translucentTransmittance를 둔다.
#pragma once

// 투과 rgb 평균의 채널 가중(UE Merge GreyScaleModulateColorBackgroundVisibility)이다.
#define DISTORTION_GREY_TRANSMITTANCE_WEIGHT (1.0 / 3.0)

float4 DistortionCompositeTranslucency(float4 distorted, int2 pixel) {
    const float4 colorAlpha = translucentColor.Load(int3(pixel, 0));
    // 흰 1×1 대체도 같은 식으로 읽게 텍스처 크기로 자른다(실제 투과 텍스처에서는 무동작).
    uint width;
    uint height;
    translucentTransmittance.GetDimensions(width, height);
    const int2 transmittanceTexel = min(pixel, int2(width, height) - 1);
    const float3 transmittance = translucentTransmittance.Load(int3(transmittanceTexel, 0)).rgb;
    const float grey = dot(transmittance, float3(DISTORTION_GREY_TRANSMITTANCE_WEIGHT,
                                                 DISTORTION_GREY_TRANSMITTANCE_WEIGHT,
                                                 DISTORTION_GREY_TRANSMITTANCE_WEIGHT));
    return float4(distorted.rgb * colorAlpha.a * transmittance + colorAlpha.rgb,
                  distorted.a * colorAlpha.a * grey);
}
