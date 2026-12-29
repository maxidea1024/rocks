// ETC2·EAC 블록을 compute shader에서 만든다(Docs/Design/VirtualTexture 4.1절, EngineShaders 4.21절).
// BC를 읽지 못하는 장치(OpenGL ES 3)가 쓴다. 입력은 텍스처에 저장되는 값이다: sRGB 형식에 넣을 색은 미리
// sRGB로 바꾼다.
//
// 색 블록은 ETC1의 두 방식(individual, differential)을 나누는 방향마다, 그리고 ETC2의 planar를 모두
// 계산해 오차가 가장 작은 것을 쓴다. ETC2의 T·H 방식은 만들지 않는다: 색이 크게 다른 두 무리가 섞인
// 블록에서만 낫고, 찾는 비용이 나머지 전체보다 크다.
//
// 근거: Khronos Data Format Specification 1.3의 "ETC2 Compressed Texture Image Formats"(배치와 푸는
// 식), Ström, Pettersson, "ETC2: Texture Compression using Invalid Combinations", 2007.
//
// 사용 예:
//   float3 colors[16];  // texel (x, y) = colors[y * 4 + x]
//   Blocks[blockPosition] = SplitBlockWords(CompressEtc2RgbBlock(colors));  // RWTexture2D<uint4>
#pragma once

#include "/Engine/Private/Compute/BlockCompressionCommon.rsh"

// ETC1 표마다의 두 수정값이다. 나머지 둘은 부호를 바꾼 값이고 세 채널에 함께 더한다.
static const uint EtcTableCount = 8u;
static const float2 EtcModifiers[8] = {
    float2(2.0, 8.0),   float2(5.0, 17.0),  float2(9.0, 29.0),   float2(13.0, 42.0),
    float2(18.0, 60.0), float2(24.0, 80.0), float2(33.0, 106.0), float2(47.0, 183.0),
};

// EAC 표마다의 음수 수정값 넷의 크기다. 양수 넷은 여기서 1을 뺀 값이다.
static const uint EacTableCount = 16u;
static const float4 EacModifiers[16] = {
    float4(3.0, 6.0, 9.0, 15.0), float4(3.0, 7.0, 10.0, 13.0), float4(2.0, 5.0, 8.0, 13.0),
    float4(2.0, 4.0, 6.0, 13.0), float4(3.0, 6.0, 8.0, 12.0),  float4(3.0, 7.0, 9.0, 11.0),
    float4(4.0, 7.0, 8.0, 11.0), float4(3.0, 5.0, 8.0, 11.0),  float4(2.0, 6.0, 8.0, 10.0),
    float4(2.0, 5.0, 8.0, 10.0), float4(2.0, 4.0, 8.0, 10.0),  float4(2.0, 5.0, 7.0, 10.0),
    float4(3.0, 4.0, 7.0, 10.0), float4(1.0, 2.0, 3.0, 10.0),  float4(4.0, 6.0, 8.0, 9.0),
    float4(3.0, 5.0, 7.0, 9.0),
};

// ETC의 64 bit 값은 big endian으로 놓인다.
uint SwapBlockBytes(uint value) {
    value = ((value & 0x00ff00ffu) << 8u) | ((value >> 8u) & 0x00ff00ffu);
    return (value << 16u) | (value >> 16u);
}

// 가장 작은 성분의 번호다.
uint SmallestComponent(float4 values) {
    float2 pairs = min(values.xz, values.yw);
    if (pairs.x <= pairs.y) {
        return values.x <= values.y ? 0u : 1u;
    }

    return values.z <= values.w ? 2u : 3u;
}

// 블록을 둘로 나눈 반쪽의 item번(0–7) texel이다. 뒤집지 않으면 왼쪽과 오른쪽, 뒤집으면 위와 아래다.
uint EtcHalfTexel(bool flipped, uint side, uint item) {
    return flipped ? side * 8u + item : (item >> 1u) * 4u + (item & 1u) + side * 2u;
}

// 색 하나와 표의 네 색 사이의 거리 제곱이다. 성분 번호가 곧 블록에 적는 index다.
float4 EtcDistances(float3 source, float3 base, float2 modifiers) {
    float4 offsets = float4(modifiers, -modifiers);
    float4 red = clamp(base.r + offsets, 0.0, 255.0) - source.r;
    float4 green = clamp(base.g + offsets, 0.0, 255.0) - source.g;
    float4 blue = clamp(base.b + offsets, 0.0, 255.0) - source.b;
    return red * red + green * green + blue * blue;
}

