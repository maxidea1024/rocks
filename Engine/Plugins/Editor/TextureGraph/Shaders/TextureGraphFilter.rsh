// 이웃 화소를 읽거나 읽는 자리를 옮기는 필터 노드다(Docs/Design/TextureGraph.ko.md 5.5절).
#pragma once

#include "/Engine/Private/TextureGraph/TextureGraphInputs.rsh"

// 계산 번호다. C++ TextureShaderKernel의 Filter 묶음과 같은 순서다.
#define FILTER_WARP 0u
#define FILTER_DIRECTIONAL_WARP 1u
#define FILTER_SWIRL 2u
#define FILTER_TRANSFORM 3u
#define FILTER_MIRROR 4u
#define FILTER_MAKE_SEAMLESS 5u
#define FILTER_SLOPE_BLUR 6u
#define FILTER_LINE_BLUR 7u
#define FILTER_EDGE_DETECT 8u
#define FILTER_NORMAL 9u
#define FILTER_OCCLUSION 10u
#define FILTER_CURVATURE 11u

#define LINE_BLUR_SAMPLES 64u
#define OCCLUSION_DIRECTIONS 8u
#define OCCLUSION_STEPS 6u

static const float FilterFullTurn = 6.28318530718;

// words0은 (가운데, 돌리는 각, 반지름), words1.x는 높이/폭이다.
float4 ShadeSwirl(float2 uv) {
    const float2 center = asfloat(Node.words0.xy);
    const float aspect = asfloat(Node.words1.x);
    const float2 offset = (uv - center) * float2(1.0, aspect);
    const float inside = saturate(1.0 - length(offset) / asfloat(Node.words0.w));
    const float turn = asfloat(Node.words0.z) * inside * inside;
    const float cosine = cos(turn);
    const float sine = sin(turn);
    return SampleInput0(center + float2(offset.x * cosine - offset.y * sine,
                                        (offset.x * sine + offset.y * cosine) / aspect));
}

// words0은 (옮김, cos, sin), words1은 (반복, 한 축의 표본 수)다.
float4 ShadeTransform(uint2 at) {
    const float2 offset = asfloat(Node.words0.xy);
    const float cosine = asfloat(Node.words0.z);
    const float sine = asfloat(Node.words0.w);
    const float2 tiling = asfloat(Node.words1.xy);
    const uint samples = Node.words1.z;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [loop] for (uint row = 0u; row < samples; ++row) {
        [loop] for (uint column = 0u; column < samples; ++column) {
            const float2 inside = (float2(column, row) + 0.5) / float(samples);
            const float2 position = (float2(at) + inside) / float2(Node.pass.xy) - 0.5;
            const float2 turned = float2(position.x * cosine + position.y * sine,
                                         position.y * cosine - position.x * sine);
            sum += SampleInput0(turned * tiling + 0.5 - offset);
        }
    }

    return sum / float(samples * samples);
}

// words0은 (기울기를 재는 거리, 한 걸음, 폭/높이), words1.x는 표본 수다.
float4 ShadeSlopeBlur(float2 uv) {
    const float2 reach = asfloat(Node.words0.xy);
    const float distance = asfloat(Node.words0.z);
    const float aspect = asfloat(Node.words0.w);
    const uint samples = Node.words1.x;
    float2 position = uv;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [loop] for (uint at = 0u; at < samples; ++at) {
        const float2 slope = float2(SampleInput1(position + float2(reach.x, 0.0)).r -
                                        SampleInput1(position - float2(reach.x, 0.0)).r,
                                    SampleInput1(position + float2(0.0, reach.y)).r -
                                        SampleInput1(position - float2(0.0, reach.y)).r);
        const float scale = distance / max(length(slope), reach.x * 2.0);
        position -= slope * scale * float2(1.0, aspect);
        sum += SampleInput0(position);
    }

    return sum / float(samples);
}

// words0은 (한쪽으로 번지는 거리 또는 가운데, Radial의 배율, Radial인지)다.
float4 ShadeLineBlur(float2 uv) {
    const float2 value = asfloat(Node.words0.xy);
    const float2 reach = Node.words0.w != 0u ? (uv - value) * asfloat(Node.words0.z) : value;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [loop] for (uint at = 0u; at < LINE_BLUR_SAMPLES; ++at) {
        const float offset = (float(at) + 0.5) * (2.0 / float(LINE_BLUR_SAMPLES)) - 1.0;
        sum += SampleInput0(uv + reach * offset);
    }

    return sum / float(LINE_BLUR_SAMPLES);
}

// words0은 (읽는 거리, 세기)다.
float4 ShadeEdges(float2 uv) {
    const float2 reach = asfloat(Node.words0.xy);
    float3x3 values;
    [unroll] for (int y = 0; y < 3; ++y) {
        [unroll] for (int x = 0; x < 3; ++x) {
            values[y][x] = Luminance(SampleInput0(uv + float2(x - 1, y - 1) * reach));
        }
    }

    const float dx = (values[0][2] + 2.0 * values[1][2] + values[2][2]) -
                     (values[0][0] + 2.0 * values[1][0] + values[2][0]);
    const float dy = (values[2][0] + 2.0 * values[2][1] + values[2][2]) -
                     (values[0][0] + 2.0 * values[0][1] + values[0][2]);
    return GrayColor(saturate(sqrt(dx * dx + dy * dy) * 0.25 * asfloat(Node.words0.z)));
}

