// slab closure의 반사에 specular profile(Docs/Design/LayeredSurface 12.3절)을 곱한다. profile이 없는 slab은 1이다.
// Shading/SpecularProfile.rsh의 atlas 이름(SPECULAR_PROFILE_ATLAS)을 먼저 정의한다.
#pragma once

#include "/Engine/Private/Layered/LayeredSurfaceTypes.rsh"
#if LAYERED_SURFACE_SPECULAR_PROFILE
#include "/Engine/Private/Shading/SpecularProfile.rsh"
#endif

// 직접광의 반사 lobe 모두(흐린 광택·clear coat를 합친 뒤)에 한 번 곱한다. L은 광원의 대표 방향이다.
float3 LayeredSpecularProfileLight(LayeredSlab slab, float3 N, float3 V, float3 L) {
    float3 color = float3(1.0, 1.0, 1.0);
#if LAYERED_SURFACE_SPECULAR_PROFILE
    [branch]
    if (HasLayeredState(slab.state, LayeredStateSpecularProfile)) {
        const float3 H = normalize(V + L);
        color = SpecularProfileLight(slab.specularProfile, saturate(dot(N, V)), saturate(dot(N, L)),
                                     saturate(dot(V, H)), saturate(dot(N, H)));
    }
#endif
    return color;
}

// 환경광·반사의 lobe 하나에 곱한다.
float3 LayeredSpecularProfileEnvironment(LayeredSlab slab, float NoV, float roughness) {
    float3 color = float3(1.0, 1.0, 1.0);
#if LAYERED_SURFACE_SPECULAR_PROFILE
    [branch]
    if (HasLayeredState(slab.state, LayeredStateSpecularProfile)) {
        color = SpecularProfileEnvironment(slab.specularProfile, NoV, roughness);
    }
#endif
    return color;
}

// GBuffer 모델 식으로 두 층을 함께 구하는 clear coat의 환경 반사에 곱한다. 두 lobe의 색을 보이는 몫으로 섞는다.
float3 LayeredSpecularProfileClearCoat(LayeredSlab slab, float NoV) {
    float3 color = float3(1.0, 1.0, 1.0);
#if LAYERED_SURFACE_SPECULAR_PROFILE
    color = lerp(LayeredSpecularProfileEnvironment(slab, NoV, slab.roughness),
                 LayeredSpecularProfileEnvironment(slab, NoV, slab.hazeRoughness), slab.hazeWeight);
#endif
    return color;
}
