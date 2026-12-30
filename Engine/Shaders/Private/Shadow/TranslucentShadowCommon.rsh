// 물체별 반투명 그림자 읽기다(Docs/Design/Renderer 52.12절 TLV6c3·c4 — UE ShadowProjectionCommon.ush
// CalculateTranslucencyShadowingDensity·CalculateTranslucencyShadowing). 그림자 테이블은 광원 데이터 buffer 안
// TranslucentShadowFloat4Count씩이다(Renderer/TranslucentShadows.h PackTranslucentShadowData — 행 0–2 clip x·y·w,
// 3 선형 정규화 깊이, 4 atlas uv 사상, 5 uv 범위, 6 광원 진행 방향, 7 (색 × fade ÷ π, fade), 8 (atlas, 광원 행, GPU Scene
// 행 수, 첫 GPU Scene 행)). atlas는 Fourier 계수 두 면을 담은 2D 배열 하나(translucentShadow_atlas, 층 = 2 × atlas 번호 +
// 면)이다.
//
// 들이는 쪽 조건: DIRECT_LIGHTING_LIGHT_DATA(광원 데이터 buffer)와 View 상수 forwardLightCounts.w(그림자 수)·
// lightGridSize.w(표 첫 float4 위치)를 쓸 수 있어야 하고 TranslucentShadowResources를 translucentShadow로 묶는다.

#ifndef ROCKS_TRANSLUCENT_SHADOW_COMMON_RSH
#define ROCKS_TRANSLUCENT_SHADOW_COMMON_RSH

// 그림자 하나의 float4 수와 행 번호다(TranslucentShadows.h와 같다).
static const uint TranslucentShadowFloat4Count = 9u;
static const uint TranslucentShadowDepthRow = 3u;
static const uint TranslucentShadowUvMapRow = 4u;
static const uint TranslucentShadowUvRangeRow = 5u;
static const uint TranslucentShadowLightRow = 6u;
static const uint TranslucentShadowColorRow = 7u;
static const uint TranslucentShadowIdentityRow = 8u;
// Fourier ringing 억제(UE RingingSuppressionFactor 1, NumTermsForRingingSuppression 8)다.
static const float TranslucentShadowRingingFactor = 1.0;
static const float TranslucentShadowRingingTerms = 8.0;
static const float TranslucentShadowTwoPi = 6.28318530717958647692;

// 그림자 표본 자리다: atlas uv·atlas 번호와 선형 정규화 깊이다.
struct TranslucentShadowLookup {
    float2 uv;
    float atlas;
    float depth;
};

// translated world 위치를 그림자 base(표 안 float4 위치)의 atlas 자리로 보낸다. local 광원 뒤(w ≤ 0)이거나 uv가 안쪽
// 사각형 밖이면 거짓이다(UE: 밖이면 그림자 없음 1). 깊이는 [0, 1]로 자른다(Rocks — UE는 그림자 frustum 부피 안에서
// Fourier 식을 그대로 늘인다, 52.12절 개정 594 차이: 시전자 뒤 수신자는 시전자 전체 밀도, 앞은 0).
bool TranslucentShadowLocate(uint base, float3 translatedWorldPosition, out TranslucentShadowLookup lookup) {
    const float4 position = float4(translatedWorldPosition, 1.0);
    const float x = dot(position, DIRECT_LIGHTING_LIGHT_DATA[base]);
    const float y = dot(position, DIRECT_LIGHTING_LIGHT_DATA[base + 1u]);
    const float w = dot(position, DIRECT_LIGHTING_LIGHT_DATA[base + 2u]);
    lookup.uv = float2(0.0, 0.0);
    lookup.atlas = 0.0;
    lookup.depth = 0.0;
    if (w <= 0.0) {
        return false;
    }

    const float4 mapping = DIRECT_LIGHTING_LIGHT_DATA[base + TranslucentShadowUvMapRow];
    const float2 uv = float2(x / w * mapping.x + mapping.y, y / w * mapping.z + mapping.w);
    const float4 range = DIRECT_LIGHTING_LIGHT_DATA[base + TranslucentShadowUvRangeRow];
    if (any(uv < range.xy) || any(uv > range.zw)) {
        return false;
    }

    lookup.uv = uv;
    lookup.atlas = DIRECT_LIGHTING_LIGHT_DATA[base + TranslucentShadowIdentityRow].x;
    lookup.depth = saturate(dot(position, DIRECT_LIGHTING_LIGHT_DATA[base + TranslucentShadowDepthRow]));
    return true;
}

