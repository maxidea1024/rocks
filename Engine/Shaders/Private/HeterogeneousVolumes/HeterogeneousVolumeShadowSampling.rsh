// 이종 볼륨 Beer 그림자 맵 공용 함수다(Docs/Design/Renderer 47.5e절 HV6a — UE
// HeterogeneousVolumesBeerShadowMapUtils.ush·HeterogeneousVolumesAdaptiveVolumetricShadowMapSampling.ush
// BeerShadowMap_SampleTransmittance). 텍셀은 (T₀, T₁, τ₀, τ₁)이다: T는 광선 시작에서 잰 world 거리(cm), τ는 회색 투과율,
// T₁ ≤ T₀이면 무효다. CPU 참조는 Renderer/HeterogeneousVolumeShadow.h HeterogeneousVolumeBeer*·
// SampleHeterogeneousVolumeShadowReference다.
//
// 표본 함수(SampleHeterogeneousVolumeShadow)를 쓰려면 include 전에 정의한다:
//   #define HETEROGENEOUS_VOLUME_SHADOW_DATA forwardLight_lightData       // 기록이 붙은 광원 데이터(float4 Buffer)
//   #define HETEROGENEOUS_VOLUME_SHADOW_MAPS heterogeneousVolumeShadowMaps // Texture2DArray<float4>
//   #define HETEROGENEOUS_VOLUME_SHADOW_SAMPLER heterogeneousVolumeShadowMapsSampler // bilinear clamp
//
// 사용 예(광원 칸 10.y가 기록 위치 — 음수면 HV 그림자 없음):
//   const float record = LIGHT_DATA[lightBase + 10u].y;
//   if (record >= 0.0) {
//       contribution *= SampleHeterogeneousVolumeShadow(uint(record), P);
//   }
#pragma once

// 기록 배치(C++ HeterogeneousVolumeShadowHeaderFloat4Count·FaceFloat4Count와 같다)다.
#define HETEROGENEOUS_VOLUME_SHADOW_HEADER_FLOAT4S 1u
#define HETEROGENEOUS_VOLUME_SHADOW_FACE_FLOAT4S 11u

// 텍셀이 유효한가다(UE IsValid — T₁ > T₀).
bool HeterogeneousVolumeBeerValid(float4 texel) {
    return texel.y > texel.x;
}

// 저장 값과 새 값을 합친다(UE CombineBeerShadowMapData EXPAND — 한쪽이 무효면 다른 쪽, 둘 다 유효면 (min T₀,
// max T₁, max τ₀, min τ₁). UE ExpandBeerShadowMapData의 τ₀ 오타(같은 값 둘의 max)는 두 값의 max로 고쳤다 — 47.5e절).
float4 HeterogeneousVolumeBeerCombine(float4 stored, float4 incoming) {
    if (!HeterogeneousVolumeBeerValid(stored)) {
        return incoming;
    }

    if (!HeterogeneousVolumeBeerValid(incoming)) {
        return stored;
    }

    return float4(min(stored.x, incoming.x), max(stored.y, incoming.y), max(stored.z, incoming.z),
                  min(stored.w, incoming.w));
}

// 거리 shadowZ의 투과율이다(UE Interpolate EXPONENTIAL_FIT — NaN·무한이 되는 경우는 47.5e절 결정대로 정한다).
float HeterogeneousVolumeBeerInterpolate(float4 texel, float shadowZ) {
    if (!(shadowZ > texel.x)) {
        return 1.0;
    }

    if (texel.z <= 0.0) {
        return 0.0;
    }

    const float deltaX = max(texel.y - texel.x, 0.0);
    const float x = clamp(shadowZ - texel.x, 0.0, deltaX);
    if (deltaX <= 0.0) {
        return saturate(texel.z);
    }

    if (texel.w <= 0.0) {
        return x > 0.0 ? 0.0 : saturate(texel.z);
    }

    const float sigma = -log(texel.w / texel.z) / deltaX;
    return saturate(texel.z * exp(-x * sigma));
}

// 기록 면 칸의 시작 float4 위치다(면마다 W 행 넷, W⁻¹ 행 넷, (원점, 0), 평면, 분할).
uint HeterogeneousVolumeShadowFaceBase(uint record, uint face) {
    return record + HETEROGENEOUS_VOLUME_SHADOW_HEADER_FLOAT4S + face * HETEROGENEOUS_VOLUME_SHADOW_FACE_FLOAT4S;
}

#if defined(HETEROGENEOUS_VOLUME_SHADOW_DATA) && defined(HETEROGENEOUS_VOLUME_SHADOW_MAPS) &&                            \
    defined(HETEROGENEOUS_VOLUME_SHADOW_SAMPLER)

