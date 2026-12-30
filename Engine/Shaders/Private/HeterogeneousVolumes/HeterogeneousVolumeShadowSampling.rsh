// 이종 볼륨 그림자 맵 공용 함수다(Docs/Design/Renderer 47.5e절 HV6a·HV6b — UE
// HeterogeneousVolumesBeerShadowMapUtils.ush·HeterogeneousVolumesAdaptiveVolumetricShadowMapSampling.ush
// BeerShadowMap_SampleTransmittance·AVSM_SampleTransmittance). Beer 텍셀은 (T₀, T₁, τ₀, τ₁)이다: T는 광선 시작에서 잰
// world 거리(cm), τ는 회색 투과율, T₁ ≤ T₀이면 무효다. AVSM은 view 버퍼 하나에 indirection(면 칸·픽셀마다 uint 넷)과
// 표본(픽셀마다 S = Align4(⌈M/4⌉) + Align4(M) 자리 — 위 단계·아래 단계)을 차례로 두고, 반투명 합성 카메라 맵(47.5e절
// HV6c1)은 그 뒤 구역에 indirection(w·h·4)과 표본(w·h·8)을 둔다. CPU 참조는
// Renderer/HeterogeneousVolumeShadow.h HeterogeneousVolumeBeer*·SampleHeterogeneousVolumeShadowReference와
// Renderer/HeterogeneousVolumeAvsm.h다.
//
// 표본 함수(SampleHeterogeneousVolumeShadow)를 쓰려면 include 전에 넷 모두를, 카메라 맵 표본
// (SampleHeterogeneousVolumeCameraMap)만 쓰려면 DATA·AVSM 둘을 정의한다:
//   #define HETEROGENEOUS_VOLUME_SHADOW_DATA forwardLight_lightData       // 기록이 붙은 광원 데이터(float4 Buffer)
//   #define HETEROGENEOUS_VOLUME_SHADOW_MAPS heterogeneousVolumeShadowMaps // Texture2DArray<float4>(Beer)
//   #define HETEROGENEOUS_VOLUME_SHADOW_SAMPLER heterogeneousVolumeShadowMapsSampler // bilinear clamp
//   #define HETEROGENEOUS_VOLUME_SHADOW_AVSM heterogeneousVolumeShadowAvsm // Buffer<uint>(AVSM indirection·표본)
//
// 사용 예(광원 칸 10.y가 기록 위치 — 음수면 HV 그림자 없음):
//   const float record = LIGHT_DATA[lightBase + 10u].y;
//   if (record >= 0.0) {
//       contribution *= SampleHeterogeneousVolumeShadow(uint(record), P);
//   }
#pragma once

// 기록 배치(C++ HeterogeneousVolumeShadowHeaderFloat4Count·FaceFloat4Count와 같다)다. 머리 둘은 (r, 면 수, 플래그, 층)과
// (M, 면 칸 시작 s, view AVSM 면 칸 수 Σn, 0)이다. 카메라 기록은 (w, 1, 플래그, h)와 (2, 광원 r, Σn, 광원 M)이다.
#define HETEROGENEOUS_VOLUME_SHADOW_HEADER_FLOAT4S 2u
#define HETEROGENEOUS_VOLUME_SHADOW_FACE_FLOAT4S 11u
// 머리 플래그다(C++ HeterogeneousVolumeShadowFlagDirectional·FlagAvsm).
#define HETEROGENEOUS_VOLUME_SHADOW_FLAG_DIRECTIONAL 1u
#define HETEROGENEOUS_VOLUME_SHADOW_FLAG_AVSM 2u
#define HETEROGENEOUS_VOLUME_SHADOW_FLAG_CAMERA 4u
// AVSM 표본 X 고정 소수 배율이다(UE MaxHalfFloat).
#define HETEROGENEOUS_VOLUME_AVSM_FIXED_SCALE 65504.0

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

