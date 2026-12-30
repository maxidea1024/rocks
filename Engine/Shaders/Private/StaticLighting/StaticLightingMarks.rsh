// 화소의 정적 조명 표지다(Docs/Design/Renderer 30.6.10절 RS7e4). GBuffer B 알파의 세 bit
// (Deferred/GBufferShadingModel.rsh)를 셰이딩 값으로 푼다. Forward+는 GBuffer에 쓸 bit를 그대로 넘기므로 두 경로의
// 판단이 같다.
//
// 사용 예:
//   ApplyStaticLightingMarks(shading, gbuffer.staticLightingMarks);                          // Deferred
//   ApplyStaticLightingMarks(shading, StaticLightingPolicyMarks(MaterialPassInstance.flags)); // base pass
#pragma once

#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"
#include "/Engine/Shared/StaticLightingPolicy.h"

void ApplyStaticLightingMarks(inout ShadingParameters shading, uint marks) {
    shading.hasStaticShadowMask = (marks & GBufferStaticLightingBit) != 0u;
    // 라이트맵과 볼륨 정책은 하늘 확산을 base pass에서 더했거나 구운 값에 담았다.
    shading.hasBakedSkyDiffuse = (marks & (GBufferStaticLightingBit | GBufferBaseSkyDiffuseBit)) != 0u;
    shading.hasSingleSampleShadow = (marks & GBufferSingleSampleShadowBit) != 0u;
    // 볼륨 정책의 화소만 이 표지를 갖는다.
    shading.hasVolumeSunShadow = (marks & GBufferBaseSkyDiffuseBit) != 0u;
}

#if defined(STATIC_LIGHTING_POLICY)
// 이 정책의 base pass 화소가 갖는 표지다. instanceFlags는 GPU Scene 인스턴스의 표시 비트다.
uint StaticLightingPolicyMarks(uint instanceFlags) {
    uint marks = 0u;
#if STATIC_LIGHTING_POLICY == STATIC_LIGHTING_POLICY_LIGHTMAP
    marks = GBufferStaticLightingBit;
#elif STATIC_LIGHTING_POLICY == STATIC_LIGHTING_POLICY_VOLUME
    marks = GBufferBaseSkyDiffuseBit;
    if ((instanceFlags & GpuSceneInstanceFlagSingleSampleShadow) != 0u) {
        marks |= GBufferSingleSampleShadowBit;
    }
#endif
    return marks;
}
#endif
