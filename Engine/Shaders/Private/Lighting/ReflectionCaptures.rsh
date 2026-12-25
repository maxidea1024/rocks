// 반사 capture 합성이다(Docs/Design/Renderer 30.3절 RS7b3 — UE 5.8 ReflectionEnvironmentComposite.ush
// CompositeReflectionCapturesAndSkylightTWS, ReflectionEnvironmentShared.ush
// GetLookupVectorForSphereCapture·GetLookupVectorForBoxCapture, Common.ush ComputeDistanceFromBoxToPoint). CPU 참조는
// Renderer/ReflectionCapture.h다. DirectLighting.rsh 뒤에 include한다(광원 데이터·grid·셀 번호를 같이 쓴다). 자원
// 이름은 include 앞 매크로다:
//   REFLECTION_CAPTURES_CUBE_ARRAY·REFLECTION_CAPTURES_CUBE_ARRAY_SAMPLER(capture cube array — trilinear clamp),
//   SKY_LIGHTING_IRRADIANCE(Lighting/SkyLightingSh.rsh — sky light의 평균 밝기).
// capture 데이터는 광원 데이터 버퍼의 reflectionCaptureParameters.z부터 capture마다 float4 7개, 셀 목록은 grid의 두째
// 머리 벌(가상 셀 셀 수 + 셀)이다. capture 데이터 뒤의 행 하나는 구운 조명과 섞는 계수, 그 뒤는 cube array slot마다의
// 평균 밝기(한 행에 넷)다(30.6.8절 RS7e3 — GPU가 채우고, 구운 조명이 있는 view만 읽는다).
#ifndef ROCKS_REFLECTION_CAPTURES_RSH
#define ROCKS_REFLECTION_CAPTURES_RSH

#include "/Engine/Generated/RendererShaders/SkyLightConstants.rsh"
#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Deferred/GBufferViewOcclusion.rsh"
#include "/Engine/Private/Lighting/SkyLightingCube.rsh"
#include "/Engine/Private/Lighting/SkyLightingSh.rsh"

#if !defined(REFLECTION_CAPTURES_CUBE_ARRAY) || !defined(REFLECTION_CAPTURES_CUBE_ARRAY_SAMPLER)
#error "ReflectionCaptures.rsh needs REFLECTION_CAPTURES_CUBE_ARRAY and REFLECTION_CAPTURES_CUBE_ARRAY_SAMPLER"
#endif

// capture 데이터 float4 수와 합성을 끝내는 남은 알파(UE 0.001)다.
static const uint ReflectionCaptureDataFloat4s = 7u;
static const float ReflectionCaptureMinAlpha = 0.001;
// sphere fade(x = saturate(2.5 d − 1.5))와 box fade(smoothstep(0, 0.7 t, 거리), 상자를 ½t 줄임)의 계수다.
static const float ReflectionCaptureSphereFadeScale = 2.5;
static const float ReflectionCaptureSphereFadeBias = 1.5;
static const float ReflectionCaptureBoxFadeScale = 0.7;
static const float ReflectionCaptureBoxShrinkScale = 0.5;
// mip ↔ roughness 휴리스틱(UE REFLECTION_CAPTURE_ROUGHEST_MIP 1·ROUGHNESS_MIP_SCALE 1.2 — SkyLighting.rsh와 같다)이다.
static const float ReflectionCaptureRoughestMip = 1.0;
static const float ReflectionCaptureRoughnessMipScale = 1.2;
static const float ReflectionCaptureMinRoughness = 0.001;

// 평균 밝기로 나눌 때의 하한이다(UE 0.0001).
static const float ReflectionCaptureMinBrightness = 0.0001;
// 평균 밝기 한 행의 칸 수와 sky light 평균이 있는 조도 텍스처의 자리(Sky/SkyLightCapture.rsf)다.
static const uint ReflectionCaptureBrightnessPerRow = 4u;
static const uint SkyLightingAverageTexel = 7u;

// 구운 조명과 섞는 계수(x 기울기, y 절편, z 상한)와 slot 평균의 행이다.
uint ReflectionCaptureMixingRow() {
    return reflectionCaptureParameters.z + reflectionCaptureParameters.y * ReflectionCaptureDataFloat4s;
}

// slot의 평균 밝기다. 빈 slot은 음수다.
float ReflectionCaptureSlotBrightness(float slot) {
    const uint index = (uint)slot;
    const float4 row = DIRECT_LIGHTING_LIGHT_DATA[ReflectionCaptureMixingRow() + 1u + index / ReflectionCaptureBrightnessPerRow];
    return row[index % ReflectionCaptureBrightnessPerRow];
}

// 옛 slot과 새 slot의 평균을 cube와 같은 비율로 섞는다. 한쪽이 비었으면 다른 쪽 값이고, 둘 다 비었으면 음수다.
float ReflectionCaptureBlendedBrightness(float slot, float blend) {
    float brightness = ReflectionCaptureSlotBrightness(slot);
    if (blend > 0.0) {
        const float old = ReflectionCaptureSlotBrightness(floor(blend) - 1.0);
        if (brightness < 0.0) {
            brightness = old;
        } else if (old >= 0.0) {
            brightness = lerp(old, brightness, frac(blend));
        }
    }

    return brightness;
}

