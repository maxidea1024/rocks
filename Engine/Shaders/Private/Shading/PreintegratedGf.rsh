// PreintegratedGF 표 EnvBRDF다(UE BRDF.ush EnvBRDF — PreIntegratedGF bilinear clamp 표본, Docs/Design/Renderer 30.2절
// RS7a2·52.9절 TLV4b). 표 텍스처 이름은 include 앞 매크로 PREINTEGRATED_GF_TABLE(128×32 RG — Load bilinear, texel 중심
// (i + 0.5) ÷ 크기)로 받는다. sky 셰이딩(Lighting/SkyLighting.rsh)과 ambient cubemap 합성(Deferred/AmbientCubemapComposite.rsf)이
// 쓴다. C++ 표 크기는 Renderer/SkyLight.h PreintegratedGfWidth·PreintegratedGfHeight다.
#pragma once

#ifndef PREINTEGRATED_GF_TABLE
#error "Define PREINTEGRATED_GF_TABLE (the PreintegratedGF texture) before including PreintegratedGf.rsh"
#endif

#include "/Engine/Private/Shading/EnvironmentBrdf.rsh"

// PreintegratedGF 크기(UE 128×32)다.
static const uint2 PreintegratedGfSize = uint2(128u, 32u);

// 표의 (A, B)다(x = NoV, y = roughness — bilinear clamp, Load 넷).
float2 PreintegratedGfLookup(float noV, float roughness) {
    const float2 size = float2(PreintegratedGfSize);
    const float2 position = float2(noV, roughness) * size - 0.5;
    const float2 base = floor(position);
    const float2 fraction = position - base;
    const int2 maximum = int2(PreintegratedGfSize) - 1;
    const int2 p0 = clamp(int2(base), int2(0, 0), maximum);
    const int2 p1 = clamp(int2(base) + 1, int2(0, 0), maximum);
    const float2 top = lerp(PREINTEGRATED_GF_TABLE.Load(int3(p0.x, p0.y, 0)).rg,
                            PREINTEGRATED_GF_TABLE.Load(int3(p1.x, p0.y, 0)).rg, fraction.x);
    const float2 bottom = lerp(PREINTEGRATED_GF_TABLE.Load(int3(p0.x, p1.y, 0)).rg,
                               PREINTEGRATED_GF_TABLE.Load(int3(p1.x, p1.y, 0)).rg, fraction.x);
    return lerp(top, bottom, fraction.y);
}

// UE EnvBRDF의 F90 지정 형태다(F0 × A + F90 × B).
float3 PreintegratedEnvBrdfF90(float3 specularColor, float f90, float roughness, float noV) {
    const float2 ab = PreintegratedGfLookup(noV, roughness);
    return specularColor * ab.x + f90 * ab.y;
}

// UE EnvBRDF다(F90 = saturate(50 F0.g)).
float3 PreintegratedEnvBrdf(float3 specularColor, float roughness, float noV) {
    return PreintegratedEnvBrdfF90(specularColor, saturate(EnvironmentBrdfF90Scale * specularColor.g), roughness, noV);
}
