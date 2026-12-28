// BC1·BC3·BC4·BC5 블록을 compute shader에서 만든다(Docs/Design/VirtualTexture 4.1절, EngineShaders
// 4.21절). 입력은 텍스처에 저장되는 값이다: sRGB 형식에 넣을 색은 미리 sRGB로 바꾼다. 장치가 블록의 네
// 색을 저장된 값에서 섞은 뒤에 linear로 바꾸므로, 저장된 값에서 고르는 것이 맞다.
//
// 색 블록은 주성분 축의 양 끝에서 시작해 최소제곱으로 끝점을 두 번 고친다. 한 색 블록과 거의 한 색인
// 블록은 두 끝점을 1:2로 섞은 색 가운데 가장 가까운 것을 쓴다. 565 끝점보다 촘촘하다.
//
// 근거: Microsoft D3D11 "Block Compression"(BC1–BC5 배치), van Waveren, "Real-Time DXT Compression",
// Intel 2006, Brown, "DXT Compression Techniques", 2006(축과 최소제곱).
//
// 사용 예:
//   float3 colors[16];  // texel (x, y) = colors[y * 4 + x]
//   Blocks[blockPosition] = SplitBlockWords(CompressBc1Block(colors));   // RGBA16Uint 텍스처
#pragma once

#include "/Engine/Private/Compute/BlockCompressionCommon.rsh"

// 565 끝점의 채널마다 최댓값이다.
static const float3 Bc565Levels = float3(31.0, 63.0, 31.0);
// 주성분 축을 찾을 때 공분산 행렬을 제곱하는 횟수다(3이면 여덟 제곱).
static const uint BcAxisSquarings = 3u;
// 끝점을 최소제곱으로 고치는 횟수다.
static const uint BcRefinements = 2u;
// 두 끝점이 멀수록 장치마다 다른 보간 오차가 커진다(D3D는 1/3 지점의 3%까지 허용한다). 한 색 블록이
// 가까운 두 끝점을 고르게 하는 값이다.
static const float BcInterpolationTolerance = 0.03;

// 색 블록의 두 끝점과 texel마다의 index다.
struct BcColorFit {
    uint2 endpoints;
    uint indices;
    // 모든 texel의 색 차이 제곱의 합이다.
    float error;
};

uint PackBc565(float3 color) {
    uint3 level = uint3(saturate(color) * Bc565Levels + 0.5);
    return (level.r << 11u) | (level.g << 5u) | level.b;
}

float3 UnpackBc565(uint packed) {
    return float3(float(packed >> 11u), float((packed >> 5u) & 63u), float(packed & 31u)) /
           Bc565Levels;
}

// 두 끝점 사이를 3등분한 자리(0–3) → 블록에 적는 index다.
uint BcColorIndex(uint position) {
    return position == 0u ? 0u : (position == 3u ? 1u : position + 1u);
}

uint BcColorPosition(uint index) {
    return index == 0u ? 0u : (index == 1u ? 3u : index - 1u);
}

// 끝점을 565로 맞추고 texel마다 가장 가까운 색을 고른다.
BcColorFit FitBcColors(float3 colors[16], uint2 endpoints) {
    float3 start = UnpackBc565(endpoints.x);
    float3 axis = UnpackBc565(endpoints.y) - start;
    float lengthSquared = dot(axis, axis);
    float scale = lengthSquared > 0.0 ? 3.0 / lengthSquared : 0.0;
    BcColorFit fit;
    fit.endpoints = endpoints;
    fit.indices = 0u;
    fit.error = 0.0;
    for (uint texel = 0u; texel < BlockTexels; ++texel) {
        float along = clamp(floor(dot(colors[texel] - start, axis) * scale + 0.5), 0.0, 3.0);
        float3 difference = colors[texel] - (start + axis * (along / 3.0));
        fit.indices |= BcColorIndex(uint(along)) << (texel * 2u);
        fit.error += dot(difference, difference);
    }

    return fit;
}