// ETC1 방식 하나로 압축한 결과다. 끝 색은 양자화한 눈금(individual 4 bit, differential 5 bit)이다.
struct EtcFit {
    float3 firstLevels;
    float3 secondLevels;
    uint firstTable;
    uint secondTable;
    bool differential;
    bool flipped;
    float error;
};

// 눈금 → 0–255다. 윗 bit를 되풀이해 채운다.
float3 ExpandEtcLevels(float3 levels, bool differential) {
    return differential ? levels * 8.0 + floor(levels / 4.0) : levels * 17.0;
}

// 반쪽 하나에 가장 나은 표를 고른다. 돌려주는 값은 (표 번호, 오차)다.
float2 ChooseEtcTable(float3 colors[16], float3 base, bool flipped, uint side) {
    float2 best = float2(0.0, 1.0e9);
    for (uint table = 0u; table < EtcTableCount; ++table) {
        float error = 0.0;
        for (uint item = 0u; item < 8u; ++item) {
            float4 distances =
                EtcDistances(colors[EtcHalfTexel(flipped, side, item)], base, EtcModifiers[table]);
            error += min(min(distances.x, distances.y), min(distances.z, distances.w));
        }

        if (error < best.y) {
            best = float2(float(table), error);
        }
    }

    return best;
}

// 두 반쪽의 색을 눈금에 맞추고 표를 고른다.
EtcFit FitEtcHalves(float3 colors[16], float3 first, float3 second, bool differential,
                    bool flipped) {
    float largest = differential ? 31.0 : 15.0;
    EtcFit fit;
    fit.firstLevels = clamp(floor(first * (largest / 255.0) + 0.5), 0.0, largest);
    fit.secondLevels = clamp(floor(second * (largest / 255.0) + 0.5), 0.0, largest);
    // differential의 둘째 색은 첫 색에서 −4–3 눈금 안에 있다.
    if (differential) {
        fit.secondLevels =
            fit.firstLevels + clamp(fit.secondLevels - fit.firstLevels, -4.0, 3.0);
    }

    float2 firstChoice =
        ChooseEtcTable(colors, ExpandEtcLevels(fit.firstLevels, differential), flipped, 0u);
    float2 secondChoice =
        ChooseEtcTable(colors, ExpandEtcLevels(fit.secondLevels, differential), flipped, 1u);
    fit.firstTable = uint(firstChoice.x);
    fit.secondTable = uint(secondChoice.x);
    fit.differential = differential;
    fit.flipped = flipped;
    fit.error = firstChoice.y + secondChoice.y;
    return fit;
}

// 고른 수정값을 뺀 색의 평균이다. 다음 시도의 반쪽 색으로 쓴다.
float3 RefineEtcHalf(float3 colors[16], EtcFit fit, uint side) {
    float3 base = ExpandEtcLevels(side == 0u ? fit.firstLevels : fit.secondLevels, fit.differential);
    float2 modifiers = EtcModifiers[side == 0u ? fit.firstTable : fit.secondTable];
    float4 offsets = float4(modifiers, -modifiers);
    float3 total = float3(0.0, 0.0, 0.0);
    for (uint item = 0u; item < 8u; ++item) {
        float3 source = colors[EtcHalfTexel(fit.flipped, side, item)];
        total += source - offsets[SmallestComponent(EtcDistances(source, base, modifiers))];
    }

    return total / 8.0;
}

uint2 PackEtcFit(float3 colors[16], EtcFit fit) {
    uint3 first = uint3(fit.firstLevels);
    uint3 second = uint3(fit.secondLevels);
    uint high;
    if (fit.differential) {
        uint3 difference = uint3(int3(second) - int3(first)) & 7u;
        high = (first.r << 27u) | (difference.r << 24u) | (first.g << 19u) |
               (difference.g << 16u) | (first.b << 11u) | (difference.b << 8u) | 2u;
    } else {
        high = (first.r << 28u) | (second.r << 24u) | (first.g << 20u) | (second.g << 16u) |
               (first.b << 12u) | (second.b << 8u);
    }

    high |= (fit.firstTable << 5u) | (fit.secondTable << 2u) | (fit.flipped ? 1u : 0u);
    // index의 윗 bit가 bit 16부터, 아랫 bit가 bit 0부터 있고 texel은 열을 먼저 센다.
    uint low = 0u;
    for (uint side = 0u; side < 2u; ++side) {
        float3 base =
            ExpandEtcLevels(side == 0u ? fit.firstLevels : fit.secondLevels, fit.differential);
        float2 modifiers = EtcModifiers[side == 0u ? fit.firstTable : fit.secondTable];
        for (uint item = 0u; item < 8u; ++item) {
            uint texel = EtcHalfTexel(fit.flipped, side, item);
            uint index = SmallestComponent(EtcDistances(colors[texel], base, modifiers));
            uint position = (texel & 3u) * 4u + (texel >> 2u);
            low |= ((index & 1u) << position) | ((index >> 1u) << (position + 16u));
        }
    }

    return uint2(SwapBlockBytes(high), SwapBlockBytes(low));
}