// 그림자 자리의 적분 밀도다(UE CalculateTranslucencyShadowingDensity — Fourier opacity map).
float TranslucentShadowDensity(TranslucentShadowLookup lookup) {
    const float slice = lookup.atlas * 2.0;
    const float4 cosCoefficients =
        translucentShadow_atlas.SampleLevel(translucentShadow_atlasSampler, float3(lookup.uv, slice), 0.0);
    const float4 sinCoefficients =
        translucentShadow_atlas.SampleLevel(translucentShadow_atlasSampler, float3(lookup.uv, slice + 1.0), 0.0);
    const float3 terms = float3(1.0, 2.0, 3.0);
    const float3 frequencies = TranslucentShadowTwoPi * terms;
    const float3 ratios = terms / TranslucentShadowRingingTerms;
    const float3 scales = exp(-TranslucentShadowRingingFactor * ratios * ratios) / frequencies;
    float3 sines;
    float3 cosines;
    sincos(frequencies * lookup.depth, sines, cosines);
    cosines = 1.0 - cosines;
    return cosCoefficients.x * lookup.depth / 2.0 + dot(sines * cosCoefficients.yzw * scales, 1.0) +
           dot(cosines * sinCoefficients.yzw * scales, 1.0);
}

// 그림자 하나의 투과다(UE CalculateTranslucencyShadowing — 자리 밖은 1).
float TranslucentShadowTransmission(uint base, float3 translatedWorldPosition) {
    TranslucentShadowLookup lookup;
    if (!TranslucentShadowLocate(base, translatedWorldPosition, lookup)) {
        return 1.0;
    }

    return saturate(exp(-TranslucentShadowDensity(lookup)));
}

// 광원 칸 10.z·w(그 광원의 반투명 그림자 첫 float4 위치·수)의 불투명 받기 가시도다(TLV6c4 — UE
// TShadowProjectionFromTranslucencyPS·non-whole-scene 채널 BO_Min): 그림자마다 투과에 sharpen(UE ShadowSharpen —
// 광원 칸 6.w)과 fade(행 7.a — UE ShadowFadeFraction)를 건 값의 최소다.
float TranslucentShadowLightVisibility(float4 lightCell10, float sharpen, float3 translatedWorldPosition) {
    const uint first = (uint)(lightCell10.z + 0.5);
    const uint count = (uint)(lightCell10.w + 0.5);
    float visibility = 1.0;
    for (uint index = 0u; index < count; ++index) {
        const uint base = first + index * TranslucentShadowFloat4Count;
        const float fade = DIRECT_LIGHTING_LIGHT_DATA[base + TranslucentShadowColorRow].a;
        const float sharpened =
            saturate((TranslucentShadowTransmission(base, translatedWorldPosition) - 0.5) * sharpen + 0.5);
        visibility = min(visibility, lerp(1.0, sharpened, fade));
    }

    return visibility;
}

// GPU Scene 행의 self-shadow 그림자 base를 찾는다(테이블의 마지막 일치 — UE 프리미티브의 마지막 반투명 그림자). 없으면
// 거짓이다.
bool FindTranslucentSelfShadow(uint instanceIndex, out uint base) {
    const uint count = forwardLightCounts.w;
    const uint start = lightGridSize.w;
    base = 0u;
    bool found = false;
    for (uint index = 0u; index < count; ++index) {
        const uint candidate = start + index * TranslucentShadowFloat4Count;
        // 인스턴스 묶음은 GPU 행이 여럿이다: z = 행 수, w = 첫 행이다.
        const float4 identity = DIRECT_LIGHTING_LIGHT_DATA[candidate + TranslucentShadowIdentityRow];
        const uint first = (uint)(identity.w + 0.5);
        if (identity.w >= 0.0 && instanceIndex >= first && instanceIndex - first < (uint)(identity.z + 0.5)) {
            base = candidate;
            found = true;
        }
    }

    return found;
}

#endif
