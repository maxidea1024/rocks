// 글린트다(Docs/Design/LayeredSurface 12.2절): 표면에 흩어진 작은 거울 조각이 half 벡터를 향한 수로 GGX lobe를 나눈다.
// 근거: Deliot, Belcour, "Real-Time Rendering of Glinty Appearance using Distributed Binomial Laws on Anisotropic
// Grids", HPG 2023. 화소가 덮는 UV 타원을 크기·축 비·방향이 두 배씩인 격자들로 나누고, 격자 꼭짓점마다 조각 수를
// 정수 해시로 뽑아 섞는다. 텍스처가 없고, 씨앗이 표면과 half 벡터에만 매여 카메라가 움직여도 자리가 그대로다.
//
// 사용 예:
//   const float ratio = LayeredGlintRatio(density, uv, uvDx, uvDy, slope, alpha, D(h) / D(n));
//   specular *= ratio; // 평균은 density다
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Math/IntegerHash.rsh"

// UV 단위마다의 조각 자리 수(한 축)와, 조각 하나가 되비추는 lobe의 몫이다.
static const float GlintSlotsPerUv = 32768.0;
static const float GlintLobeShare = 0.034;
// 가장 큰 짧은 축(log2 자리)과 가장 큰 축 비(log2)다.
static const float GlintMaxFootprintLevel = 20.0;
static const float GlintMaxRatioLevel = 8.0;
// density가 이 값부터 1까지 매끄러운 GGX로 넘어간다(UE와 같다).
static const float GlintSmoothDensity = 0.95;
// 삼각 격자의 칸 크기 보정과 기울임이다. 칸의 넓이가 축의 곱과 같아진다.
static const float GlintGridScale = 0.7598357;
static const float GlintGridSkew = 0.3660254;

// 평균이 expected인 조각 수를 뽑는다. 조각 하나의 성공 확률이 GlintLobeShare보다 작아 이항 분포가 포아송 분포와
// 같다. 하나라도 있을 확률로 켜고(문턱은 완만하다), 나머지 수는 평균과 분산이 같은 로그 정규 분포로 뽑는다.
float SampleGlintCount(float expected, uint3 random) {
    const float hit = expected < 1.0e-2 ? expected * (1.0 - 0.5 * expected) : 1.0 - exp(-expected);
    const float ramp = max(min(hit, 1.0 - hit), 1.0e-12);
    const float gate = hit >= 1.0 ? 1.0 : saturate((hit - (float)random.x * 2.3283064e-10) / ramp + 0.5);
    float count = 0.0;
    if (gate > 0.0) {
        const float mean = expected / max(hit, 1.0e-30);
        const float excess = max(mean - 1.0, 1.0e-6);
        const float variance = max(mean * (1.0 - mean * exp(-expected)), 0.0);
        const float logVariance = log(1.0 + variance / (excess * excess));
        const float normal = sqrt(-2.0 * log(((float)random.y + 0.5) * 2.3283064e-10)) *
                             cos(TwoPi * ((float)random.z * 2.3283064e-10));
        count = gate * (1.0 + excess * exp(sqrt(logVariance) * normal - 0.5 * logVariance));
    }

    return count;
}

// UV 자리의 격자 하나다. level은 짧은 축(log2 자리), ratio는 축 비(log2), angle은 방향 번호다.
struct GlintGrid {
    float level;
    float ratio;
    float angle;
    float weight;
};