// 두 점 (X₀, τ₀)·(X₁, τ₁) 사이 거리 shadowZ의 투과율이다(UE Interpolate EXPONENTIAL_FIT — NaN·무한이 되는 경우는
// 47.5e절 결정대로: τ₀ ≤ 0이면 0, ΔX = 0이면 τ₀, τ₁ ≤ 0이면 X₀를 지나서 0). X₀ 앞은 τ₀다.
float HeterogeneousVolumeExponentialFit(float x0, float x1, float tau0, float tau1, float shadowZ) {
    if (tau0 <= 0.0) {
        return 0.0;
    }

    const float deltaX = max(x1 - x0, 0.0);
    const float x = clamp(shadowZ - x0, 0.0, deltaX);
    if (deltaX <= 0.0) {
        return saturate(tau0);
    }

    if (tau1 <= 0.0) {
        return x > 0.0 ? 0.0 : saturate(tau0);
    }

    const float sigma = -log(tau1 / tau0) / deltaX;
    return saturate(tau0 * exp(-x * sigma));
}

// Beer 텍셀의 거리 shadowZ 투과율이다(T₀ 앞은 1).
float HeterogeneousVolumeBeerInterpolate(float4 texel, float shadowZ) {
    if (!(shadowZ > texel.x)) {
        return 1.0;
    }

    return HeterogeneousVolumeExponentialFit(texel.x, texel.y, texel.z, texel.w, shadowZ);
}

// 기록 면 칸의 시작 float4 위치다(면마다 W 행 넷, W⁻¹ 행 넷, (원점, 0), 평면, 분할).
uint HeterogeneousVolumeShadowFaceBase(uint record, uint face) {
    return record + HETEROGENEOUS_VOLUME_SHADOW_HEADER_FLOAT4S + face * HETEROGENEOUS_VOLUME_SHADOW_FACE_FLOAT4S;
}

bool HeterogeneousVolumeShadowDirectional(float4 header) {
    return (uint(header.z) & HETEROGENEOUS_VOLUME_SHADOW_FLAG_DIRECTIONAL) != 0u;
}

bool HeterogeneousVolumeShadowAvsm(float4 header) {
    return (uint(header.z) & HETEROGENEOUS_VOLUME_SHADOW_FLAG_AVSM) != 0u;
}

bool HeterogeneousVolumeShadowCamera(float4 header) {
    return (uint(header.z) & HETEROGENEOUS_VOLUME_SHADOW_FLAG_CAMERA) != 0u;
}

uint HeterogeneousVolumeAvsmAlign4(uint value) {
    return (value + 3u) & ~3u;
}

// 픽셀 하나의 표본 자리 수 S다(C++ HeterogeneousVolumeAvsmSampleStride).
uint HeterogeneousVolumeAvsmSampleStride(uint maxSampleCount) {
    return HeterogeneousVolumeAvsmAlign4((maxSampleCount + 3u) / 4u) + HeterogeneousVolumeAvsmAlign4(maxSampleCount);
}

// indirection 한 칸(PixelOffset — 맵 표본 시작 기준, 노드 수 c, 시작·끝 X)이다(UE FAVSMIndirectionData).
struct HeterogeneousVolumeAvsmIndirection {
    uint pixelOffset;
    int sampleCount;
    float beginX;
    float endX;
};

HeterogeneousVolumeAvsmIndirection HeterogeneousVolumeAvsmUnpackIndirection(uint4 packed) {
    HeterogeneousVolumeAvsmIndirection indirection;
    indirection.pixelOffset = (packed.x >> 6u) & 0x3FFFFFFu;
    indirection.sampleCount = int(packed.x & 0x3Fu);
    indirection.beginX = asfloat(packed.y);
    indirection.endX = asfloat(packed.z);
    return indirection;
}

// 표본 형식(X 16 bit 고정 소수 — [시작, 끝] 정규화, τ half)이다(UE AVSM_PackSampleData — 구간 0이면 정규화 0).
uint HeterogeneousVolumeAvsmPackSample(float x, float tau, float beginX, float endX) {
    const float extent = endX - beginX;
    const float normalized = extent != 0.0 ? (x - beginX) / extent : 0.0;
    return uint(saturate(normalized) * HETEROGENEOUS_VOLUME_AVSM_FIXED_SCALE) | (f32tof16(tau) << 16u);
}

float2 HeterogeneousVolumeAvsmUnpackSample(uint packed, HeterogeneousVolumeAvsmIndirection indirection) {
    const float normalized = float(packed & 0xFFFFu) / HETEROGENEOUS_VOLUME_AVSM_FIXED_SCALE;
    return float2(saturate(normalized) * (indirection.endX - indirection.beginX) + indirection.beginX,
                  f16tof32(packed >> 16u));
}

