// 후처리 사슬 공용 식이다(Docs/Design/Renderer 29.4절 RS6a): CombineLUT 로그 인코딩(UE GammaCorrectionCommon.ush
// LogToLin·LinToLog), LUT 표본(Load 여덟 삼선형 — CPU 참조와 같은 식), vignette(UE PostProcessCommon.ush
// ComputeVignetteMask cos⁴ 법칙).
//
// 사용 예:
//   const float3 encoded = PostLinToLog(linearColor + PostLogToLin(0.0));
//   const float3 display = PostSampleLut3D(CombinedLut, lutSize, encoded * scale + offset);
#pragma once

// UE 로그 인코딩 범위·회색이다(LinearRange 14, LinearGrey 0.18, ExposureGrey 444).
static const float PostLogLinearRange = 14.0;
static const float PostLogLinearGrey = 0.18;
static const float PostLogExposureGrey = 444.0 / 1023.0;

float3 PostLogToLin(float3 logColor) {
    return exp2((logColor - PostLogExposureGrey) * PostLogLinearRange) * PostLogLinearGrey;
}

float3 PostLinToLog(float3 linearColor) {
    const float3 logColor =
        log2(linearColor) / PostLogLinearRange - log2(PostLogLinearGrey) / PostLogLinearRange + PostLogExposureGrey;
    return saturate(logColor);
}

// 3D LUT 삼선형 표본이다(uvw는 [0, 1] 텍스처 좌표, 가장자리 clamp).
float4 PostSampleLut3D(Texture3D<float4> lut, uint size, float3 uvw) {
    const float3 position = uvw * float(size) - 0.5;
    const float3 base = floor(position);
    const float3 fraction = position - base;
    const int3 maximum = int3(size, size, size) - 1;
    const int3 p0 = clamp(int3(base), int3(0, 0, 0), maximum);
    const int3 p1 = clamp(int3(base) + 1, int3(0, 0, 0), maximum);
    const float4 front =
        lerp(lerp(lut.Load(int4(p0.x, p0.y, p0.z, 0)), lut.Load(int4(p1.x, p0.y, p0.z, 0)), fraction.x),
             lerp(lut.Load(int4(p0.x, p1.y, p0.z, 0)), lut.Load(int4(p1.x, p1.y, p0.z, 0)), fraction.x),
             fraction.y);
    const float4 back =
        lerp(lerp(lut.Load(int4(p0.x, p0.y, p1.z, 0)), lut.Load(int4(p1.x, p0.y, p1.z, 0)), fraction.x),
             lerp(lut.Load(int4(p0.x, p1.y, p1.z, 0)), lut.Load(int4(p1.x, p1.y, p1.z, 0)), fraction.x),
             fraction.y);
    return lerp(front, back, fraction.z);
}

// vignette 가중이다(UE cos⁴ 법칙, 가운데 0, 색 검정 — 가중 그대로가 배율이다). position은 VignetteSpace 위치다.
float PostVignetteMask(float2 position, float intensity) {
    if (intensity <= 0.0) {
        return 1.0;
    }

    const float2 scaled = position * intensity;
    const float tan2Angle = dot(scaled, scaled);
    const float cosine = rcp(tan2Angle + 1.0);
    return cosine * cosine;
}
