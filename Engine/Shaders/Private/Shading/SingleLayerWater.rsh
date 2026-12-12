// SingleLayerWater 부피 조명이다(Docs/Design/Renderer 32.13절 RS9d3a — UE SingleLayerWaterShading.ush
// EvaluateWaterVolumeLighting의 FULL 품질, 물 위 카메라, SingleLayerWaterCommon.ush의 bilateral 깊이·
// WaterRefract, ParticipatingMediaCommon.ush 위상 함수, ShadingCommon.ush IOR). 굴절(RS9d3b)은 호출자가
// 공용 식(Distortion/DistortionCommon.rsh)으로 만든 버퍼 UV offset을 받아 물 두께로 줄이고 그 자리를 읽는다(무효면
// 픽셀 자리). 물 없는 장면은 메시 pass scene 공급 칸이다: sceneDepth(물 전 깊이 복사본 — reversed-Z, 정수
// Load), sceneColorCopy(물 전 장면 색 복사본 — RGBA16Float, × preExposure, 정수 Load).
#pragma once

#include "/Engine/Private/Math/MathConstants.rsh"
#include "/Engine/Private/Distortion/DistortionCommon.rsh"

// UE 상수(SingleLayerWaterShading.ush·SingleLayerWaterCommon.ush)다: 물가 ColorScaleBehindWater 페이드
// (부피 깊이 × 0.02), 소광 하한, albedo 분모 하한, bilateral 무게 합 하한, 물 없는 장면 UV 안쪽 여백(texel).
static const float WaterColorScaleFadeScale = 0.02;
static const float WaterExtinctionFloor = 1e-5;
static const float WaterWeightSumFloor = 1e-5;
static const float WaterRefractionGuardBand = 0.55;
// 굴절을 물 두께로 줄이는 폭(cm — UE saturate((뒤 깊이 − 물 깊이) / 30))이다.
static const float WaterRefractionThicknessFade = 30.0;
// UE DielectricSpecularToF0(0.08 × Specular)·F0 상한(DielectricF0ToIor min(F0, 0.99))이다.
static const float WaterDielectricF0Scale = 0.08;
static const float WaterMaxF0 = 0.99;
// UE SchlickPhase의 K 다항식 계수다.
static const float WaterSchlickK1 = 1.55;
static const float WaterSchlickK3 = 0.55;

float WaterIsotropicPhase() {
    return 1.0 / (4.0 * Pi);
}

float WaterSchlickPhase(float g, float cosTheta) {
    const float k = WaterSchlickK1 * g - WaterSchlickK3 * g * g * g;
    const float factor = 1.0 + k * cosTheta;
    return (1.0 - k * k) / (4.0 * Pi * factor * factor);
}

// UE DielectricF0ToIor(DielectricSpecularToF0(specular))다.
float WaterIorFromSpecular(float specular) {
    const float f0 = WaterDielectricF0Scale * specular;
    return 2.0 / (1.0 - sqrt(min(f0, WaterMaxF0))) - 1.0;
}

// UE WaterRefract(V = 카메라 쪽, eta = 1/IOR)다. 전반사면 false다.
bool WaterRefract(float3 V, float3 N, float eta, out float3 R) {
    const float cosThetaI = dot(V, N);
    const float cosThetaT2 = 1.0 - eta * eta * (1.0 - cosThetaI * cosThetaI);
    bool refracted = cosThetaT2 >= 0.0;
    if (refracted) {
        const float cosThetaT = -(cosThetaI >= 0.0 ? 1.0 : -1.0) * sqrt(cosThetaT2);
        R = (eta * cosThetaI + cosThetaT) * N - eta * V;
    } else {
        R = reflect(-V, N);
    }

    return refracted;
}

