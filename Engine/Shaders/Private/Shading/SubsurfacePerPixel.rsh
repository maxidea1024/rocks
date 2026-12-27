// 화소별 산란의 거리·커널·투과다(Docs/Design/LayeredSurface 11.1절 LS4a — UE SubstrateSubsurface.ush,
// SubsurfaceProfileCommon.ush, PostProcessSubsurface.usf GetSubsurfaceProfileKernel). CPU 짝은
// Renderer/SubsurfacePerPixel.h다.
//
// 사용 예:
//   const float3 code = EncodeSubsurfaceScatterDistance(SubsurfaceScatterDistance(mfpCm, albedo));
//   if (SubsurfaceIsPerPixel(number)) { distance = DecodeSubsurfaceScatterDistance(customData.gba); }
#pragma once

#include "/Engine/Shared/SubsurfaceBurleyLayout.h"
#include "/Engine/Shared/SubsurfacePerPixelLayout.h"
#include "/Engine/Shared/SubsurfaceProfileLayout.h"
#include "/Engine/Shared/SubsurfaceTileLayout.h"

bool SubsurfaceIsPerPixel(uint profileNumber) {
    return profileNumber == SubsurfacePerPixelProfileRow;
}

// UE GetPerpendicularScalingFactor3D다.
float3 SubsurfacePerpendicularScalingFactor(float3 albedo) {
    const float3 value = abs(albedo - 0.8);
    return 1.85 - albedo + 7.0 * value * value * value;
}

// MFP(cm)와 확산색이 정하는 Burley 거리 d(mm)다. 산란 모양은 이 값만으로 정해진다.
float3 SubsurfaceScatterDistance(float3 meanFreePathCm, float3 albedo) {
    return meanFreePathCm * SubsurfaceBurleyCmToMm /
           (SubsurfacePerPixelMeanFreePathScale * SubsurfacePerpendicularScalingFactor(albedo));
}

float3 EncodeSubsurfaceScatterDistance(float3 distanceMm) {
    const float3 minimum = exp2(SubsurfacePerPixelLog2Minimum);
    return saturate((log2(max(distanceMm, minimum)) - SubsurfacePerPixelLog2Minimum) / SubsurfacePerPixelLog2Range);
}

float3 DecodeSubsurfaceScatterDistance(float3 code) {
    return exp2(code * SubsurfacePerPixelLog2Range + SubsurfacePerPixelLog2Minimum);
}

// 기준 알베도의 산란 배율이다(SubsurfaceSearchLightScalingFactor와 같은 식).
float SubsurfacePerPixelReferenceScaling() {
    const float value = SubsurfacePerPixelReferenceAlbedo - 0.33;
    return 3.5 + 100.0 * value * value * value * value;
}

// 표본용 확산 평균 자유 경로(mm)다. a는 가장 큰 성분이다.
float4 SubsurfacePerPixelDiffuseMeanFreePath(float3 distanceMm) {
    const float3 path = distanceMm * SubsurfacePerPixelReferenceScaling();
    return float4(path, max(path.r, max(path.g, path.b)));
}

// UE GetCDF3D(D, X, 0)다.
float3 SubsurfacePerPixelCdf(float3 distanceMm, float radius) {
    return 1.0 - 0.25 * exp(-radius / distanceMm) - 0.75 * exp(-radius / (3.0 * distanceMm));
}

// 분리형 커널의 표본 하나다. a는 profile 표의 값과 같은 단위다(SubsurfaceKernelTableMaxA로 나눴다).
float4 SubsurfacePerPixelKernel(float3 distanceMm, uint index, uint count) {
    const float radius =
        max(SubsurfacePerPixelDiffuseMeanFreePath(distanceMm).a, SubsurfacePerPixelMinimumRadius);
    const float range = 2u * count - 1u > SubsurfacePerPixelWideKernelSamples ? SubsurfacePerPixelWideKernelRange
                                                                           : SubsurfacePerPixelKernelRange;
    const float last = float(count - 1u);
    const float3 position = range * (float3(float(index), float(index) - 0.5, float(index) + 0.5) / last);
    const float3 squared = position * position / range;
    const float3 total = SubsurfacePerPixelCdf(distanceMm, radius * range * (1.0 + 0.5 / last));
    const float3 inner = index == 0u ? float3(0.0, 0.0, 0.0) : SubsurfacePerPixelCdf(distanceMm, radius * squared.y);
    float4 kernel;
    kernel.rgb = (SubsurfacePerPixelCdf(distanceMm, radius * squared.z) - inner) / total;
    kernel.a = SubsurfacePerPixelKernelPositionScale * squared.x * (radius / SubsurfaceBurleyCmToMm) /
               (SubsurfaceRadiusScale * SubsurfaceKernelTableMaxA);
    return kernel;
}

// 반해상도 재합성이 쓰는 반지름이다. profile은 가장 작은 커널의 마지막 표본을 쓴다.
float SubsurfacePerPixelRadiusScale(float3 distanceMm) {
    return SubsurfacePerPixelKernel(distanceMm, SubsurfaceKernel2Size - 1u, SubsurfaceKernel2Size).a *
           SubsurfaceKernelTableMaxA;
}

// 투과의 소광 계수(1/cm)다. 광학 깊이 ÷ 이 값이 두께다.
float SubsurfacePerPixelExtinction(float3 meanFreePathCm) {
    return 1.0 / max(dot(meanFreePathCm, float3(1.0, 1.0, 1.0) / 3.0), SubsurfacePerPixelMinimumMeanFreePath);
}

// 광학 깊이를 지난 빛의 비율이다(UE GetSubsurfaceTransmissionProfile의 식 — LSD33).
float3 SubsurfacePerPixelTransmittance(float3 meanFreePathCm, float3 albedo, float opticalDepth) {
    const float thickness = opticalDepth / SubsurfacePerPixelExtinction(meanFreePathCm);
    const float3 falloff = SubsurfacePerpendicularScalingFactor(albedo) * thickness /
                           max(meanFreePathCm, SubsurfacePerPixelMinimumMeanFreePath);
    return 0.25 * (exp(-falloff) + 3.0 * exp(-falloff / 3.0));
}