#if defined(HETEROGENEOUS_VOLUME_SHADOW_DATA) && defined(HETEROGENEOUS_VOLUME_SHADOW_AVSM)

// AVSM 버퍼의 표본 하나((X, τ))다.
float2 HeterogeneousVolumeAvsmLoadSample(uint at, HeterogeneousVolumeAvsmIndirection indirection) {
    return HeterogeneousVolumeAvsmUnpackSample(HETEROGENEOUS_VOLUME_SHADOW_AVSM[at], indirection);
}

float HeterogeneousVolumeAvsmFit(float2 a, float2 b, float shadowZ) {
    return HeterogeneousVolumeExponentialFit(a.x, b.x, a.y, b.y, shadowZ);
}

// 이진 탐색 표본이다(UE AVSM_Sample_BinarySearch — 47.5e절). indirectionAt은 indirection 칸 시작 원소, mapBase는 맵 표본
// 시작 원소(PixelOffset의 기준)다.
float HeterogeneousVolumeAvsmSampleBinary(uint indirectionAt, uint mapBase, float shadowZ) {
    const HeterogeneousVolumeAvsmIndirection indirection = HeterogeneousVolumeAvsmUnpackIndirection(
        uint4(HETEROGENEOUS_VOLUME_SHADOW_AVSM[indirectionAt], HETEROGENEOUS_VOLUME_SHADOW_AVSM[indirectionAt + 1u],
              HETEROGENEOUS_VOLUME_SHADOW_AVSM[indirectionAt + 2u], 0u));
    if (shadowZ < indirection.beginX) {
        return 1.0;
    }

    float2 shadow0 = float2(0.0, 1.0);
    float2 shadow1 = float2(0.0, 1.0);
    const int count = indirection.sampleCount;
    const uint top = HeterogeneousVolumeAvsmAlign4(uint(count)) >> 2u;
    if (top > 0u) {
        const uint pixel = mapBase + indirection.pixelOffset;
        const uint bottom = pixel + HeterogeneousVolumeAvsmAlign4(top);
        if (shadowZ >= indirection.endX) {
            return HeterogeneousVolumeAvsmLoadSample(bottom + uint(count - 1), indirection).y;
        }

        shadow0 = HeterogeneousVolumeAvsmLoadSample(pixel, indirection);
        int low = -1;
        int high = count - 1;
        [loop] while (high - low > 1) {
            const int middle = int(uint(low + high + 1) >> 1u);
            const float2 sample = HeterogeneousVolumeAvsmLoadSample(bottom + uint(middle), indirection);
            if (shadowZ < sample.x) {
                high = middle;
                shadow1 = sample;
            } else {
                low = middle;
                shadow0 = sample;
            }
        }
    }

    return HeterogeneousVolumeAvsmFit(shadow0, shadow1, shadowZ);
}

// 2단 벡터 표본이다(UE AVSM_Sample_TwoLevel_Vectorized — 위 단계 4개에서 칸을 고르고 아래 단계 4개에서 이웃을 찾는다).
float HeterogeneousVolumeAvsmSampleVectorized(uint indirectionAt, uint mapBase, float shadowZ) {
    const HeterogeneousVolumeAvsmIndirection indirection = HeterogeneousVolumeAvsmUnpackIndirection(
        uint4(HETEROGENEOUS_VOLUME_SHADOW_AVSM[indirectionAt], HETEROGENEOUS_VOLUME_SHADOW_AVSM[indirectionAt + 1u],
              HETEROGENEOUS_VOLUME_SHADOW_AVSM[indirectionAt + 2u], 0u));
    if (shadowZ < indirection.beginX) {
        return 1.0;
    }

    float2 shadow0 = float2(0.0, 1.0);
    float2 shadow1 = float2(0.0, 1.0);
    const int count = indirection.sampleCount;
    const int top = int(HeterogeneousVolumeAvsmAlign4(uint(count)) >> 2u);
    if (top > 0) {
        const uint pixel = mapBase + indirection.pixelOffset;
        const uint bottom = pixel + HeterogeneousVolumeAvsmAlign4(uint(top));
        if (shadowZ >= indirection.endX) {
            return HeterogeneousVolumeAvsmLoadSample(bottom + uint(count - 1), indirection).y;
        }

        float2 four[4];
        int local = 0;
        [unroll] for (uint lane = 0u; lane < 4u; ++lane) {
            four[lane] = HeterogeneousVolumeAvsmLoadSample(pixel + lane, indirection);
            local += shadowZ > four[lane].x ? 1 : 0;
        }

        shadow0 = four[max(local - 1, 0)];
        shadow1 = four[min(local, 3)];
        const int topIndex = min(local, top);
        const uint base = bottom + uint(max((topIndex - 1) * 4, 0));
        int index = 0;
        [unroll] for (uint bottomLane = 0u; bottomLane < 4u; ++bottomLane) {
            four[bottomLane] = HeterogeneousVolumeAvsmLoadSample(base + bottomLane, indirection);
            index += shadowZ > four[bottomLane].x ? 1 : 0;
        }

        if (index > 0) {
            shadow0 = four[index - 1];
        }

        shadow1 = four[min(index, 3)];
    }

    return HeterogeneousVolumeAvsmFit(shadow0, shadow1, shadowZ);
}