// 반사에 곱할 배율이다(UE ComputeMixingWeight). 거친 표면일수록 capture의 밝기를 그 자리의 간접 조도에 맞춘다. CPU 짝은
// Renderer/ReflectionMixing.h다.
float ReflectionCaptureMixingWeight(float indirectIrradiance, float averageBrightness, float roughness) {
    const float4 mixing = DIRECT_LIGHTING_LIGHT_DATA[ReflectionCaptureMixingRow()];
    const float amount = smoothstep(0.0, 1.0, saturate(roughness * mixing.x + mixing.y));
    const float weight = min(indirectIrradiance / max(averageBrightness, ReflectionCaptureMinBrightness), mixing.z);
    return lerp(1.0, weight, amount);
}

// UE ComputeDistanceFromBoxToPoint다(맨해튼 거리 — UE 그대로).
float ReflectionCaptureBoxDistance(float3 mins, float3 maxs, float3 position) {
    // 성분마다 범위 밖 거리(안이면 0 — UE select(InPoint < Mins, abs(InPoint − Mins), 0)과 같은 값)다.
    const float3 toMin = max(mins - position, float3(0.0, 0.0, 0.0));
    const float3 toMax = max(position - maxs, float3(0.0, 0.0, 0.0));
    return dot(toMin, float3(1.0, 1.0, 1.0)) + dot(toMax, float3(1.0, 1.0, 1.0));
}

// capture 하나의 합성 기여(rgb)와 남은 알파 갱신이다. P·captureCenter는 translated world다. brightness는 구운 조명이 있는
// view만 모으는 평균 밝기(x)와 그 남은 비율(y)이다. 빈 slot은 둘 다 바꾸지 않는다: 색은 뒤의 하늘이 그대로 비치는데
// 평균만 0에 가까워지면 섞기 배율이 상한까지 커진다.
void ReflectionCaptureAccumulate(uint captureIndex, float3 P, float3 R, float mip, inout float3 result,
                                 inout float alpha, inout float2 brightness) {
    const uint base = reflectionCaptureParameters.z + captureIndex * ReflectionCaptureDataFloat4s;
    const float4 centerAndRadius = DIRECT_LIGHTING_LIGHT_DATA[base];
    const float4 properties = DIRECT_LIGHTING_LIGHT_DATA[base + 1u];
    const float3 toPoint = P - centerAndRadius.xyz;
    const float pointDistance = length(toPoint);
    const float radius = centerAndRadius.w;
    if (!(pointDistance < radius)) {
        return;
    }

    const float4 offsetAndBlend = DIRECT_LIGHTING_LIGHT_DATA[base + 6u];
    const float3 captureOffset = offsetAndBlend.xyz;
    float distanceAlpha = 0.0;
    float3 lookup = R;
    if (properties.z > 0.5) {
        // UE GetLookupVectorForBoxCapture(NormalAdjust 0)다.
        const float3 row0 = DIRECT_LIGHTING_LIGHT_DATA[base + 2u].xyz;
        const float3 row1 = DIRECT_LIGHTING_LIGHT_DATA[base + 3u].xyz;
        const float3 row2 = DIRECT_LIGHTING_LIGHT_DATA[base + 4u].xyz;
        const float4 scales = DIRECT_LIGHTING_LIGHT_DATA[base + 5u];
        const float3 localStart = toPoint.x * row0 + toPoint.y * row1 + toPoint.z * row2;
        const float3 localRay = R.x * row0 + R.y * row1 + R.z * row2;
        const float3 inverse = rcp(localRay);
        const float3 first = inverse * (-1.0 - localStart);
        const float3 second = inverse * (1.0 - localStart);
        const float3 furthest = max(first, second);
        const float intersection = min(furthest.x, min(furthest.y, furthest.z));
        lookup = P + intersection * R - (centerAndRadius.xyz + captureOffset);
        const float3 extent = scales.xyz - ReflectionCaptureBoxShrinkScale * scales.w;
        const float boxDistance = ReflectionCaptureBoxDistance(-extent, extent, localStart * scales.xyz);
        const float width = ReflectionCaptureBoxFadeScale * scales.w;
        distanceAlpha = width > 0.0 ? 1.0 - smoothstep(0.0, width, boxDistance) : (boxDistance > 0.0 ? 0.0 : 1.0);
    } else {
        // UE GetLookupVectorForSphereCapture다.
        const float b = dot(R, toPoint);
        const float c = dot(toPoint, toPoint) - radius * radius;
        const float determinant = b * b - c;
        if (determinant >= 0.0) {
            const float farIntersection = sqrt(determinant) - b;
            lookup = toPoint + farIntersection * R - captureOffset;
            const float x = saturate(ReflectionCaptureSphereFadeScale * saturate(pointDistance / radius) -
                                     ReflectionCaptureSphereFadeBias);
            distanceAlpha = 1.0 - x * x * (3.0 - 2.0 * x);
        }
    }

    // 나중에 찍힌 capture는 서서히 올라온다(Renderer 53.9절 — UE ComputeCurrentFade).
    distanceAlpha *= properties.w;
    float4 captured = REFLECTION_CAPTURES_CUBE_ARRAY.SampleLevel(REFLECTION_CAPTURES_CUBE_ARRAY_SAMPLER,
                                                                 float4(lookup, properties.y), mip);
    if (offsetAndBlend.w > 0.0) {
        // 부드러운 다시 찍기다: 정수 자리 − 1이 옛 slot, 소수 자리가 새 내용의 비율이다.
        const float4 old = REFLECTION_CAPTURES_CUBE_ARRAY.SampleLevel(
            REFLECTION_CAPTURES_CUBE_ARRAY_SAMPLER, float4(lookup, floor(offsetAndBlend.w) - 1.0), mip);
        captured = lerp(old, captured, frac(offsetAndBlend.w));
    }

    result += captured.rgb * (distanceAlpha * properties.x * alpha);
    alpha *= 1.0 - captured.a * distanceAlpha;
    if (ViewHasBakedLighting()) {
        const float average = ReflectionCaptureBlendedBrightness(properties.y, offsetAndBlend.w);
        if (average >= 0.0) {
            brightness.x += average * distanceAlpha * brightness.y;
            brightness.y *= 1.0 - distanceAlpha;
        }
    }
}