// planar 방식이다: 원점과 가로·세로 끝의 세 색(6·7·6 bit)을 잇는 평면이다. 고른 기울기와 한 색에 맞다.
struct EtcPlane {
    uint3 origin;
    uint3 horizontal;
    uint3 vertical;
    float error;
};

uint3 QuantizeEtcPlane(float3 color) {
    static const float3 Levels = float3(63.0, 127.0, 63.0);
    return uint3(clamp(floor(color * (Levels / 255.0) + 0.5), 0.0, Levels));
}

float3 ExpandEtcPlane(uint3 levels) {
    return float3(float((levels.r << 2u) | (levels.r >> 4u)),
                  float((levels.g << 1u) | (levels.g >> 6u)),
                  float((levels.b << 2u) | (levels.b >> 4u)));
}

EtcPlane FitEtcPlane(float3 colors[16]) {
    float3 average = float3(0.0, 0.0, 0.0);
    float3 slopeX = float3(0.0, 0.0, 0.0);
    float3 slopeY = float3(0.0, 0.0, 0.0);
    uint texel;
    for (texel = 0u; texel < BlockTexels; ++texel) {
        // 자리 제곱의 합이 20이다.
        average += colors[texel] / float(BlockTexels);
        slopeX += colors[texel] * ((float(texel & 3u) - 1.5) / 20.0);
        slopeY += colors[texel] * ((float(texel >> 2u) - 1.5) / 20.0);
    }

    float3 origin = average - (slopeX + slopeY) * 1.5;
    EtcPlane plane;
    plane.origin = QuantizeEtcPlane(origin);
    plane.horizontal = QuantizeEtcPlane(origin + slopeX * 4.0);
    plane.vertical = QuantizeEtcPlane(origin + slopeY * 4.0);
    plane.error = 0.0;
    float3 start = ExpandEtcPlane(plane.origin);
    float3 stepX = ExpandEtcPlane(plane.horizontal) - start;
    float3 stepY = ExpandEtcPlane(plane.vertical) - start;
    for (texel = 0u; texel < BlockTexels; ++texel) {
        float3 decoded = floor((stepX * float(texel & 3u) + stepY * float(texel >> 2u) +
                                start * 4.0 + 2.0) /
                               4.0);
        float3 difference = clamp(decoded, 0.0, 255.0) - colors[texel];
        plane.error += dot(difference, difference);
    }

    return plane;
}

// planar는 differential의 파랑이 5 bit를 넘치는 것으로 나타낸다. 빨강과 초록은 넘치지 않아야 하므로
// 쓰지 않는 bit로 맞춘다.
uint2 PackEtcPlane(EtcPlane plane) {
    uint3 origin = plane.origin;
    uint3 horizontal = plane.horizontal;
    uint3 vertical = plane.vertical;
    // 빨강: 5 bit 색은 (빈 bit, RO 5–2), 더하는 값은 (RO 1–0, GO 6)이다.
    uint high = (origin.r << 25u) | ((origin.g >> 6u) << 24u);
    if ((origin.r & 2u) != 0u &&
        (origin.r >> 2u) + (((origin.r & 1u) << 1u) | (origin.g >> 6u)) < 4u) {
        high |= 1u << 31u;
    }

    // 초록: 색은 (빈 bit, GO 5–2), 더하는 값은 (GO 1–0, BO 5)다.
    high |= ((origin.g & 63u) << 17u) | ((origin.b >> 5u) << 16u);
    if ((origin.g & 2u) != 0u &&
        ((origin.g >> 2u) & 15u) + (((origin.g & 1u) << 1u) | (origin.b >> 5u)) < 4u) {
        high |= 1u << 23u;
    }

    // 파랑: 색은 (빈 bit 셋, BO 4–3), 더하는 값은 (빈 bit, BO 2–1)이다. 색이 28 이상이거나 더하는 값이
    // 음수이게 해서 늘 넘친다.
    uint upper = (origin.b >> 3u) & 3u;
    uint lower = (origin.b >> 1u) & 3u;
    high |= (upper << 11u) | (lower << 8u) | ((origin.b & 1u) << 7u);
    high |= upper + lower < 4u ? 1u << 10u : 7u << 13u;
    // differential bit다.
    high |= ((horizontal.r >> 1u) << 2u) | 2u | (horizontal.r & 1u);
    uint low = (horizontal.g << 25u) | (horizontal.b << 19u) | (vertical.r << 13u) |
               (vertical.g << 6u) | vertical.b;
    return uint2(SwapBlockBytes(high), SwapBlockBytes(low));
}

