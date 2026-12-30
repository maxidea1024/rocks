// 크기를 바꾸는 재표본 필터다(Docs/Design/Renderer 53.8절 FU8, UE PostProcessUpscale.usf Upsample). upscale과 렌즈 왜곡이
// 같이 쓴다. include하기 전에 매크로 둘을 정의한다(둘 다 밖은 가장자리로 자르고 부호화 값을 준다):
//   #define UPSCALE_LOAD(texel) MyLoad(texel)
//   #define UPSCALE_SAMPLE(uv) MyBilinear(uv)
//   #include "/Engine/Private/PostProcess/UpscaleFilter.rsh"
//   const float4 color = UpscaleFilter(UpscaleLanczos, size, uv, 0.0);
#pragma once

#include "/Engine/Private/PostProcess/PostCommon.rsh"

// 필터 번호(RenderData UpscaleMethod)다.
static const int UpscaleNearest = 0;
static const int UpscaleBilinear = 1;
static const int UpscaleDirectional = 2;
static const int UpscaleCatmullRom = 3;
static const int UpscaleLanczos = 4;
static const int UpscaleGaussian = 5;

float4 UpscaleCatmullRomSample(float2 size, float2 uv) {
    const PostCatmullRomTaps taps = PostMakeCatmullRomTaps(size, uv);
    float4 color = UPSCALE_SAMPLE(taps.left) * taps.leftWeight;
    color += UPSCALE_SAMPLE(taps.right) * taps.rightWeight;
    color += UPSCALE_SAMPLE(taps.center) * taps.centerWeight;
    color += UPSCALE_SAMPLE(taps.top) * taps.topWeight;
    color += UPSCALE_SAMPLE(taps.bottom) * taps.bottomWeight;
    return color;
}

// 네 모서리의 휘도에서 가장자리 방향을 구하고 그 방향의 두 표본을 평균한 뒤, 모서리 평균을 빼 선명하게 한다.
float4 UpscaleDirectionalSample(float2 size, float2 uv) {
    const float2 texel = 1.0 / size;
    const float4 northWest = UPSCALE_SAMPLE(uv + float2(-0.5, -0.5) * texel);
    const float4 northEast = UPSCALE_SAMPLE(uv + float2(0.5, -0.5) * texel);
    const float4 southWest = UPSCALE_SAMPLE(uv + float2(-0.5, 0.5) * texel);
    const float4 southEast = UPSCALE_SAMPLE(uv + float2(0.5, 0.5) * texel);
    const float4 average = (northWest + northEast + southWest + southEast) * 0.25;
    const float slope = dot(southWest.rgb, PostLuminanceWeights) - dot(northEast.rgb, PostLuminanceWeights);
    const float cross = dot(southEast.rgb, PostLuminanceWeights) - dot(northWest.rgb, PostLuminanceWeights);
    float2 direction = float2(slope + cross, slope - cross);
    direction *= 0.125 / sqrt(dot(direction, direction) + 6.0e-8);
    const float4 behind = UPSCALE_SAMPLE(uv - direction * texel);
    const float4 ahead = UPSCALE_SAMPLE(uv + direction * texel);
    return (behind + ahead) * 0.625 - average * 0.25;
}

// Lanczos 3의 가중(상수배)이다. x = 0의 극한은 아주 작은 x로 얻는다.
float2 UpscaleLanczosWeight(float2 x) {
    const float pi = 3.14159265358979;
    const float2 magnitude = max(abs(x), 1.0e-4);
    return sin(magnitude * pi) * sin(magnitude * (pi / 3.0)) / (magnitude * magnitude);
}

// Lanczos 3을 5 × 5 표본(모서리 셋씩을 뺀 13)으로 한다. 가운데 두 texel은 bilinear 한 번으로 읽는다.
float4 UpscaleLanczosSample(float2 size, float2 uv) {
    const float2 pixel = uv * size;
    const float2 base = floor(pixel - 0.5) + 0.5;
    const float2 fraction = pixel - base;
    const float2 inner = UpscaleLanczosWeight(fraction);
    const float2 outer = UpscaleLanczosWeight(fraction - 1.0);
    float2 weights[5];
    weights[0] = UpscaleLanczosWeight(fraction + 2.0);
    weights[1] = UpscaleLanczosWeight(fraction + 1.0);
    weights[2] = inner + outer;
    weights[3] = UpscaleLanczosWeight(fraction - 2.0);
    weights[4] = UpscaleLanczosWeight(fraction - 3.0);
    float2 points[5];
    points[0] = base - 2.0;
    points[1] = base - 1.0;
    points[2] = base + outer / weights[2];
    points[3] = base + 2.0;
    points[4] = base + 3.0;
    float4 color = float4(0.0, 0.0, 0.0, 0.0);
    float total = 0.0;
    [unroll] for (int y = 0; y < 5; ++y) {
        [unroll] for (int x = 0; x < 5; ++x) {
            if (abs(x - 2) + abs(y - 2) <= 2) {
                const float weight = weights[x].x * weights[y].y;
                color += weight * UPSCALE_SAMPLE(float2(points[x].x, points[y].y) / size);
                total += weight;
            }
        }
    }

    return color / total;
}

// 반지름 3의 Gaussian에서 그 Laplacian을 sharpness만큼 빼 흐려진 것을 되돌린다.
float4 UpscaleGaussianSample(float2 size, float2 uv, float sharpness) {
    const float2 pixel = uv * size;
    const float2 base = floor(pixel) + 0.5;
    float4 color = float4(0.0, 0.0, 0.0, 0.0);
    float4 laplacian = float4(0.0, 0.0, 0.0, 0.0);
    float total = 0.0;
    [loop] for (int y = -3; y <= 2; ++y) {
        [loop] for (int x = -3; x <= 2; ++x) {
            const float2 reach = float2(x, y) + 0.5;
            if (dot(reach, reach) <= 9.0) {
                const float2 offset = pixel - (base + reach);
                const float squared = 2.0 * dot(offset, offset);
                const float4 weighted = UPSCALE_SAMPLE((base + reach) / size) * exp(-0.5 * squared);
                color += weighted;
                laplacian += weighted * (squared - 2.0);
                total += exp(-0.5 * squared);
            }
        }
    }

    return (color - sharpness * laplacian) / total;
}

// size 텍스처의 uv를 필터로 읽는다. gaussianSharpness는 Gaussian만 쓴다.
float4 UpscaleFilter(int method, float2 size, float2 uv, float gaussianSharpness) {
    float4 color;
    if (method == UpscaleNearest) {
        color = UPSCALE_LOAD(int2(floor(uv * size)));
    } else if (method == UpscaleBilinear) {
        color = UPSCALE_SAMPLE(uv);
    } else if (method == UpscaleDirectional) {
        color = UpscaleDirectionalSample(size, uv);
    } else if (method == UpscaleLanczos) {
        color = UpscaleLanczosSample(size, uv);
    } else if (method == UpscaleGaussian) {
        color = UpscaleGaussianSample(size, uv, gaussianSharpness);
    } else {
        color = UpscaleCatmullRomSample(size, uv);
    }

    return color;
}
