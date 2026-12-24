// 화면 간접 확산광의 합성이다(Docs/Design/Renderer 36.4b절 VC4c·37.5m절 6). forwardLight 자원(ForwardLightResources —
// Forward+ base pass·Deferred 조명 파라미터)과 View 상수를 가진 셰이더가 Lighting/SkyLighting.rsh 뒤에 넣는다. 두 경로가
// 같은 함수를 쓴다.
//
// 텍스처(forwardLight.indirectIrradiance)는 조도 ÷ π이고 노출을 뺀 값이다. 간접광이 없는 view는 검은 1×1이다.
//   VoxelConeTracing: 화면 버퍼를 덮고, 크기는 다를 수 있다.
//   Radia(VIEW_FLAG_RADIA_GATHER): view 사각형 크기 둘이다. 위는 앞면, 아래는 양면 잎의 뒷면이다.
#pragma once

#include "/Engine/Private/Lighting/VoxelIndirectDiffuse.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Shared/ViewFlagDefinitions.h"

// AO의 다중 반사에서 보는 반사율의 상한이다(UE MaxAOMultibounceAlbedo).
static const float ScreenIndirectMaxOcclusionAlbedo = 0.5;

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

// Radia의 빛을 받는 표면이다(UE DiffuseIndirectComposite.usf). diffuseColor는 모델마다의 몫을 더한 확산색,
// backfaceColor는 뒷면으로 받는 색(양면 잎이 아니면 0)이다. 재질 AO는 여기서 곱한다.
float3 ShadeRadiaGather(float3 diffuseColor, float3 backfaceColor, float ao, float4 svPosition) {
    const float3 front = LoadRadiaGather(svPosition, false) * diffuseColor;
    float3 back = float3(0.0, 0.0, 0.0);
    if (any(backfaceColor > 0.0)) {
        back = LoadRadiaGather(svPosition, true) * backfaceColor;
    }

    return (front + back) *
           AmbientOcclusionMultiBounce(min(diffuseColor, ScreenIndirectMaxOcclusionAlbedo), ao);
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

            lighting = ShadeRadiaGather(diffuseColor, backfaceColor, ao, svPosition);
        } else {
            lighting = ForwardVoxelIndirectDiffuse(shading.diffuseColor * SkyLightingDiffuseScale(shading), svPosition);
        }
    }

    return lighting;
}