// 블록 전체를 색 하나로 나타내는 끝점이다. 모든 texel이 2:1로 섞은 색(index 2)을 쓴다.
BcColorFit FitBcSolidColor(float3 colors[16], float3 average) {
    float3 base = floor(average * Bc565Levels);
    // 비용은 2를 넘지 않는다. 더 큰 초깃값은 아래 lerp에서 비용의 정밀도를 없앤다.
    float3 bestCost = float3(4.0, 4.0, 4.0);
    float3 bestFirst = base;
    float3 bestSecond = base;
    for (uint candidate = 0u; candidate < 16u; ++candidate) {
        float3 first = clamp(base + float(candidate & 3u) - 1.0, 0.0, Bc565Levels);
        float3 second = clamp(base + float(candidate >> 2u) - 1.0, 0.0, Bc565Levels);
        float3 mixed = (first * 2.0 + second) / (Bc565Levels * 3.0);
        float3 cost = abs(mixed - average) +
                      abs(first - second) / Bc565Levels * BcInterpolationTolerance;
        // 채널마다 따로 고른다.
        float3 better = step(cost, bestCost);
        bestCost = lerp(bestCost, cost, better);
        bestFirst = lerp(bestFirst, first, better);
        bestSecond = lerp(bestSecond, second, better);
    }

    float3 mixed = (bestFirst * 2.0 + bestSecond) / (Bc565Levels * 3.0);
    BcColorFit fit;
    fit.endpoints = uint2(PackBc565(bestFirst / Bc565Levels), PackBc565(bestSecond / Bc565Levels));
    fit.indices = 0xaaaaaaaau;
    fit.error = 0.0;
    for (uint texel = 0u; texel < BlockTexels; ++texel) {
        float3 difference = colors[texel] - mixed;
        fit.error += dot(difference, difference);
    }

    return fit;
}

// index를 고정하고 오차가 가장 작은 두 끝점을 구한다. 모든 texel이 한 자리면 식이 풀리지 않으므로 그
// 끝점을 그대로 둔다.
uint2 RefineBcEndpoints(float3 colors[16], BcColorFit fit) {
    float startSquared = 0.0;
    float mixed = 0.0;
    float endSquared = 0.0;
    float3 startColor = float3(0.0, 0.0, 0.0);
    float3 endColor = float3(0.0, 0.0, 0.0);
    for (uint texel = 0u; texel < BlockTexels; ++texel) {
        float end = float(BcColorPosition((fit.indices >> (texel * 2u)) & 3u)) / 3.0;
        float start = 1.0 - end;
        startSquared += start * start;
        mixed += start * end;
        endSquared += end * end;
        startColor += colors[texel] * start;
        endColor += colors[texel] * end;
    }

    float determinant = startSquared * endSquared - mixed * mixed;
    if (determinant < 1.0e-3) {
        return fit.endpoints;
    }

    return uint2(PackBc565((startColor * endSquared - endColor * mixed) / determinant),
                 PackBc565((endColor * startSquared - startColor * mixed) / determinant));
}

// BC1과 BC3의 색 부분이다. 끝점 순서를 네 색 모드(첫 끝점이 더 큼)로 맞춘다. BC1의 세 색 모드는 투명한
// 검정이 섞이므로 쓰지 않는다.
uint2 CompressBcColors(float3 source[16]) {
    float3 colors[16];
    float3 average = float3(0.0, 0.0, 0.0);
    uint texel;
    for (texel = 0u; texel < BlockTexels; ++texel) {
        colors[texel] = saturate(source[texel]);
        average += colors[texel] / float(BlockTexels);
    }

    // 공분산 행렬의 대각(xx, yy, zz)과 나머지(xy, xz, yz)다.
    float3 diagonal = float3(0.0, 0.0, 0.0);
    float3 cross = float3(0.0, 0.0, 0.0);
    for (texel = 0u; texel < BlockTexels; ++texel) {
        float3 offset = colors[texel] - average;
        diagonal += offset * offset;
        cross += float3(offset.x * offset.y, offset.x * offset.z, offset.y * offset.z);
    }

    BcColorFit best = FitBcSolidColor(colors, average);
    float largest = max(diagonal.x, max(diagonal.y, diagonal.z));
    // 8 bit 값 하나도 다르지 않은 블록이다.
    if (largest > 1.0e-6) {
        // 행렬을 거듭 제곱하면 가장 큰 고윳값의 축만 남는다. 벡터 하나를 되풀이해 곱하면 시작한
        // 벡터가 축과 직각인 블록(두 채널이 함께 변하고 나머지 하나가 따로 변할 때)에서 틀린다.
        for (uint squaring = 0u; squaring < BcAxisSquarings; ++squaring) {
            float scale = 1.0 / max(diagonal.x, max(diagonal.y, diagonal.z));
            float3 d = diagonal * scale;
            float3 c = cross * scale;
            diagonal = d * d + float3(c.x * c.x + c.y * c.y, c.x * c.x + c.z * c.z,
                                      c.y * c.y + c.z * c.z);
            cross = float3(c.x * (d.x + d.y) + c.y * c.z, c.y * (d.x + d.z) + c.x * c.z,
                           c.z * (d.y + d.z) + c.x * c.y);
        }

        largest = max(diagonal.x, max(diagonal.y, diagonal.z));
        float3 axis = normalize(
            diagonal.x == largest
                ? float3(diagonal.x, cross.x, cross.y)
                : (diagonal.y == largest ? float3(cross.x, diagonal.y, cross.z)
                                         : float3(cross.y, cross.z, diagonal.z)));
        float nearest = 0.0;
        float farthest = 0.0;
        for (texel = 0u; texel < BlockTexels; ++texel) {
            float along = dot(colors[texel] - average, axis);
            nearest = min(nearest, along);
            farthest = max(farthest, along);
        }

        BcColorFit fit = FitBcColors(colors, uint2(PackBc565(average + axis * farthest),
                                                   PackBc565(average + axis * nearest)));
        if (fit.error < best.error) {
            best = fit;
        }

        for (uint refinement = 0u; refinement < BcRefinements; ++refinement) {
            fit = FitBcColors(colors, RefineBcEndpoints(colors, fit));
            if (fit.error < best.error) {
                best = fit;
            }
        }
    }

    if (best.endpoints.x < best.endpoints.y) {
        best.endpoints = best.endpoints.yx;
        // 0 ↔ 1, 2 ↔ 3이다.
        best.indices ^= 0x55555555u;
    } else if (best.endpoints.x == best.endpoints.y) {
        best.indices = 0u;
    }

    return uint2(best.endpoints.x | (best.endpoints.y << 16u), best.indices);
}

