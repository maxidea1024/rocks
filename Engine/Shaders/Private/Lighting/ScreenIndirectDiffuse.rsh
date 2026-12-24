// 화면 간접 확산광의 합성이다(Docs/Design/Renderer 36.4b절 VC4c·37.5m절 6). forwardLight 자원(ForwardLightResources —
// Forward+ base pass·Deferred 조명 파라미터)과 View 상수를 가진 셰이더가 Lighting/SkyLighting.rsh 뒤에 넣는다. 두 경로가
// 같은 함수를 쓴다.
//
// 텍스처(forwardLight.indirectIrradiance)는 조도 ÷ π이고 노출을 뺀 값이다. 간접광이 없는 view는 검은 1×1이다.
//   VoxelConeTracing: 화면 버퍼를 덮고, 크기는 다를 수 있다.
//   Radia(VIEW_FLAG_RADIA_GATHER): view 사각형 크기의 칸 둘이나 셋이다. 위에서부터 앞면, 양면 잎의 뒷면, 짧은 거리 AO
//   (37.5n절 7 — 끄면 이 칸이 없다)다.
#pragma once

#include "/Engine/Private/Lighting/VoxelIndirectDiffuse.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Shared/ViewFlagDefinitions.h"

// AO의 다중 반사에서 보는 반사율의 상한이다(UE MaxAOMultibounceAlbedo).
static const float ScreenIndirectMaxOcclusionAlbedo = 0.5;
// 빛이 비치는 잎에서 짧은 거리 AO의 세기에 곱한다(UE FoliageOcclusionStrength).
static const float ScreenIndirectFoliageOcclusion = 0.7;

bool ScreenIndirectFromRadia() {
    return (viewFlags & VIEW_FLAG_RADIA_GATHER) != 0u;
}

// 앞면(backface면 뒷면)이 받는 빛이다. 후처리의 간접광 배율을 곱한 값이다. Radia view에서만 부른다. 구하지 못한 view의
// 검은 1×1은 그대로 검정이다.
float3 LoadRadiaGather(float4 svPosition, bool backface) {
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectIrradiance.GetDimensions(width, height);
    const int2 last = int2(int(width), int(height)) - 1;
    const int2 pixel = min(int2(svPosition.xy - viewRectMin) + int2(0, backface ? int(renderSize.y) : 0), last);
    return forwardLight_indirectIrradiance.Load(int3(pixel, 0)).rgb * indirectLightingColorScale.rgb;
}

// 짧은 거리 AO다: rgb는 열린 쪽의 방향(world) × 열린 비율, a는 세기(0이면 쓰지 않는다)다. Radia view에서만 부른다.
float4 LoadRadiaGatherOcclusion(float4 svPosition) {
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectIrradiance.GetDimensions(width, height);
    const int rows = int(renderSize.y);
    const int2 pixel = int2(svPosition.xy - viewRectMin);
    float4 occlusion = float4(0.0, 0.0, 1.0, 0.0);
    if (int(height) >= rows * 3) {
        occlusion = forwardLight_indirectIrradiance.Load(int3(pixel + int2(0, rows * 2), 0));
    }

    return occlusion;
}

// 빛이 뒤에서 비치는 잎이다. 짧은 거리 AO를 덜 받는다.
bool ScreenIndirectIsFoliage(uint shadingModel) {
    return shadingModel == ShadingModelTwoSidedFoliage || shadingModel == ShadingModelSubsurface;
}

// Radia의 빛을 받는 표면이다(UE DiffuseIndirectComposite.usf). diffuseColor는 모델마다의 몫을 더한 확산색,
// backfaceColor는 뒷면으로 받는 색(양면 잎이 아니면 0)이다. 재질 AO와 짧은 거리 AO는 여기서 곱한다.
float3 ShadeRadiaGather(float3 diffuseColor, float3 backfaceColor, bool foliage, float ao, float4 svPosition) {
    const float3 front = LoadRadiaGather(svPosition, false) * diffuseColor;
    float3 back = float3(0.0, 0.0, 0.0);
    if (any(backfaceColor > 0.0)) {
        back = LoadRadiaGather(svPosition, true) * backfaceColor;
    }

    const float3 albedo = min(diffuseColor, ScreenIndirectMaxOcclusionAlbedo);
    const float4 occlusion = LoadRadiaGatherOcclusion(svPosition);
    const float strength = occlusion.a * (foliage ? ScreenIndirectFoliageOcclusion : 1.0);
    const float3 shortRange =
        lerp(float3(1.0, 1.0, 1.0), AmbientOcclusionMultiBounce(albedo, saturate(length(occlusion.rgb))), strength);
    return (front + back) * AmbientOcclusionMultiBounce(albedo, ao) * shortRange;
}

// 픽셀이 화면 간접 확산광으로 내는 빛(노출 전)이다. 조명하지 않는 모델은 0이다. roughness는 바닥층의 것, ao는 재질 AO다.
float3 ScreenIndirectDiffuse(ShadingParameters shading, float3 normal, float3 cameraVector, float roughness, float ao,
                             float4 svPosition) {
    float3 lighting = float3(0.0, 0.0, 0.0);
    if (shading.shadingModel != ShadingModelUnlit && shading.supported) {
        if (ScreenIndirectFromRadia()) {
            float3 diffuseColor = float3(0.0, 0.0, 0.0);
            float3 backfaceColor = float3(0.0, 0.0, 0.0);
            if (shading.shadingModel == ShadingModelHair) {
                float3 lookup;
                diffuseColor = HairEnvDiffuseColor(shading, cameraVector, normal, lookup);
            } else {
                const float noV = saturate(dot(normal, cameraVector));
                const SkyLightingColors colors =
                    SkyLightingSurfaceColors(shading, roughness, noV, SkyLightingUsesClearCoatLayers(shading));
                diffuseColor = SkyLightingIndirectDiffuseColor(shading, colors.diffuse);
                backfaceColor = shading.shadingModel == ShadingModelTwoSidedFoliage ? shading.subsurfaceColor
                                                                                    : float3(0.0, 0.0, 0.0);
            }

            lighting = ShadeRadiaGather(diffuseColor, backfaceColor, ScreenIndirectIsFoliage(shading.shadingModel), ao,
                                        svPosition);
        } else {
            lighting = ForwardVoxelIndirectDiffuse(shading.diffuseColor * SkyLightingDiffuseScale(shading), svPosition);
        }
    }

    return lighting;
}