// 면 그림자 거리다: directional은 평면 거리 L·P + 평면.w, 아니면 |P − O_f|다.
float HeterogeneousVolumeShadowDepth(float4 header, uint base, float3 P) {
    float depth;
    if (HeterogeneousVolumeShadowDirectional(header)) {
        const float4 plane = HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 9u];
        depth = dot(plane.xyz, P) + plane.w;
    } else {
        depth = length(P - HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 8u].xyz);
    }

    return depth;
}

// AVSM 면 하나의 투과율이다(UE AVSM_SampleTransmittance의 면 몫 — w ≤ 0이거나 (all(s > 0) ∨ all(s.xy < 1))가
// 아니면 1, UE 식 그대로 논리합). c = clamp(s.xy·(w, h) − 0.5, 0, (w, h) − 1)의 정수 4곳을 표본해 frac(c)로 섞는다.
// vectorized면 2단 벡터, 아니면 이진 탐색이다. 광원 맵은 w = h = r, indirection (s + f)·r²·4, 표본 시작 4·r²·Σn + s·r²·S이고,
// 카메라 맵은 구역 시작 R = 광원 r²·Σn·(4 + S(광원 M))에서 indirection R, 표본 시작 R + 4·w·h다.
float HeterogeneousVolumeAvsmFace(uint record, float4 header, float4 header2, uint face, float3 P, bool vectorized) {
    const uint base = HeterogeneousVolumeShadowFaceBase(record, face);
    const float4x4 toShadow = float4x4(HETEROGENEOUS_VOLUME_SHADOW_DATA[base], HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 1u],
                                       HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 2u],
                                       HETEROGENEOUS_VOLUME_SHADOW_DATA[base + 3u]);
    const float4 q = mul(float4(P, 1.0), toShadow);
    if (!(q.w > 0.0)) {
        return 1.0;
    }

    const float3 s = q.xyz / q.w;
    if (!(all(s > float3(0.0, 0.0, 0.0)) || all(s.xy < float2(1.0, 1.0)))) {
        return 1.0;
    }

    const float shadowZ = HeterogeneousVolumeShadowDepth(header, base, P);
    const uint width = uint(header.x);
    const uint height = HeterogeneousVolumeShadowCamera(header) ? uint(header.w) : width;
    const uint pixels = width * height;
    const uint stride = HeterogeneousVolumeAvsmSampleStride(uint(header2.x));
    uint indirectionBase;
    uint mapBase;
    if (HeterogeneousVolumeShadowCamera(header)) {
        const uint lightPixels = uint(header2.y) * uint(header2.y);
        indirectionBase = lightPixels * uint(header2.z) * (4u + HeterogeneousVolumeAvsmSampleStride(uint(header2.w)));
        mapBase = indirectionBase + 4u * pixels;
    } else {
        // 표본 구역은 indirection(4·r²·Σn) 뒤이고 맵 표본 시작은 s·r²·S다.
        const uint mapSlot = uint(header2.y);
        indirectionBase = (mapSlot + face) * pixels * 4u;
        mapBase = 4u * pixels * uint(header2.z) + mapSlot * pixels * stride;
    }

    const float2 last = float2(float(width), float(height)) - 1.0;
    const float2 c = clamp(s.xy * float2(float(width), float(height)) - 0.5, float2(0.0, 0.0), last);
    const int2 cell = int2(c);
    float values[4];
    [unroll] for (uint corner = 0u; corner < 4u; ++corner) {
        const int2 at = clamp(cell + int2(corner & 1u, corner >> 1u), int2(0, 0), int2(last));
        const uint indirectionAt = indirectionBase + (uint(at.y) * width + uint(at.x)) * 4u;
        values[corner] = vectorized ? HeterogeneousVolumeAvsmSampleVectorized(indirectionAt, mapBase, shadowZ)
                                    : HeterogeneousVolumeAvsmSampleBinary(indirectionAt, mapBase, shadowZ);
    }

    const float2 w = c - floor(c);
    return lerp(lerp(values[0], values[1], w.x), lerp(values[2], values[3], w.x), w.y);
}

