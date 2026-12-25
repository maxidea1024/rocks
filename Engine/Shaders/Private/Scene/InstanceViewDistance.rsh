// 화면 pass의 정점 셰이더가 거리 밖 인스턴스를 버리는 함수다(Docs/Design/Renderer 55.5절). View 상수를 읽는다. 그림자
// pass는 Shadow/ShadowInstanceClip.rsh의 것을 쓴다.
//
// 사용 예(VS):
//   varyings.position = InstanceClipInView(instance, VertexInputDrawLimits(instance), clip);
#pragma once

#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Private/Scene/InstanceDrawDistance.rsh"

// 인스턴스가 거리 밖이면 clip 공간 밖의 점, 아니면 clip이다. 직교 view는 거리로 버리지 않는다.
float4 InstanceClipInView(GpuSceneInstance instance, float4 limits, float4 clip) {
    precise float4 position = clip;
    if (InstanceHasDrawDistance(limits) && viewToClip._44 < 1.0) {
        const float3 center = GpuSceneTranslatedWorldPosition(instance, instance.localBoundsCenter);
        position = InstanceInDrawDistance(limits, dot(center, center)) ? clip : InstanceHiddenClipPosition;
    }

    return position;
}