// 물 없는 장면 bilateral 표본이다(UE SampleSceneDepthWithoutWaterBilateral — Gather 대신 정수 Load 넷).
struct WaterBehindSample {
    // 무게(합 1, 무효면 모두 0 — 순서는 texel (0,0)·(1,0)·(0,1)·(1,1))다.
    float4 weights;
    // 무게 평균 view 깊이다.
    float sceneDepth;
    int2 texel;
};

// bufferUv는 버퍼 UV, waterDepth는 물 표면 view 깊이, slope는 물 깊이 기울기 허용(UE max |ddx|, |ddy| — Rocks는
// coarse 미분)이다.
WaterBehindSample WaterSampleBehind(float2 bufferUv, float waterDepth, float slope) {
    uint width = 0u;
    uint height = 0u;
    sceneDepth.GetDimensions(width, height);
    const float2 size = float2(width, height);
    const float2 position = bufferUv * size - 0.5;
    const int2 base = int2(floor(position));
    const float2 f = position - float2(base);
    const int2 maximum = int2(width, height) - int2(1, 1);
    const int2 offsets[4] = {int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1)};
    const float4 bilinear =
        float4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    float depths[4];
    float4 weights = float4(0.0, 0.0, 0.0, 0.0);
    [unroll] for (uint index = 0u; index < 4u; ++index) {
        const int2 texel = clamp(base + offsets[index], int2(0, 0), maximum);
        depths[index] = MaterialPassConvertFromDeviceZ(sceneDepth.Load(int3(texel, 0)));
        weights[index] = bilinear[index] * (depths[index] + slope >= waterDepth ? 1.0 : 0.0);
    }

    const float sum = weights.x + weights.y + weights.z + weights.w;
    weights *= sum > WaterWeightSumFloor ? rcp(sum) : 0.0;
    WaterBehindSample result;
    result.weights = weights;
    result.sceneDepth = dot(float4(depths[0], depths[1], depths[2], depths[3]), weights);
    result.texel = base;
    return result;
}

// 같은 무게의 물 없는 장면 색(× preExposure)이다.
float3 WaterBehindColor(WaterBehindSample behind) {
    uint width = 0u;
    uint height = 0u;
    sceneColorCopy.GetDimensions(width, height);
    const int2 maximum = int2(width, height) - int2(1, 1);
    const int2 offsets[4] = {int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1)};
    float3 color = float3(0.0, 0.0, 0.0);
    [unroll] for (uint index = 0u; index < 4u; ++index) {
        const int2 texel = clamp(behind.texel + offsets[index], int2(0, 0), maximum);
        color += sceneColorCopy.Load(int3(texel, 0)).rgb * behind.weights[index];
    }

    return color;
}

struct WaterVolumeInputs {
    // 물 표면의 translated world 위치·법선(정규화)·카메라 벡터(V)·view 깊이·svPosition이다.
    float3 position;
    float3 normal;
    float3 cameraVector;
    float waterDepth;
    float4 svPosition;
    float specular;
    // 머티리얼 SingleLayerWaterMaterialOutput 0–3이다.
    float3 scattering;
    float3 absorption;
    float phaseG;
    float3 colorScaleBehindWater;
    // 주 directional 광원(없으면 조도 0)의 조도·광원 쪽 방향·그림자, sky SH 확산 조도(휘도 × π)다.
    float3 sunIlluminance;
    float3 sunDirection;
    float sunShadow;
    float3 ambientIlluminance;
    float3 envBrdf;
    float waterVisibility;
    // 굴절 버퍼 UV offset(UE ComputeBufferUVDistortion 결과 — PostProcessUVDistortion·두께 감쇠 전)과 굴절
    // depth bias다.
    float2 bufferUvDistortion;
    float refractionDepthBias;
};