// 반투명 합성 카메라 맵의 점 P(translated world)의 투과율이다(47.5e절 HV6c1 — UE AVSM_SampleTransmittance(카메라 맵, P,
// 카메라): 면 하나, ShadowZ = |P − 카메라|, 이진 탐색). record는 카메라 기록 위치다.
float SampleHeterogeneousVolumeCameraMap(uint record, float3 P) {
    return HeterogeneousVolumeAvsmFace(record, HETEROGENEOUS_VOLUME_SHADOW_DATA[record],
                                       HETEROGENEOUS_VOLUME_SHADOW_DATA[record + 1u], 0u, P, false);
}

#if defined(HETEROGENEOUS_VOLUME_SHADOW_MAPS) && defined(HETEROGENEOUS_VOLUME_SHADOW_SAMPLER)

// Beer 면 하나의 투과율이다(UE BeerShadowMap_SampleTransmittance의 면 몫 — 경계 밖·w ≤ 0이면 1). 배열 텍셀 좌표 c의 정수
// 4곳을 텍셀 모서리 bilinear로 읽고 각각 보간한 뒤 frac(c)로 섞는다. 읽는 x는 n·r − 0.5 이하다(배열 폭이 더 넓을 수 있다).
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

    const float shadowZ = HeterogeneousVolumeShadowDepth(header, base, P);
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

// 기록 종류(머리 플래그 bit 1)에 맞춰 면 하나를 표본한다.
float HeterogeneousVolumeShadowFaceAny(uint record, float4 header, float4 header2, uint face, float3 P,
                                       bool vectorized) {
    return HeterogeneousVolumeShadowAvsm(header) ? HeterogeneousVolumeAvsmFace(record, header, header2, face, P, vectorized)
                                                 : HeterogeneousVolumeShadowFace(record, header, face, P);
}

// 점 P(translated world)의 HV 그림자 투과율이다(UE BeerShadowMap_SampleTransmittance·AVSM_SampleTransmittance).
// directional은 카메라 거리로 단을 고르고(UE 루프 그대로 — 마지막 단부터 D ≤ far인 단, fade 구간에서 이웃 단과 섞는다),
// point·rect는 원점 기준 최대 축 면, spot은 면 0이다. AVSM 기록이면 vectorized가 2단 벡터 표본을 고른다(자기 그림자
// Performance — 소비처는 이진 탐색).
float SampleHeterogeneousVolumeShadowMode(uint record, float3 P, bool vectorized) {
    const float4 header = HETEROGENEOUS_VOLUME_SHADOW_DATA[record];
    const float4 header2 = HETEROGENEOUS_VOLUME_SHADOW_DATA[record + 1u];
    const uint count = uint(header.y);
    if (count == 0u) {
        return 1.0;
    }

    const uint last = count - 1u;
    uint faceA = last;
    uint faceB = last;
    float alpha = 1.0;
    if (HeterogeneousVolumeShadowDirectional(header)) {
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

    const float shadowB = HeterogeneousVolumeShadowFaceAny(record, header, header2, faceB, P, vectorized);
    const float shadowA =
        faceA == faceB ? shadowB : HeterogeneousVolumeShadowFaceAny(record, header, header2, faceA, P, vectorized);
    return lerp(shadowB, shadowA, alpha);
}

float SampleHeterogeneousVolumeShadow(uint record, float3 P) {
    return SampleHeterogeneousVolumeShadowMode(record, P, false);
}

#endif
#endif
