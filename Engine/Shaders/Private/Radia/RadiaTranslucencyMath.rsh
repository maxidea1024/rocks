// 반투명 간접광 볼륨의 자원 없는 함수다(Docs/Design/Renderer 37.5p절 3·4.1, UE LumenTranslucencyVolumeShared.ush). "칸"은
// froxel이고, 칸 좌표는 연속이며 칸 (x, y, z)의 가운데가 (x, y, z) + 0.5다.
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Shared/RadiaTranslucencyLayout.h"

// view 깊이(cm)의 slice 좌표다.
float RadiaTranslucencySliceOf(float viewDepth) {
    return log2(max(viewDepth, 0.0) * RadiaTranslucencyDepthScale + 1.0) * RadiaTranslucencySlicesPerOctave;
}

float RadiaTranslucencyDepthOf(float slice) {
    return (exp2(slice / RadiaTranslucencySlicesPerOctave) - 1.0) / RadiaTranslucencyDepthScale;
}

// 칸의 밝기가 있는 texel이다. 밝기 × 방향은 cells.y만큼 아래다.
uint2 RadiaTranslucencyTexelOf(uint3 cell, uint3 cells) {
    return uint2(cell.z * cells.x + cell.x, cell.y);
}

// 그 반대다.
uint3 RadiaTranslucencyCellOf(uint2 texel, uint3 cells) {
    return uint3(texel.x % cells.x, texel.y, texel.x / cells.x);
}

// 칸 하나, 또는 여러 칸을 섞은 빛이다. 노출을 뺀 값이다.
struct RadiaTranslucencyLight {
    // 모든 방향의 밝기의 평균이다.
    float3 average;
    // 밝기(휘도) × 방향의 평균이다.
    float3 moment;
    // 값이 있는 칸의 비율이다. 0이면 나머지를 쓰지 않는다.
    float valid;
};

struct RadiaTranslucencySpot {
    // 섞는 두 slice에서의 bilinear 자리(texel 단위)다.
    float2 lower;
    float2 upper;
    float between;
};

// 칸 좌표 at의 자리다. 격자 밖은 가장자리의 칸이다.
RadiaTranslucencySpot FindRadiaTranslucencySpot(float3 at, uint3 cells) {
    const float2 size = float2(cells.xy);
    const float2 inside = clamp(at.xy, float2(0.5, 0.5), max(size - 0.5, float2(0.5, 0.5)));
    const float slice = clamp(at.z - 0.5, 0.0, float(cells.z) - 1.0);
    const float lower = floor(slice);
    const float upper = min(lower + 1.0, float(cells.z) - 1.0);
    RadiaTranslucencySpot spot;
    spot.lower = float2(lower * size.x + inside.x, inside.y);
    spot.upper = float2(upper * size.x + inside.x, inside.y);
    spot.between = slice - lower;
    return spot;
}

// 칸 좌표 at의 빛이다. volume의 왼쪽 위에 cells 크기의 볼륨이 있어야 하고, clampSampler는 bilinear clamp다. 값이 없는
// 칸은 빼고 섞는다.
RadiaTranslucencyLight SampleRadiaTranslucency(Texture2D<float4> volume, SamplerState clampSampler, float3 at,
                                               uint3 cells) {
    uint width = 0u;
    uint height = 0u;
    volume.GetDimensions(width, height);
    const float2 invSize = 1.0 / float2(float(width), float(height));
    const float2 down = float2(0.0, float(cells.y));
    const RadiaTranslucencySpot spot = FindRadiaTranslucencySpot(at, cells);
    const float4 average = lerp(volume.SampleLevel(clampSampler, spot.lower * invSize, 0.0),
                                volume.SampleLevel(clampSampler, spot.upper * invSize, 0.0), spot.between);
    const float4 moment = lerp(volume.SampleLevel(clampSampler, (spot.lower + down) * invSize, 0.0),
                               volume.SampleLevel(clampSampler, (spot.upper + down) * invSize, 0.0), spot.between);
    const float weight = average.a > 0.0 ? 1.0 / average.a : 0.0;
    RadiaTranslucencyLight light;
    light.average = average.rgb * weight;
    light.moment = moment.rgb * weight;
    light.valid = average.a;
    return light;
}

// 두 단계까지의 빛을 푼다. toward 쪽의 1차항에 scale을 곱한다.
float3 RadiaTranslucencyToward(RadiaTranslucencyLight light, float3 toward, float scale) {
    const float3 color = light.average / max(Luminance(light.average), 1.0e-6);
    return max(light.average + color * (scale * dot(light.moment, toward)), 0.0);
}

// 법선 normal인 표면의 조도 ÷ π다.
float3 RadiaTranslucencyDiffuse(RadiaTranslucencyLight light, float3 normal) {
    return RadiaTranslucencyToward(light, normal, 2.0);
}

// 위상 함수의 비대칭이 phaseG인 매질이 카메라 쪽으로 산란하는 빛이다. view는 카메라에서 매질로 가는 방향이다.
float3 RadiaTranslucencyScattering(RadiaTranslucencyLight light, float3 view, float phaseG) {
    return RadiaTranslucencyToward(light, view, 3.0 * phaseG);
}
