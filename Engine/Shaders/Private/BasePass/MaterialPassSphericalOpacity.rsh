// 구로 본 불투명도다(Docs/Design/Renderer 53.13절 — UE GetSphericalParticleOpacity). 입자는 입자의 중심과
// 반지름을, 그 밖의 메시는 물체 경계의 중심과 반지름을 쓴다(UE도 머티리얼 미리보기를 위해 물체 값으로 바꾼다).
// MeshPassCommon.rsh가 MaterialPassSupply.rsh(와 장면 공급) 뒤에 include한다.
#pragma once

// 장면 깊이를 읽는 pass는 구 안에 들어온 불투명 표면에서 자르고, 그림자 깊이 pass는 구 전체의 거리를 쓰며
// near 평면 fade를 하지 않는다. density는 반지름과 무관한 값이다.
float MaterialPassSphericalOpacityOf(float3 translatedPosition, float3 center, float sphereRadius, float2 svPosition,
                                     float viewDepth, float density) {
    const float radius = max(sphereRadius, 0.000001);
    const float centerDistance = length(translatedPosition - center);
    const float hemisphere = sqrt(max(radius * radius - centerDistance * centerDistance, 0.0));
    float through = hemisphere * 2.0;
#if MATERIAL_SUPPLY_SCENE
    const float sceneDepth = MaterialPassSceneDepthAtUv(svPosition * invBufferSize);
    through = min(sceneDepth, viewDepth + hemisphere) - (viewDepth - hemisphere);
#endif
    const float relative = centerDistance / radius;
    float opacity = saturate(1.0 - exp2(-(density / radius) * (1.0 - relative) * through));
#if !MATERIAL_PASS_SHADOW_DEPTH
    opacity *= saturate((viewDepth - radius - nearPlane) / radius);
#endif
    return relative < 1.0 ? opacity : 0.0;
}

// 물체 경계의 구다. 입자가 아닌 메시 pass의 문맥 값 SphericalParticleOpacity가 부른다.
float MaterialPassSphericalObjectOpacityAt(MaterialInputs inputs, float density) {
    const float3 center = (MaterialPassInstance.positionHigh - cameraPositionHigh) +
                          (MaterialPassRelativeBoundsCenter() - cameraPositionLow);
    return MaterialPassSphericalOpacityOf(inputs.translatedWorldPositionNoShaderOffsets, center,
                                          MaterialPassWorldSphereRadius(), inputs.svPosition.xy,
                                          inputs.screenPosition.w, density);
}

#define MaterialPassSphericalObjectOpacity(c, a0) MaterialPassSphericalObjectOpacityAt((c), (a0))