// ETC2 RGB8 블록이다. ETC2 RGBA8의 색 부분이기도 하다.
uint2 CompressEtc2RgbBlock(float3 source[16]) {
    float3 colors[16];
    for (uint texel = 0u; texel < BlockTexels; ++texel) {
        colors[texel] = saturate(source[texel]) * 255.0;
    }

    EtcFit best;
    best.firstLevels = float3(0.0, 0.0, 0.0);
    best.secondLevels = float3(0.0, 0.0, 0.0);
    best.firstTable = 0u;
    best.secondTable = 0u;
    best.differential = false;
    best.flipped = false;
    best.error = 1.0e9;
    for (uint choice = 0u; choice < 4u; ++choice) {
        bool flipped = (choice & 1u) != 0u;
        bool differential = (choice & 2u) != 0u;
        float3 first = float3(0.0, 0.0, 0.0);
        float3 second = float3(0.0, 0.0, 0.0);
        for (uint item = 0u; item < 8u; ++item) {
            first += colors[EtcHalfTexel(flipped, 0u, item)] / 8.0;
            second += colors[EtcHalfTexel(flipped, 1u, item)] / 8.0;
        }

        EtcFit fit = FitEtcHalves(colors, first, second, differential, flipped);
        if (fit.error < best.error) {
            best = fit;
        }

        fit = FitEtcHalves(colors, RefineEtcHalf(colors, fit, 0u), RefineEtcHalf(colors, fit, 1u),
                           differential, flipped);
        if (fit.error < best.error) {
            best = fit;
        }
    }

    EtcPlane plane = FitEtcPlane(colors);
    uint2 block;
    if (plane.error < best.error) {
        block = PackEtcPlane(plane);
    } else {
        block = PackEtcFit(colors, best);
    }

    return block;
}

// EAC 블록 하나의 값이다. 푼 값은 clamp(base × unit + offset + 수정값 × step)이다.
struct EacFit {
    float base;
    float multiplier;
    uint table;
    float error;
};

// EAC 값의 눈금이다. ETC2 알파는 8 bit이고, R11은 11 bit이며 배율 0이 8분의 1 눈금이다.
struct EacScale {
    float largest;
    float unit;
    float offset;
    float smallestMultiplier;
};

EacScale MakeEacScale(bool elevenBits) {
    EacScale scale;
    scale.largest = elevenBits ? 2047.0 : 255.0;
    scale.unit = elevenBits ? 8.0 : 1.0;
    scale.offset = elevenBits ? 4.0 : 0.0;
    scale.smallestMultiplier = elevenBits ? 0.0 : 1.0;
    return scale;
}

float EacStep(EacScale scale, float multiplier) {
    return multiplier == 0.0 ? 1.0 : multiplier * scale.unit;
}

// 음수 수정값 넷(index 0–3)과 양수 넷(index 4–7)으로 푼 값과의 거리다.
float4 EacNegativeDistances(float value, float center, float step, float4 modifiers, float largest) {
    return abs(clamp(center - modifiers * step, 0.0, largest) - value);
}

float4 EacPositiveDistances(float value, float center, float step, float4 modifiers, float largest) {
    return abs(clamp(center + (modifiers - 1.0) * step, 0.0, largest) - value);
}