// words0은 (기울기의 배율, 초록의 부호)다.
float4 ShadeNormal(uint2 at) {
    const uint2 size = Node.pass.xy;
    const uint2 before = uint2(at.x == 0u ? size.x - 1u : at.x - 1u, at.y == 0u ? size.y - 1u : at.y - 1u);
    const uint2 after = uint2(at.x + 1u == size.x ? 0u : at.x + 1u, at.y + 1u == size.y ? 0u : at.y + 1u);
    const float2 slope = float2(LoadInput0(uint2(after.x, at.y)).r - LoadInput0(uint2(before.x, at.y)).r,
                                LoadInput0(uint2(at.x, after.y)).r - LoadInput0(uint2(at.x, before.y)).r);
    const float2 tilt = slope * float2(-1.0, asfloat(Node.words0.y)) * asfloat(Node.words0.x);
    const float3 normal = float3(tilt, 1.0) / sqrt(dot(tilt, tilt) + 1.0);
    return float4(normal * 0.5 + 0.5, 1.0);
}

// words0은 (반지름, 높이의 배율, 세기, 폭/높이)다.
float4 ShadeOcclusion(float2 uv) {
    const float radius = asfloat(Node.words0.x);
    const float depth = asfloat(Node.words0.y);
    const float aspect = asfloat(Node.words0.w);
    const float center = SampleInput0(uv).r;
    float hidden = 0.0;
    [loop] for (uint direction = 0u; direction < OCCLUSION_DIRECTIONS; ++direction) {
        const float angle = FilterFullTurn * float(direction) / float(OCCLUSION_DIRECTIONS);
        const float2 along = float2(cos(angle), sin(angle) * aspect);
        // 그 방향에서 하늘을 가리는 가장 높은 각도의 기울기다.
        float horizon = 0.0;
        [loop] for (uint at = 1u; at <= OCCLUSION_STEPS; ++at) {
            const float distance = radius * float(at) / float(OCCLUSION_STEPS);
            horizon = max(horizon, (SampleInput0(uv + along * distance).r - center) * depth / distance);
        }

        hidden += horizon / sqrt(1.0 + horizon * horizon);
    }

    return GrayColor(saturate(1.0 - hidden / float(OCCLUSION_DIRECTIONS) * asfloat(Node.words0.z)));
}

// words0은 (읽는 거리, 세기)다.
float4 ShadeCurvature(float2 uv) {
    const float2 reach = asfloat(Node.words0.xy);
    const float around = (SampleInput0(uv - float2(reach.x, 0.0)).r + SampleInput0(uv + float2(reach.x, 0.0)).r +
                          SampleInput0(uv - float2(0.0, reach.y)).r + SampleInput0(uv + float2(0.0, reach.y)).r) *
                         0.25;
    return GrayColor(saturate((SampleInput0(uv).r - around) * asfloat(Node.words0.z) + 0.5));
}

float4 ShadeFilter(uint kernel, uint2 at) {
    const float2 uv = (float2(at) + 0.5) / float2(Node.pass.xy);
    switch (kernel) {
    case FILTER_WARP:
        return SampleInput0(uv + (LoadInput1(at).rg - 0.5) * asfloat(Node.words0.x));
    case FILTER_DIRECTIONAL_WARP:
        return SampleInput0(uv - asfloat(Node.words0.xy) * LoadInput1(at).r);
    case FILTER_SWIRL:
        return ShadeSwirl(uv);
    case FILTER_TRANSFORM:
        return ShadeTransform(at);
    case FILTER_MIRROR: {
        const uint2 opposite = Node.pass.xy - 1u - at;
        return LoadInput0(uint2(Node.words0.x != 0u ? min(at.x, opposite.x) : at.x,
                                Node.words0.y != 0u ? min(at.y, opposite.y) : at.y));
    }
    case FILTER_MAKE_SEAMLESS: {
        const float2 border = min(uv, 1.0 - uv);
        const float t = saturate(min(border.x, border.y) / asfloat(Node.words0.x));
        return lerp(SampleInput0(uv + 0.5), SampleInput0(uv), t * t * (3.0 - 2.0 * t));
    }
    case FILTER_SLOPE_BLUR:
        return ShadeSlopeBlur(uv);
    case FILTER_LINE_BLUR:
        return ShadeLineBlur(uv);
    case FILTER_EDGE_DETECT:
        return ShadeEdges(uv);
    case FILTER_NORMAL:
        return ShadeNormal(at);
    case FILTER_OCCLUSION:
        return ShadeOcclusion(uv);
    default:
        return ShadeCurvature(uv);
    }
}