// UE EvaluateWaterVolumeLighting(...).Luminance다(휘도 — preExposure 전).
float3 EvaluateWaterVolumeLighting(WaterVolumeInputs inputs) {
    float3 luminance = float3(0.0, 0.0, 0.0);
    if (inputs.waterVisibility > 0.0) {
        // 물 없는 장면 사각형 안쪽(0.55 texel)으로 UV를 자른다(UE GetSingleLayerWaterRefractionUVMinMax).
        const float2 minimumUv = (viewRectMin + WaterRefractionGuardBand) * invBufferSize;
        const float2 maximumUv = (viewRectMin + renderSize - WaterRefractionGuardBand) * invBufferSize;
        const float2 bufferUv = clamp(inputs.svPosition.xy * invBufferSize, minimumUv, maximumUv);
        const float slope = max(abs(ddx(inputs.waterDepth)), abs(ddy(inputs.waterDepth)));
        const WaterBehindSample pixelBehind = WaterSampleBehind(bufferUv, inputs.waterDepth, slope);
        // 굴절 자리(UE PostProcessUVDistortion·두께 감쇠 — :112–153): 그 자리 무게가 모두 0이면 픽셀 자리다.
        float2 distortion = inputs.bufferUvDistortion *
                            DistortionDepthWeight(pixelBehind.sceneDepth, inputs.waterDepth,
                                                  inputs.refractionDepthBias) *
                            DistortionScaleBias;
        distortion *= saturate((pixelBehind.sceneDepth - inputs.waterDepth) / WaterRefractionThicknessFade);
        const float2 distortedUv = clamp(bufferUv + distortion, minimumUv, maximumUv);
        const WaterBehindSample distorted = WaterSampleBehind(distortedUv, inputs.waterDepth, slope);
        WaterBehindSample behind = pixelBehind;
        if (any(distorted.weights != float4(0.0, 0.0, 0.0, 0.0))) {
            behind = distorted;
        }
        const float waterVolumeDepth = max(0.0, behind.sceneDepth - inputs.waterDepth);
        const float3 scattering = max(float3(0.0, 0.0, 0.0), inputs.scattering);
        const float3 absorption = max(float3(0.0, 0.0, 0.0), inputs.absorption);
        const float phaseG = clamp(inputs.phaseG, -1.0, 1.0);
        const float3 colorScale =
            lerp(float3(1.0, 1.0, 1.0), max(float3(0.0, 0.0, 0.0), inputs.colorScaleBehindWater),
                 saturate(waterVolumeDepth * WaterColorScaleFadeScale));
        const float3 extinction = scattering + absorption;
        const float3 extinctionSafe = max(extinction, WaterExtinctionFloor);
        float sunPhase = 0.0;
        float3 underWaterRay;
        if (WaterRefract(inputs.cameraVector, inputs.normal, 1.0 / WaterIorFromSpecular(inputs.specular),
                         underWaterRay)) {
            sunPhase = WaterSchlickPhase(phaseG, dot(-inputs.sunDirection, underWaterRay));
        }

        // 뒤 장면 → 물 윗면 거리(평평한 물 가정 — UE)의 투과를 뒤 장면 색에 곱한다. 뒤 위치는 같은 카메라
        // 광선 위 view 깊이 비율이다(translated world 원점이 카메라 — UE의 device Z 왕복과 같은 점).
        const float behindZ = inputs.position.z * (behind.sceneDepth / inputs.waterDepth);
        const float distanceToTop = max(0.0, inputs.position.z - behindZ);
        const float3 meanTransmittanceToLight = exp(-distanceToTop * extinction);
        const float3 behindLuminance =
            WaterBehindColor(behind) * meanTransmittanceToLight * oneOverPreExposure;
        const float3 transmittance = exp(-extinction * waterVolumeDepth);
        const float3 incoming = WaterIsotropicPhase() * inputs.ambientIlluminance +
                                sunPhase * inputs.sunIlluminance * inputs.sunShadow;
        const float3 scatteringAmount = saturate(scattering * (1.0 - transmittance) / extinctionSafe);
        const float3 scattered = incoming * scatteringAmount * (1.0 - inputs.envBrdf);
        luminance = inputs.waterVisibility * (scattered + transmittance * behindLuminance * colorScale);
    }

    return luminance;
}
