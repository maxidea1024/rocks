// DBuffer decal을 머티리얼의 closure 여럿에 적용한다(Docs/Design/LayeredSurface 8.10절 — UE DBufferDecalShared.ush
// ApplyDBufferData의 Substrate 갈래). 층을 가리지 않고 모든 closure와 공유 기저에 적용하며, 연산 트리를 돌리기
// 전에 부른다. 생성 머티리얼 원문 뒤에 include한다.
#pragma once

#include "/Engine/Private/Decal/DBufferDecodeShared.rsh"
#include "/Engine/Private/Layered/LayeredClosureSurface.rsh"
#include "/Engine/Private/Layered/LayeredMaterialClosures.rsh"

// 확산색·F0를 base color·metallic·specular로 바꿔 GBuffer 재질과 같은 식을 적용하고 되돌린다. 바꾸고 되돌린 값이
// 원래와 다른 만큼은 decal이 덮지 않은 비율로 남긴다. 그래서 opacity가 0이면 값이 바뀌지 않는다.
void ApplyDBufferToSlabColor(DBufferData data, inout float3 diffuse, inout float3 f0, inout float roughness) {
    SurfaceAttributes surface = DefaultSurfaceAttributes();
    surface.shadingModel = ShadingModelDefaultLit;
    LayeredMetallicFromSlab(diffuse, f0, surface);
    const ShadingParameters before = MakeShadingParameters(surface);
    float3 unusedSubsurface = float3(0.0, 0.0, 0.0);
    ApplyDBufferToSurface(data, unusedSubsurface, roughness, surface.baseColor, surface.metallic, surface.specular);
    const ShadingParameters after = MakeShadingParameters(surface);
    float uncovered = 1.0;
#if MATERIAL_DECAL_RESPONSE_COLOR
    uncovered *= data.colorOpacity;
#endif
#if MATERIAL_DECAL_RESPONSE_ROUGHNESS
    uncovered *= data.roughnessOpacity;
#endif
    diffuse = saturate(after.diffuseColor + (diffuse - before.diffuseColor) * uncovered);
    f0 = saturate(after.f0 + (f0 - before.f0) * uncovered);
}

// normalSign은 접선 공간 법선 머티리얼의 양면 부호다(아니면 1). closure의 법선에는 아직 부호가 없다.
void ApplyDBufferToClosures(DBufferData data, float normalSign, inout LayeredMaterialClosures closures) {
    [unroll]
    for (uint index = 0u; index < MATERIAL_LAYERED_CLOSURES; ++index) {
        ApplyDBufferToSlabColor(data, closures.items[index].diffuseAlbedo, closures.items[index].f0,
                                closures.items[index].roughness);
#if MATERIAL_DECAL_RESPONSE_COLOR
        // decal은 불투명한 칠이다. 덮은 만큼 fuzz와 산란을 지운다.
        closures.items[index].fuzzAmount *= data.colorOpacity;
        closures.items[index].meanFreePath *= data.colorOpacity;
        closures.items[index].volumeMeanFreePath *= data.colorOpacity;
        closures.items[index].scatterRadius *= data.colorOpacity;
        closures.items[index].scatter = data.colorOpacity > 0.0 ? closures.items[index].scatter : LayeredScatterNone;
#endif
#if MATERIAL_DECAL_RESPONSE_ROUGHNESS
        closures.items[index].hazeWeight *= data.roughnessOpacity;
        closures.items[index].anisotropy *= data.roughnessOpacity;
#endif
#if MATERIAL_DECAL_RESPONSE_NORMAL && CLEAR_COAT_BOTTOM_NORMAL
        // 아래 법선을 따로 내지 않은 closure는 decal을 적용한 법선을 따라간다.
        const float3 basisNormal = closures.normals[(MATERIAL_LAYERED_BASIS_INDICES >> (index * 2u)) & 3u];
        if (all(closures.items[index].bottomNormal == basisNormal)) {
            float3 bottomNormal = basisNormal * normalSign;
            ApplyDBufferToNormal(data, bottomNormal);
            closures.items[index].bottomNormal = bottomNormal * normalSign;
        }
#endif
    }

#if MATERIAL_DECAL_RESPONSE_NORMAL
    [unroll]
    for (uint basisIndex = 0u; basisIndex < MATERIAL_LAYERED_BASES; ++basisIndex) {
        float3 normal = closures.normals[basisIndex] * normalSign;
        ApplyDBufferToNormal(data, normal);
        closures.normals[basisIndex] = normal * normalSign;
    }
#endif
}