// BC1 블록이다(불투명).
uint2 CompressBc1Block(float3 colors[16]) {
    return CompressBcColors(colors);
}

// BC4 블록(BC3의 알파, BC5의 채널 하나)이다. 끝점은 범위를 감싸는 8 bit 값이라, 8 bit로 정확히
// 나타나는 한 값은 그대로 남고 그 사이의 값은 여덟 단계로 나뉜다.
uint2 CompressBc4Block(float values[16]) {
    // 8 bit 값의 반올림 오차가 다음 끝점으로 넘어가지 않게 한다.
    static const float EndpointTolerance = 1.0 / 64.0;
    float lowest = 1.0;
    float highest = 0.0;
    uint texel;
    for (texel = 0u; texel < BlockTexels; ++texel) {
        lowest = min(lowest, saturate(values[texel]));
        highest = max(highest, saturate(values[texel]));
    }

    float high = ceil(highest * 255.0 - EndpointTolerance);
    float low = floor(lowest * 255.0 + EndpointTolerance);
    uint2 block = uint2(uint(high) | (uint(low) << 8u), 0u);
    // 두 끝점이 같으면 모든 texel이 index 0이다.
    if (high > low) {
        float scale = 7.0 / (high - low);
        for (texel = 0u; texel < BlockTexels; ++texel) {
            float position =
                clamp(floor((high - saturate(values[texel]) * 255.0) * scale + 0.5), 0.0, 7.0);
            uint index = position == 0.0 ? 0u : (position == 7.0 ? 1u : uint(position) + 1u);
            // index 48 bit가 블록의 bit 16부터 있다. texel 5는 두 word에 걸친다.
            uint shift = 16u + texel * 3u;
            if (shift < 32u) {
                block.x |= index << shift;
            }

            if (shift > 29u) {
                block.y |= shift < 32u ? index >> (32u - shift) : index << (shift - 32u);
            }
        }
    }

    return block;
}

// BC5 블록이다(두 채널).
uint4 CompressBc5Block(float first[16], float second[16]) {
    return uint4(CompressBc4Block(first), CompressBc4Block(second));
}

// BC3 블록이다(색과 알파).
uint4 CompressBc3Block(float3 colors[16], float alphas[16]) {
    return uint4(CompressBc4Block(alphas), CompressBcColors(colors));
}

// 색을 YCoCg로 바꿔 넣은 BC3 블록이다. DecodeScaledYCoCg로 읽는다. 텍스처 형식은 sRGB가 아니다.
uint4 CompressBc3YCoCgBlock(float3 colors[16]) {
    float3 chroma[16];
    float luma[16];
    ScaleYCoCgBlock(colors, chroma, luma);
    return CompressBc3Block(chroma, luma);
}
