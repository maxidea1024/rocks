// 간접 확산광의 방향과 색 규칙이다(Docs/Design/Renderer 30.6.5절 RS7e1 — UE BasePassPixelShader.usf:1326–1360).
// sky 확산(Lighting/SkyLighting.rsh)과 라이트맵 확산(StaticLighting/LightmapSample.rsh)이 같이 쓴다. 자원을 읽지
// 않는다.
#pragma once

#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"

// ClearCoat 간접광 상수다(UE RemapClearCoatDiffuseAndSpecularColor — ClearCoatCommon.ush:22–42, 위층 F0 —
// ReflectionEnvironmentPixelShader.usf:256).
static const float SkyLightingClearCoatF0 = 0.04;
static const float SkyLightingClearCoatMetalSpecular = 0.9;
static const float SkyLightingClearCoatAbsorptionFalloff = 0.85;
static const float SkyLightingClearCoatAbsorptionSquareBlend = -0.78;
static const float SkyLightingClearCoatRefractionRoughnessScale = 1.25;

// 간접광의 확산·반사 색이다.
struct SkyLightingColors {
    float3 diffuse;
    float3 specular;
};

// 간접광 확산·반사 색이다(Renderer 32.3절 RS9a1). ClearCoat 두 층이면 UE RemapClearCoatDiffuseAndSpecularColor
// (ClearCoatCommon.ush:22–42 — 위층 감쇠·굴절 흡수로 base color·specular를 바꿔 다시 계산, SpecularOverride 없음)다.
// roughness는 바닥층 roughness(UE GBuffer.Roughness)다. 확산 색의 모델별 덧셈은 SkyLightingIndirectDiffuseColor다.
SkyLightingColors SkyLightingSurfaceColors(ShadingParameters shading, float roughness, float noV, bool clearCoatLayers) {
    SkyLightingColors colors;
    colors.diffuse = shading.diffuseColor;
    colors.specular = shading.f0;
    if (!clearCoatLayers) {
        return colors;
    }

    const float refractionScale =
        ((noV * 0.5 + 0.5) * noV - 1.0) *
            saturate(SkyLightingClearCoatRefractionRoughnessScale -
                     SkyLightingClearCoatRefractionRoughnessScale * roughness) +
        1.0;
    const float3 absorptionColor = shading.baseColor * (1.0 / SkyLightingClearCoatMetalSpecular);
    const float3 absorption =
        absorptionColor *
        ((noV - 1.0) * SkyLightingClearCoatAbsorptionFalloff *
             (1.0 - lerp(absorptionColor, absorptionColor * absorptionColor, SkyLightingClearCoatAbsorptionSquareBlend)) +
         1.0);
    const float fresnelWeight = Pow5(1.0 - noV);
    const float fresnel = fresnelWeight + (1.0 - fresnelWeight) * SkyLightingClearCoatF0;
    const float clearCoat = shading.customData0;
    const float layerAttenuation = lerp(1.0, 1.0 - fresnel, clearCoat);
    const float3 baseColor = lerp(shading.baseColor * layerAttenuation,
                                  SkyLightingClearCoatMetalSpecular * absorption * refractionScale,
                                  shading.metallic * clearCoat);
    colors.diffuse = baseColor - baseColor * shading.metallic;
    const float specular = lerp(shading.specular, refractionScale, clearCoat);
    const float dielectricF0 = DielectricSpecularScale * specular;
    colors.specular = lerp(float3(dielectricF0, dielectricF0, dielectricF0), baseColor, shading.metallic);
    return colors;
}

// ClearCoat 바닥층 법선이다(32.4절 RS9a2 — CLEAR_COAT_BOTTOM_NORMAL이 켜진 ClearCoat는 아래 법선, 나머지는 위 법선).
// sky 확산 SH 방향(UE SkyLightDiffuse GetClearCoatBottomNormal·forward InputBentNormal)과 바닥층 반사 방향이 쓴다.
float3 SkyLightingBottomNormal(ShadingParameters shading, float3 normal) {
#if CLEAR_COAT_BOTTOM_NORMAL
    if (shading.shadingModel == ShadingModelClearCoat) {
        return shading.clearCoatBottomNormal;
    }
#endif

    return normal;
}

// sky 확산에 곱하는 색이다(UE SkyLightDiffuse·forward DiffuseColorForIndirect — SkyLightingDiffuseShared.ush:107–126,
// BasePassPixelShader.usf:1328–1341): Subsurface는 subsurfaceColor를, Cloth는 fuzz 색 × cloth를 더한다.
float3 SkyLightingIndirectDiffuseColor(ShadingParameters shading, float3 diffuseColor) {
    if (shading.shadingModel == ShadingModelSubsurface) {
        return diffuseColor + shading.subsurfaceColor;
    }

    if (shading.shadingModel == ShadingModelCloth) {
        return diffuseColor + shading.subsurfaceColor * shading.customData0;
    }

#if TOON_SHADING
    if (shading.shadingModel == ShadingModelToon) {
        return diffuseColor * shading.toon.diffuseIndirectScale;
    }
#endif

    return diffuseColor;
}
