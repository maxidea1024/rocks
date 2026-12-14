// screen-space ray의 HZB 추적이다(Docs/Design/Renderer 34.2절 RS10b·RS10d — UE SSRT/SSRTRayCast.ush RayCast,
// RandomInterleavedGradientNoise.ush, ComputeHitVignetteFromScreenPos). Deferred SSR PS(Deferred/ScreenSpaceReflections.rsf)
// 와 Forward+ SSR(BasePass/ForwardScreenSpaceReflections.rsh)이 같이 쓴다. include하기 전에 View 상수(translatedWorld
// ToView·translatedWorldToClip·viewToClip)를 넣고 HZB furthest 텍스처 이름을 SSR_HZB_TEXTURE로 정의한다. 표본은
// 모두 Load다(UE point 샘플러 — HZB mip은 round(level), texel은 floor(UV × 크기)를 가장자리로 자른다). CPU 짝은
// Renderer/ScreenSpaceReflections.cpp의 추적이다.
#pragma once

#ifndef SSR_HZB_TEXTURE
#error "SSR_HZB_TEXTURE must name the HZB furthest texture before including ScreenSpaceRayCast.rsh"
#endif

#include "/Engine/Private/Lighting/ScreenRayNoise.rsh"

// HZB 추적 상수다(UE RayCast — Renderer/ScreenSpaceReflections.h와 같은 값).
static const float SsrStartMip = 1.0;
static const float SsrSlopeTolerance = 4.0;
static const float SsrEndDepthScale = 0.95;
// 원평면 device Z(reversed-Z — UE FarDepthValue)다.
static const float SsrFarDepth = 0.0;

// texel 좌표다(UV × 크기의 floor를 가장자리로 자른다 — UE point clamp).
int2 SsrTexel(float2 uv, int2 size) {
    return clamp(int2(floor(uv * float2(size))), int2(0, 0), size - int2(1, 1));
}

// HZB furthest 표본이다(UE HZBTexture.SampleLevel(point, uv, level) — mip은 가장 가까운 정수).
float SsrHzb(float2 uv, float level) {
    // mip 수는 mip 0 크기에서 Renderer HzbMipCountFor와 같은 식으로 구한다(GLES는 mip 수를 묻지 못한다 —
    // textureQueryLevels 없음), mip 크기는 max(크기 >> mip, 1)이다.
    uint width = 0u;
    uint height = 0u;
    SSR_HZB_TEXTURE.GetDimensions(width, height);
    const int levels = max(int(floor(log2(float(max(width, height))))), 1);
    const int mip = clamp(int(floor(level + 0.5)), 0, levels - 1);
    const int2 size = max(int2(int(width) >> mip, int(height) >> mip), int2(1, 1));
    return SSR_HZB_TEXTURE.Load(int3(SsrTexel(uv, size), mip));
}

// UE GetStepScreenFactorToClipAtScreenEdge다.
float SsrStepFactorToScreenEdge(float2 start, float2 step) {
    const float inverseFactor = 0.5 * length(step);
    const float2 s = 1.0 - max(abs(step + start * inverseFactor) - inverseFactor, 0.0) / abs(step);
    return min(s.x, s.y) / inverseFactor;
}