// capture 합성 + 남은 알파 × sky 반사다(UE CompositeReflectionCapturesAndSkylightTWS). capture 합에만 View
// precomputedIndirectSpecularColorScale을 곱한다(UE ReflectionEnvironmentComposite.ush:213–216 — sky 반사는 곱하지 않는다,
// Renderer 35.2절 RS11a). P는 translated world, R은 반사 방향, startAlpha는 시작 알파(Forward 1,
// Deferred specular occlusion), skyReflection은 sky light 반사(× skyLightColor — 없으면 0)다. capture가 없는 view
// (capture face view 포함)는 startAlpha × skyReflection이다.
//
// 구운 조명이 있는 view는 반사를 indirectIrradiance와 섞는다(30.6.8절 RS7e3). 확산을 구울 수 있는 sky light의 반사는
// 배율을 받고, 확산이 모두 실행 중인 sky light의 반사는 배율 뒤에 더한다. 다른 view는 indirectIrradiance를 읽지 않는다.
float3 ReflectionCaptureComposite(float3 P, float3 R, float roughness, float startAlpha,
                                  float indirectIrradiance, float3 skyReflection, float4 svPosition,
                                  float viewDepth) {
    float3 result = float3(0.0, 0.0, 0.0);
    float alpha = startAlpha;
    float2 brightness = float2(0.0, 1.0);
    const uint captureCount = reflectionCaptureParameters.y;
    if (captureCount > 0u) {
        const float levelFrom1x1 = ReflectionCaptureRoughestMip -
                                   ReflectionCaptureRoughnessMipScale * log2(max(roughness, ReflectionCaptureMinRoughness));
        const float mip = float(reflectionCaptureParameters.w) - 1.0 - levelFrom1x1;
        const uint cellCount = lightGridSize.x * lightGridSize.y * lightGridSize.z;
        const uint headerCell = cellCount + ForwardLightGridCell(svPosition, viewDepth);
        const uint start = DIRECT_LIGHTING_LIGHT_GRID[headerCell * ForwardLightGridHeaderUints];
        const uint packed = DIRECT_LIGHTING_LIGHT_GRID[headerCell * ForwardLightGridHeaderUints + 1u];
        if ((packed & ForwardLightGridOverflowBit) != 0u) {
            // 넘친 셀은 capture 전체를 정렬 순서로 본다(광원과 같은 보수 대체).
            for (uint capture = 0u; capture < captureCount && alpha >= ReflectionCaptureMinAlpha; ++capture) {
                ReflectionCaptureAccumulate(capture, P, R, mip, result, alpha, brightness);
            }
        } else {
            const uint listBase = 2u * cellCount * ForwardLightGridHeaderUints + start;
            for (uint entry = 0u; entry < packed && alpha >= ReflectionCaptureMinAlpha; ++entry) {
                ReflectionCaptureAccumulate(DIRECT_LIGHTING_LIGHT_GRID[listBase + entry], P, R, mip, result, alpha,
                                            brightness);
            }
        }
    }

    result *= precomputedIndirectSpecularColorScale.rgb;
    if (ViewHasBakedLighting()) {
        float averageBrightness = brightness.x * Luminance(precomputedIndirectSpecularColorScale.rgb);
        const bool bakedSky = SkyLightingPresent() && (uint)skyLightParameters.y != SkyLightingDiffuseDynamic;
        if (bakedSky) {
            result += alpha * skyReflection;
            averageBrightness += brightness.y * SkyIrradianceTexel(SkyLightingAverageTexel).x *
                                 Luminance(skyLightColor.rgb);
            alpha = 0.0;
        }

        result *= ReflectionCaptureMixingWeight(indirectIrradiance, averageBrightness, roughness);
    }

    return result + alpha * skyReflection;
}

#endif
