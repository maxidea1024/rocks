// 간접 확산광의 방향과 색 규칙이다(Docs/Design/Renderer 30.6.5절 RS7e1 — UE BasePassPixelShader.usf:1326–1360).
// sky 확산(Lighting/SkyLighting.rsh)과 라이트맵 확산(StaticLighting/LightmapSample.rsh)이 같이 쓴다. 자원을 읽지
// 않는다.
#pragma once

#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"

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
