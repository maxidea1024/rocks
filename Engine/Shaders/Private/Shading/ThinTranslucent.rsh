// ThinTranslucent 표면 합성이다(Docs/Design/Renderer 32.12절 RS9d2 — UE ThinTranslucentCommon.ush
// AccumulateThinTranslucentModel, THIN_TRANSLUCENT_USE_DOTNV_THICKNESS 1). 빛은 배경 → 얇은 흡수층 →
// 카메라로 지나며 두 번의 Fresnel(F_Schlick — 나갈 때도 같은 비율)과 경로 길이 1/NoV의 흡수를 받는다.
// base color·emissive는 흡수층 위 top 층(coverage = 머티리얼 Opacity)이고 반사는 그 위다.
#pragma once

#include "/Engine/Private/Lighting/DirectLighting.rsh"

// UE NoV 하한(ThinTranslucentCommon.ush:23 — saturate(|N·V| + 1e-5))이다.
static const float ThinTranslucentMinNoV = 1e-5;

struct ThinTranslucentSurface {
    // 더하는 휘도(coverage를 곱한 값 — UE DualBlendSurfaceLuminancePostCoverage)다.
    float3 luminance;
    // 배경에 곱하는 투과(coverage 전 — UE DualBlendSurfaceTransmittancePreCoverage)다.
    float3 transmittance;
    // 표면 coverage(UE DualBlendSurfaceCoverage — 출력 노드 SurfaceCoverage)다.
    float coverage;
};

// N은 픽셀 법선, V는 카메라 벡터, specularColor는 GBuffer SpecularColor(f0), diffuse·specular는
// 따로 모은 확산(직접 + sky)·반사(직접 + IBL) 휘도, topCoverage는 머티리얼 Opacity,
// transmittanceColor·surfaceCoverage는 ThinTranslucentMaterialOutput이다.
ThinTranslucentSurface AccumulateThinTranslucent(float3 N, float3 V, float3 specularColor, float3 diffuse,
                                                 float3 specular, float3 emissive, float topCoverage,
                                                 float3 transmittanceColor, float surfaceCoverage) {
    const float NoV = saturate(abs(dot(N, V)) + ThinTranslucentMinNoV);
    const float pathLength = rcp(NoV);
    const float3 bottomTransmittance = exp(log(transmittanceColor) * pathLength);
    const float3 fresnel = ForwardFresnelSchlick(specularColor, NoV);
    const float3 transmittance = (1.0 - fresnel) * bottomTransmittance * (1.0 - fresnel) * (1.0 - topCoverage);
    const float3 surfaceColor = (diffuse + emissive) * topCoverage + specular;
    ThinTranslucentSurface result;
    result.coverage = surfaceCoverage;
    result.luminance = surfaceColor * surfaceCoverage;
    result.transmittance = transmittance;
    return result;
}