// UE RayCast(InitScreenSpaceRayFromWorldSpace + CastScreenSpaceRay — SSR 갈래, 화면 끝까지 늘림)다. 맞으면 hitUvz는
// (viewport UV, device Z)다.
bool SsrRayCast(float3 origin, float3 direction, float roughness, float originDepth, uint steps, float stepOffset,
                float4 hzbUvFactor, out float3 hitUvz) {
    const float3 viewDirection = mul(float4(direction, 0.0), translatedWorldToView).xyz;
    const float endDistance =
        viewDirection.z < 0.0 ? min(-SsrEndDepthScale * originDepth / viewDirection.z, originDepth) : originDepth;
    const float3 end = origin + direction * endDistance;
    const float4 startClip = mul(float4(origin, 1.0), translatedWorldToClip);
    const float4 endClip = mul(float4(end, 1.0), translatedWorldToClip);
    const float3 startScreen = startClip.xyz / startClip.w;
    const float3 endScreen = endClip.xyz / endClip.w;
    const float4 depthClip = startClip + mul(float4(0.0, 0.0, endDistance, 0.0), viewToClip);
    const float3 depthScreen = depthClip.xyz / depthClip.w;
    float3 stepScreen = endScreen - startScreen;
    stepScreen *= SsrStepFactorToScreenEdge(startScreen.xy, stepScreen.xy);
    const bool orthographic = viewToClip[3][3] >= 1.0;
    const float tolerance = orthographic ? max(0.0, (startScreen.z - depthScreen.z) * SsrSlopeTolerance)
                                         : max(abs(stepScreen.z), (startScreen.z - depthScreen.z) * SsrSlopeTolerance);

    const float2 factor = hzbUvFactor.xy;
    const float3 startUvz = float3((startScreen.xy * float2(0.5, -0.5) + 0.5) * factor, startScreen.z);
    float3 stepUvz = float3(stepScreen.xy * float2(0.5, -0.5) * factor, stepScreen.z);
    const float stepSize = 1.0 / float(steps);
    const float compareTolerance = tolerance * stepSize;
    stepUvz *= stepSize;
    const float3 rayUvz = startUvz + stepUvz * stepOffset;
    float level = SsrStartMip;
    float lastDiff = 0.0;
    bool found = false;
    float4 diffs = float4(0.0, 0.0, 0.0, 0.0);
    bool4 hits = bool4(false, false, false, false);
    uint i = 0u;
    [loop] for (i = 0u; i < steps; i += 4u) {
        float4 depths;
        float4 samplesZ;
        [unroll] for (uint j = 0u; j < 4u; ++j) {
            const float t = float(i) + float(j + 1u);
            const float2 uv = rayUvz.xy + t * stepUvz.xy;
            samplesZ[j] = rayUvz.z + t * stepUvz.z;
#ifdef SSR_REFINE_DEPTH
            // 광택면에서는 하나의 HZB 셀을 통째로 반사하지 않도록 원본 깊이로 구간을 정한다.
            if (roughness < 0.4) {
                const int2 size = ScreenSpaceReflections.rect.zw;
                const int2 pixel = ScreenSpaceReflections.rect.xy + SsrTexel(uv * hzbUvFactor.zw, size);
                depths[j] = SSR_REFINE_DEPTH.Load(int3(pixel, 0));
            } else
#endif
            {
                depths[j] = SsrHzb(uv, j < 2u ? level : level + (8.0 / float(steps)) * roughness);
            }
        }

        level += 2.0 * (8.0 / float(steps)) * roughness;
        diffs = samplesZ - depths;
        [unroll] for (uint k = 0u; k < 4u; ++k) {
            hits[k] = abs(diffs[k] + compareTolerance) < compareTolerance && depths[k] != SsrFarDepth;
            found = found || hits[k];
        }

        [branch] if (found) {
            break;
        }

        lastDiff = diffs.w;
    }

    hitUvz = rayUvz + stepUvz * float(i);
    if (found) {
        float diff0 = diffs[2];
        float diff1 = diffs[3];
        float time0 = 3.0;
        [flatten] if (hits[2]) {
            diff0 = diffs[1];
            diff1 = diffs[2];
            time0 = 2.0;
        }
        [flatten] if (hits[1]) {
            diff0 = diffs[0];
            diff1 = diffs[1];
            time0 = 1.0;
        }
        [flatten] if (hits[0]) {
            diff0 = lastDiff;
            diff1 = diffs[0];
            time0 = 0.0;
        }

        const float intersect = float(i) + time0 + saturate(diff0 / (diff0 - diff1));
        hitUvz = rayUvz + stepUvz * intersect;
#ifdef SSR_REFINE_DEPTH
        // HZB의 가장 먼 깊이 대신 실제 표면에서 교차점을 찾는다. 시작점의 자기 교차는 피한다.
        float front = max(0.015625, float(i) + time0);
        float back = float(i) + time0 + 1.0;
        [unroll] for (uint refine = 0u; refine < 5u; ++refine) {
            const float t = 0.5 * (front + back);
            const float3 probe = rayUvz + stepUvz * t;
            const int2 size = ScreenSpaceReflections.rect.zw;
            const int2 pixel = ScreenSpaceReflections.rect.xy + SsrTexel(probe.xy * hzbUvFactor.zw, size);
            const float z = SSR_REFINE_DEPTH.Load(int3(pixel, 0));
            if (probe.z < z) {
                back = t;
            } else {
                front = t;
            }
        }
        hitUvz = rayUvz + stepUvz * back;
        const int2 coord = ScreenSpaceReflections.rect.xy +
                           SsrTexel(hitUvz.xy * hzbUvFactor.zw, ScreenSpaceReflections.rect.zw);
        const float gap = SSR_REFINE_DEPTH.Load(int3(coord, 0)) - hitUvz.z;
        found = gap >= 0.0 && gap < compareTolerance * 0.5;
#endif
    }

    hitUvz.xy *= hzbUvFactor.zw;
    return found;
}

// 화면 가장자리 20 %를 끄는 비율이다(UE ComputeHitVignetteFromScreenPos — SafeSaturate).
float SsrVignette(float2 screen) {
    const float2 vignette = saturate(abs(screen) * 5.0 - 4.0);
    const float value = 1.0 - dot(vignette, vignette);
    return value == value ? saturate(value) : 0.0;
}