// ETC2 알파(elevenBits 거짓)와 EAC R11(참) 블록이다. 표마다 값의 범위를 덮는 배율의 앞뒤 둘을 해 본다.
uint2 CompressEacValues(float source[16], bool elevenBits) {
    EacScale scale = MakeEacScale(elevenBits);
    float values[16];
    float lowest = scale.largest;
    float highest = 0.0;
    uint texel;
    for (texel = 0u; texel < BlockTexels; ++texel) {
        values[texel] = saturate(source[texel]) * scale.largest;
        lowest = min(lowest, values[texel]);
        highest = max(highest, values[texel]);
    }

    EacFit best;
    best.base = 0.0;
    best.multiplier = 1.0;
    best.table = 0u;
    best.error = 1.0e12;
    for (uint choice = 0u; choice < EacTableCount * 2u; ++choice) {
        uint table = choice >> 1u;
        float4 modifiers = EacModifiers[table];
        float wanted = (highest - lowest) / ((modifiers.w * 2.0 - 1.0) * scale.unit);
        float multiplier = clamp(floor(wanted) + float(choice & 1u), scale.smallestMultiplier, 15.0);
        float step = EacStep(scale, multiplier);
        // 수정값의 가운데는 −0.5다.
        float base = clamp(floor(((lowest + highest + step) * 0.5 - scale.offset) / scale.unit + 0.5),
                           0.0, 255.0);
        float center = base * scale.unit + scale.offset;
        float error = 0.0;
        for (texel = 0u; texel < BlockTexels; ++texel) {
            float4 nearest = min(
                EacNegativeDistances(values[texel], center, step, modifiers, scale.largest),
                EacPositiveDistances(values[texel], center, step, modifiers, scale.largest));
            float distance = min(min(nearest.x, nearest.y), min(nearest.z, nearest.w));
            error += distance * distance;
        }

        if (error < best.error) {
            best.base = base;
            best.multiplier = multiplier;
            best.table = table;
            best.error = error;
        }
    }

    float bestStep = EacStep(scale, best.multiplier);
    float bestCenter = best.base * scale.unit + scale.offset;
    float4 bestModifiers = EacModifiers[best.table];
    uint high = (uint(best.base) << 24u) | (uint(best.multiplier) << 20u) | (best.table << 16u);
    uint low = 0u;
    for (texel = 0u; texel < BlockTexels; ++texel) {
        float4 negative = EacNegativeDistances(values[texel], bestCenter, bestStep, bestModifiers,
                                               scale.largest);
        float4 positive = EacPositiveDistances(values[texel], bestCenter, bestStep, bestModifiers,
                                               scale.largest);
        uint negativeIndex = SmallestComponent(negative);
        uint positiveIndex = SmallestComponent(positive);
        uint index = negative[negativeIndex] <= positive[positiveIndex] ? negativeIndex
                                                                        : positiveIndex + 4u;
        // 첫 texel의 index가 bit 45에 있고 열을 먼저 센다. 여섯째는 두 word에 걸친다.
        uint shift = 45u - ((texel & 3u) * 4u + (texel >> 2u)) * 3u;
        if (shift >= 32u) {
            high |= index << (shift - 32u);
        } else {
            low |= index << shift;
            high |= shift > 29u ? index >> (32u - shift) : 0u;
        }
    }

    return uint2(SwapBlockBytes(high), SwapBlockBytes(low));
}

// EAC R11 블록이다.
uint2 CompressEacR11Block(float values[16]) {
    return CompressEacValues(values, true);
}

// EAC RG11 블록이다(두 채널).
uint4 CompressEacRg11Block(float first[16], float second[16]) {
    return uint4(CompressEacValues(first, true), CompressEacValues(second, true));
}

// ETC2 RGBA8 블록이다(색과 알파).
uint4 CompressEtc2RgbaBlock(float3 colors[16], float alphas[16]) {
    return uint4(CompressEacValues(alphas, false), CompressEtc2RgbBlock(colors));
}

// 색을 YCoCg로 바꿔 넣은 ETC2 RGBA8 블록이다. DecodeScaledYCoCg로 읽는다. 텍스처 형식은 sRGB가 아니다.
// ETC1 방식은 세 채널에 같은 값을 더해 배율(b)을 깨뜨리므로 planar만 쓴다. 배율은 그대로 남는다.
uint4 CompressEtc2YCoCgBlock(float3 colors[16]) {
    float3 chroma[16];
    float luma[16];
    ScaleYCoCgBlock(colors, chroma, luma);
    for (uint texel = 0u; texel < BlockTexels; ++texel) {
        chroma[texel] *= 255.0;
    }

    return uint4(CompressEacValues(luma, false), PackEtcPlane(FitEtcPlane(chroma)));
}
