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

// sRGB 작업 공간 휘도 가중(UE Luminance — LuminanceFactors, Rec.709 Y)이다(sharpen 29.8절).
static const float3 PostLuminanceWeights = float3(0.2126390059, 0.7151686788, 0.0721923154);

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

// UE ComputeDistanceToRect(bRoundBorders — VisualizeBuffer·VisualizeHDR)다: 정수 픽셀 position에서 사각형
// (왼쪽 위 leftTop, 크기 extent — 끝 texel 포함)까지의 거리, 안이면 0.
float PostDistanceToRect(int2 position, int2 leftTop, int2 extent) {
    const int2 rightBottom = leftTop + extent - 1;
    const int2 rel = max(int2(0, 0), position - rightBottom) + max(int2(0, 0), leftTop - position);
    return length(float2(rel));
}

// texel 위치(texel 중심 = 정수) 2D bilinear 표본이다(Load 넷 — 엔진 pass에는 샘플러를 묶지 않는다). size는
// 텍스처 폭·높이다. 텍스처 밖 texel은 가장자리로 clamp한다.
float4 PostLoadBilinearAt(Texture2D<float4> source, float2 size, float2 position) {
    const float2 base = floor(position);
    const float2 fraction = position - base;
    const int2 maximum = int2(size) - 1;
    const int2 p0 = clamp(int2(base), int2(0, 0), maximum);
    const int2 p1 = clamp(int2(base) + 1, int2(0, 0), maximum);
    const float4 top = lerp(source.Load(int3(p0.x, p0.y, 0)), source.Load(int3(p1.x, p0.y, 0)), fraction.x);
    const float4 bottom = lerp(source.Load(int3(p0.x, p1.y, 0)), source.Load(int3(p1.x, p1.y, 0)), fraction.x);
    return lerp(top, bottom, fraction.y);
}

// 텍스처 UV 2D bilinear 표본이다(호출자가 uv를 안쪽 경계로 자른다).
float4 PostLoadBilinear(Texture2D<float4> source, float2 size, float2 uv) {
    return PostLoadBilinearAt(source, size, uv * size - 0.5);
}

// 사각형(texel min·max, max 제외) 안쪽 bilinear 경계로 uv를 자른 표본이다(UE UVViewportBilinearMin·Max). 자르기는
// texel 위치(uv × 크기 − 0.5)에서 한다 — UV에서 자르면 경계 texel 중심이 float 왕복으로 1.9999999가 되어 사각형 밖
// texel에 10⁻⁷ 가중이 남는다(51.4.5절 개정 544 — UE 샘플러 subtexel 양자화는 그 가중이 0이다). 위치가 rectMax − 1이면
// 오른쪽·아래 이웃(rectMax — 사각형 밖)을 가중 0으로 읽는다. 그 texel이 Inf면 lerp(a, Inf, 0)이 NaN이다(지금 사각형 밖
// texel은 유한한 장면 값이라 생기지 않는다 — 51.4.5절 개정 549).
float4 PostSampleRect(Texture2D<float4> source, float2 size, float2 rectMin, float2 rectMax, float2 uv) {
    const float2 position = clamp(uv * size - 0.5, rectMin, rectMax - 1.0);
    return PostLoadBilinearAt(source, size, position);
}

// 텍스처 전체 안쪽 경계 clamp 표본이다.
float4 PostSampleClamped(Texture2D<float4> source, float2 size, float2 uv) {
    return PostSampleRect(source, size, float2(0.0, 0.0), size, uv);
}

// Catmull-Rom 5표본(모서리 넷을 뺀 UE GetBicubic2DCatmullRomSamples)의 UV와 가중이다. 표본은 bilinear로 읽는다.
struct PostCatmullRomTaps {
    float2 left;
    float2 right;
    float2 center;
    float2 top;
    float2 bottom;
    float leftWeight;
    float rightWeight;
    float centerWeight;
    float topWeight;
    float bottomWeight;
};

PostCatmullRomTaps PostMakeCatmullRomTaps(float2 size, float2 uv) {
    const float2 rcpSize = 1.0 / size;
    const float2 pixel = uv * size;
    const float2 base = floor(pixel - 0.5) + 1.0;
    const float2 f = pixel - base;
    const float2 f2 = f * f;
    const float2 t0 = (0.25 * f2 - 0.0625) * (1.125 - 0.5 * f2.yx);
    const float2 w0 = t0 - 2.0 * f * t0;
    const float2 w3 = t0 + 2.0 * f * t0;
    const float2 center = (base - 0.5) * rcpSize;
    const float2 shift = ((1.25 - f2) * f + 0.5) * rcpSize;
    PostCatmullRomTaps taps;
    taps.left = center + float2(-rcpSize.x, shift.y);
    taps.right = center + float2(2.0 * rcpSize.x, shift.y);
    taps.center = center + shift;
    taps.top = center + float2(shift.x, -rcpSize.y);
    taps.bottom = center + float2(shift.x, 2.0 * rcpSize.y);
    taps.leftWeight = w0.x;
    taps.rightWeight = w3.x;
    taps.centerWeight = 1.0 - w0.x - w3.x - w0.y - w3.y;
    taps.topWeight = w0.y;
    taps.bottomWeight = w3.y;
    return taps;
}

// 경계 밖으로 갈수록 0으로 줄어드는 표본이다(UE FilterPixelShader USE_MANUAL_UV_BORDER — 자른 표본 ×
// 축마다 saturate(1 − 벗어난 texel 수)).
float4 PostSampleBorder(Texture2D<float4> source, float2 size, float2 uv) {
    const float2 clamped = clamp(uv, 0.5 / size, (size - 0.5) / size);
    const float2 weight = saturate(1.0 - abs(clamped - uv) * size);
    return PostLoadBilinear(source, size, clamped) * (weight.x * weight.y);
}

// mirror 주소의 texel 번호다(D3D mirror — i와 −1 − i가 같은 texel이고 주기 2N: 0123 3210 0123). CPU 참조는
// Renderer/PostLocalExposure.h MirrorTexelIndex다.
int PostMirrorIndex(int index, int size) {
    const uint folded = index < 0 ? uint(-1 - index) : uint(index);
    const uint period = uint(size) * 2u;
    const uint m = folded % period;
    return int(m < uint(size) ? m : period - 1u - m);
}

// mirror 주소 bilinear 표본이다(UE AM_Mirror — 지역 노출 blurred 휘도 blur, 51.4.3절 PP1c1). 네 texel 번호를 각각
// mirror로 접는다.
float4 PostSampleMirror(Texture2D<float4> source, float2 size, float2 uv) {
    const float2 position = uv * size - 0.5;
    const float2 base = floor(position);
    const float2 fraction = position - base;
    const int2 extent = int2(size);
    const int x0 = PostMirrorIndex(int(base.x), extent.x);
    const int x1 = PostMirrorIndex(int(base.x) + 1, extent.x);
    const int y0 = PostMirrorIndex(int(base.y), extent.y);
    const int y1 = PostMirrorIndex(int(base.y) + 1, extent.y);
    const float4 top = lerp(source.Load(int3(x0, y0, 0)), source.Load(int3(x1, y0, 0)), fraction.x);
    const float4 bottom = lerp(source.Load(int3(x0, y1, 0)), source.Load(int3(x1, y1, 0)), fraction.x);
    return lerp(top, bottom, fraction.y);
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