// 면 하나의 투과율이다(UE BeerShadowMap_SampleTransmittance의 면 몫 — 경계 밖·w ≤ 0이면 1). 배열 텍셀 좌표 c의 정수 4곳을
// 텍셀 모서리 bilinear로 읽고 각각 보간한 뒤 frac(c)로 섞는다. 읽는 x는 n·r − 0.5 이하다(배열 폭이 더 넓을 수 있다).
float HeterogeneousVolumeShadowFace(uint record, float4 header, uint face, float3 P) {
    const uint base = HeterogeneousVolumeShadowFaceBase(record, face);
    const float4x4 toShadow = float4x4(HETEROGENEOUS_VOLUME_SHADOW_DATA[base], HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 1u],
                                       HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 2u],
                                       HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 3u]);
    const float4 q = mul(float4(P, 1.0), toShadow);
    if (!(q.w > 0.0)) {
        return 1.0;
    }

    const float n = header.y;
    const float faceIndex = float(face);
    float3 s = q.xyz / q.w;
    s.x = (faceIndex + s.x) / n;
    if (!(all(s > float3(faceIndex / n, 0.0, -1.0)) && all(s < float3((faceIndex + 1.0) / n, 1.0, 1.0)))) {
        return 1.0;
    }

    const float3 origin = HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 8u].xyz;
    const float4 plane = HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 9u];
    const float shadowZ = header.z != 0.0 ? dot(plane.xyz, P) + plane.w : length(P - origin);

    uint width;
    uint height;
    uint layers;
    HETEROGENEOUS_VOLUME_SHADOW_MAPS.GetDimensions(width, height, layers);
    const float resolution = header.x;
    const float2 extent = float2(n * resolution, resolution);
    const float2 c = s.xy * extent;
    const float2 cell = floor(c);
    const float2 invSize = 1.0 / float2(width, height);
    float values[4];
    [unroll] for (uint corner = 0u; corner < 4u; ++corner) {
        float2 at = clamp(cell + float2(corner & 1u, corner >> 1u), float2(0.0, 0.0), extent);
        at.x = min(at.x, extent.x - 0.5);
        const float4 texel = HETEROGENEOUS_VOLUME_SHADOW_MAPS.SampleLevel(HETEROGENEOUS_VOLUME_SHADOW_SAMPLER,
                                                                          float3(at * invSize, header.w), 0.0);
        values[corner] = HeterogeneousVolumeBeerInterpolate(texel, shadowZ);
    }

    const float2 w = c - cell;
    return lerp(lerp(values[0], values[1], w.x), lerp(values[2], values[3], w.x), w.y);
}

// 점 P(translated world)의 HV 그림자 투과율이다(UE BeerShadowMap_SampleTransmittance). directional은 카메라 거리로
// 단을 고르고(UE 루프 그대로 — 마지막 단부터 D ≤ far인 단, fade 구간에서 이웃 단과 섞는다), point·rect는 원점 기준 최대
// 축 면, spot은 면 0이다.
float SampleHeterogeneousVolumeShadow(uint record, float3 P) {
    const float4 header = HETEROGENEOUS_VOLUME_SHADOW_DATA[record];
    const uint count = uint(header.y);
    if (count == 0u) {
        return 1.0;
    }

    const uint last = count - 1u;
    uint faceA = last;
    uint faceB = last;
    float alpha = 1.0;
    if (header.z != 0.0) {
        const float depth = length(P);
        [loop] for (; faceA > 0u; --faceA) {
            if (depth <= HETEROGENEOUS_VOLUME_SHADOW_DATA[HeterogeneousVolumeShadowFaceBase(record, faceA) + 10u].y) {
                break;
            }
        }

        faceB = faceA > 0u ? faceA - 1u : 0u;
        const float4 split = HETEROGENEOUS_VOLUME_SHADOW_DATA[HeterogeneousVolumeShadowFaceBase(record, faceA) + 10u];
        if (depth - split.x < split.z) {
            alpha = saturate((depth - split.x) / split.z);
            faceB = min(faceA + 1u, last);
        }

        if (split.y - depth < split.w) {
            alpha = saturate((split.y - depth) / split.w);
            faceB = faceA > 0u ? faceA - 1u : 0u;
        }
    } else if (count > 1u) {
        const float3 d = P - HETEROGENEOUS_VOLUME_SHADOW_DATA[HeterogeneousVolumeShadowFaceBase(record, 0u) + 8u].xyz;
        const float3 a = abs(d);
        uint axis = a.y > a.x ? 1u : 0u;
        axis = a.z > a[axis] ? 2u : axis;
        faceA = axis * 2u + (d[axis] > 0.0 ? 1u : 0u);
        faceB = faceA;
    }

    const float shadowB = HeterogeneousVolumeShadowFace(record, header, faceB, P);
    const float shadowA = faceA == faceB ? shadowB : HeterogeneousVolumeShadowFace(record, header, faceA, P);
    return lerp(shadowB, shadowA, alpha);
}

#endif