// GGX의 D(h)에 곱하는 비율이다. slope는 접평면에 투영한 half 벡터, alpha는 lobe의 α, lobeRatio는 D(h) / D(n)이다.
float LayeredGlintRatio(float density, float2 uv, float2 uvDx, float2 uvDy, float2 slope, float alpha,
                        float lobeRatio) {
    // UV 타원의 두 축이다(미분 행렬 J·Jᵀ의 고윳값).
    const float2 dx = uvDx * GlintSlotsPerUv;
    const float2 dy = uvDy * GlintSlotsPerUv;
    const float a = dx.x * dx.x + dy.x * dy.x;
    const float c = dx.y * dx.y + dy.y * dy.y;
    const float b = dx.x * dx.y + dy.x * dy.y;
    const float middle = 0.5 * (a + c);
    const float radius = sqrt(Pow2(0.5 * (a - c)) + b * b);
    const float major = max(sqrt(middle + radius), 1.0);
    const float minor = max(sqrt(max(middle - radius, 0.0)), 1.0);
    const float turn = radius > 1.0e-6 * middle ? frac(0.5 * atan2(2.0 * b, a - c) * InversePi) : 0.0;
    const float level = min(log2(minor), GlintMaxFootprintLevel);
    const float ratio = min(log2(major / minor), GlintMaxRatioLevel);
    const float level0 = floor(level);
    const float ratio0 = floor(ratio);
    const float ratioMix = ratio - ratio0;
    const float angles = exp2(ratio0);
    const float angle0 = min(floor(turn * angles), angles - 1.0);
    const float angleMix = turn * angles - angle0;

    // 축 비가 커지면 방향이 두 배로 나뉜다. 한 칸(위 방향 둘, 아래 방향 셋)을 삼각형 셋으로 나눠 꼭짓점을 섞는다.
    float3 cornerWeights = float3(1.0 - angleMix - 0.5 * ratioMix, angleMix - 0.5 * ratioMix, ratioMix);
    float3 cornerAngles = float3(angle0, angle0 + 1.0, 2.0 * angle0 + 1.0);
    float3 cornerRatios = float3(0.0, 0.0, 1.0);
    if (angleMix < 0.5 * ratioMix) {
        cornerWeights = float3(1.0 - ratioMix, ratioMix - 2.0 * angleMix, 2.0 * angleMix);
        cornerAngles = float3(angle0, 2.0 * angle0, 2.0 * angle0 + 1.0);
        cornerRatios = float3(0.0, 1.0, 1.0);
    } else if (angleMix > 1.0 - 0.5 * ratioMix) {
        cornerWeights = float3(1.0 - ratioMix, 2.0 * (1.0 - angleMix), ratioMix - 2.0 * (1.0 - angleMix));
        cornerAngles = float3(angle0 + 1.0, 2.0 * angle0 + 1.0, 2.0 * angle0 + 2.0);
        cornerRatios = float3(0.0, 1.0, 1.0);
    }

    // 크기 축까지 더한 각기둥은 [0, 1]을 경계 셋으로 나눈 구간 넷이다. 구간마다 격자 하나이고 길이가 무게다.
    const float levelStart = 1.0 - (level - level0);
    const float corner1 = cornerWeights.x;
    const float corner2 = cornerWeights.x + cornerWeights.y;
    const float lowest = min(corner1, levelStart);
    const float highest = max(corner2, levelStart);
    const float between = max(min(corner2, levelStart), corner1);
    const float4 starts = float4(0.0, lowest, between, highest);
    const float4 ends = float4(lowest, between, highest, 1.0);

    // half 벡터 평면의 칸이다. 칸의 넓이가 lobe 몫과 같다.
    const float2 cell = slope / (sqrt(Pi * GlintLobeShare) * max(alpha, 1.0e-4));
    const float2 cell0 = floor(cell);
    const float2 cellMix = cell - cell0;
    const float success = saturate(density) * GlintLobeShare * saturate(lobeRatio);
    float counted = 0.0;
    float slots = 0.0;
    [loop]
    for (uint segment = 0u; segment < 4u; ++segment) {
        const float4 pick = float4(segment == 0u, segment == 1u, segment == 2u, segment == 3u);
        const float start = dot(starts, pick);
        const float end = dot(ends, pick);
        const float center = 0.5 * (start + end);
        GlintGrid grid;
        grid.weight = max(end - start, 0.0);
        grid.level = level0 + (center > levelStart ? 1.0 : 0.0);
        const float3 corner = center < corner1 ? float3(1.0, 0.0, 0.0)
                                               : (center < corner2 ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0));
        grid.ratio = ratio0 + dot(cornerRatios, corner);
        const float directions = exp2(grid.ratio);
        const float index = dot(cornerAngles, corner);
        // 반 바퀴를 돌면 같은 타원이다.
        grid.angle = index >= directions ? index - directions : index;

        float sine = 0.0;
        float cosine = 1.0;
        sincos(Pi * grid.angle / directions, sine, cosine);
        const float2 along = float2(uv.x * cosine + uv.y * sine, uv.y * cosine - uv.x * sine) *
                             (GlintSlotsPerUv * GlintGridScale);
        const float2 position = along * float2(exp2(-grid.level - grid.ratio), exp2(-grid.level));
        const float2 skewed = position + (position.x + position.y) * GlintGridSkew;
        const float2 corner0 = floor(skewed);
        const float2 inside = skewed - corner0;
        const float2 middleStep = inside.x > inside.y ? float2(1.0, 0.0) : float2(0.0, 1.0);
        const float3 simplex = float3(1.0 - max(inside.x, inside.y), abs(inside.x - inside.y), min(inside.x, inside.y));
        const float gridSlots = grid.weight * exp2(2.0 * grid.level + grid.ratio);
        const uint gridId = (uint)grid.level | ((uint)grid.ratio << 5) | ((uint)grid.angle << 9);
        slots += gridSlots;
        if (grid.weight > 0.0) {
            [loop]
            for (uint draw = 0u; draw < 12u; ++draw) {
                const uint vertex = draw >> 2;
                const float2 cellStep = float2(draw & 1u, (draw >> 1) & 1u);
                const float2 vertexStep =
                    vertex == 0u ? float2(0.0, 0.0) : (vertex == 1u ? middleStep : float2(1.0, 1.0));
                const float vertexWeight = vertex == 0u ? simplex.x : (vertex == 1u ? simplex.y : simplex.z);
                const float2 cellWeights = cellStep * cellMix + (1.0 - cellStep) * (1.0 - cellMix);
                const int2 place = int2(corner0 + vertexStep);
                const int2 facing = int2(cell0 + cellStep);
                const uint4 random =
                    HashPcg4D(uint4(asuint(place), gridId, ((uint)facing.x & 0xFFFFu) | ((uint)facing.y << 16)));
                counted += vertexWeight * cellWeights.x * cellWeights.y *
                           SampleGlintCount(gridSlots * success, random.xyz);
            }
        }
    }

    const float ratioOfLobe = counted / max(slots * GlintLobeShare * max(lobeRatio, 1.0e-12), 1.0e-12);
    return lerp(ratioOfLobe, 1.0, saturate((density - GlintSmoothDensity) / (1.0 - GlintSmoothDensity)));
}
