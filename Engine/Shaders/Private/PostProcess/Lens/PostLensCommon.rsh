// tone map 안에서 하는 렌즈·필름 효과의 식이다(Docs/Design/Renderer 51.7.3절 PP4a — UE PostProcessTonemap.usf·
// PostProcessCommon.ush). 상수 블록 PostLens(C++ PostLensConstants — 멤버가 전역 이름)를 읽는다.
// PostProcess/PostCommon.rsh를 먼저 include한다.
//
// 사용 예:
//   const float3 vignette = LensVignette(VignetteTexture, position, intensity);
//   linearColor *= LensFilmGrain(FilmGrain, FilmGrainSum, viewUv, linearColor);
#pragma once

// vignette 모양이다(C++ VignetteType).
static const float LensVignetteCosine = 0.0;
static const float LensVignetteTexture = 1.0;
// 타원 가장자리 밖의 지수 밑이다(0의 0제곱은 정해지지 않는다).
static const float LensMinVignetteBase = 1.0e-6;
// 휘도 가중이다: UE의 식(AP1 → sRGB 행렬을 전치하지 않고 AP1 휘도 가중에 곱한다)의 값이라 흰색의 합이 약 0.742다.
// 저작한 문턱 값이 UE와 같은 밝기에서 걸리게 그대로 쓴다.
static const float3 LensGrainLuminanceWeights = float3(0.0405549846, 0.7329697996, -0.0315675100);
static const float LensMinGrainSum = 1.0e-6;

// 밉 하나의 clamp bilinear 표본이다. size는 그 밉의 크기다.
float4 LensLoadBilinear(Texture2D<float4> source, float2 size, int mip, float2 uv) {
    const float2 position = uv * size - 0.5;
    const float2 base = floor(position);
    const float2 fraction = position - base;
    const int2 maximum = int2(size) - 1;
    const int2 p0 = clamp(int2(base), int2(0, 0), maximum);
    const int2 p1 = clamp(int2(base) + 1, int2(0, 0), maximum);
    const float4 top = lerp(source.Load(int3(p0.x, p0.y, mip)), source.Load(int3(p1.x, p0.y, mip)), fraction.x);
    const float4 bottom = lerp(source.Load(int3(p0.x, p1.y, mip)), source.Load(int3(p1.x, p1.y, mip)), fraction.x);
    return lerp(top, bottom, fraction.y);
}

// 밉 0의 wrap bilinear 표본이다.
float4 LensLoadWrapped(Texture2D<float4> source, float2 size, float2 uv) {
    const float2 position = frac(uv) * size - 0.5;
    const float2 base = floor(position);
    const float2 fraction = position - base;
    const float2 next = base + 1.0;
    // base는 −1 이상, next는 size 이하다. 넘은 쪽을 반대편으로 보낸다.
    const int2 p0 = int2(base + size * step(base, -0.5));
    const int2 p1 = int2(next - size * step(size - 0.5, next));
    const float4 top = lerp(source.Load(int3(p0.x, p0.y, 0)), source.Load(int3(p1.x, p0.y, 0)), fraction.x);
    const float4 bottom = lerp(source.Load(int3(p0.x, p1.y, 0)), source.Load(int3(p1.x, p1.y, 0)), fraction.x);
    return lerp(top, bottom, fraction.y);
}

// 화면 색에 곱하는 vignette다. position은 vignette 자리(y는 위가 +), intensity는 PostSettings::vignetteIntensity다.
float3 LensVignette(Texture2D<float4> vignetteTexture, float2 position, float intensity) {
    float weight = 1.0;
    if (intensity > 0.0) {
        const float shape = lensVignetteColor.w;
        const float2 centered = position * lensVignetteShape.zw - lensVignetteShape.xy;
        if (shape < LensVignetteCosine + 0.5) {
            weight = PostVignetteMask(position - lensVignetteShape.xy, intensity);
        } else if (shape < LensVignetteTexture + 0.5) {
            const float mask = LensLoadWrapped(vignetteTexture, lensVignetteOptions.yz, centered * 0.5 + 0.5).r;
            weight = lerp(1.0, mask, intensity);
        } else {
            const float inside = saturate(1.0 - dot(centered, centered));
            weight = lerp(1.0, pow(max(inside, LensMinVignetteBase), lensVignetteOptions.x), intensity);
        }
    }

    return lerp(lensVignetteColor.rgb, float3(1.0, 1.0, 1.0), weight);
}

// 색수차가 표본을 옮긴 화면 좌표([−1, 1])다. scale은 색마다의 배율이다.
float2 LensFringePosition(float2 screen, float scale) {
    return screen - sign(screen) * saturate(abs(screen) - lensFringe.z) * scale;
}

// bloom에 곱하는 렌즈 먼지다. uv는 view UV다.
float3 LensDirt(Texture2D<float4> dirtMask, float2 uv) {
    float3 dirt = float3(1.0, 1.0, 1.0);
    if (lensDirtTint.w > 0.5) {
        dirt += LensLoadBilinear(dirtMask, lensDirtSize.xy, int(lensDirtSize.z), uv).rgb * lensDirtTint.rgb;
    }

    return dirt;
}

// 색에 곱하는 film grain이다. grainSum은 텍스처 전체의 합(1 × 1)이고 color는 노출 뒤 선형 색이다.
float3 LensFilmGrain(Texture2D<float4> grainTexture, Texture2D<float4> grainSum, float2 uv, float3 color) {
    const float luminance = dot(color, LensGrainLuminanceWeights);
    const float shadows = 1.0 - smoothstep(0.0, lensGrainRange.x, luminance);
    const float highlights = smoothstep(lensGrainRange.y, lensGrainRange.z, luminance);
    const float midtones = 1.0 - shadows - highlights;
    const float intensity = dot(lensGrainIntensity.xyz, float3(shadows, midtones, highlights));
    const float3 sum = grainSum.Load(int3(0, 0, 0)).rgb;
    // 합이 0인 채널은 평균을 1로 맞출 수 없어 그대로 둔다.
    const float3 decode = lerp(float3(1.0, 1.0, 1.0), lensGrainSize.z / max(sum, LensMinGrainSum),
                                  step(float3(LensMinGrainSum, LensMinGrainSum, LensMinGrainSum), sum));
    const float3 grain = LensLoadWrapped(grainTexture, lensGrainSize.xy, uv * lensGrainUv.xy + lensGrainUv.zw).rgb;
    return lerp(float3(1.0, 1.0, 1.0), grain * decode, intensity);
}
