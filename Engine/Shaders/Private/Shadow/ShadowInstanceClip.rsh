// 그림자 메시 pass의 정점 셰이더가 거리 밖 인스턴스를 버리는 함수다(Docs/Design/Renderer 55.5절). 화면 pass의 짝은
// Scene/InstanceViewDistance.rsh다. GPU Scene 읽기를 include하므로 메시 pass 파라미터가 있는 타입만 쓴다(Polyte 그림자는
// ShadowDepthCommon.rsh만 include한다).
//
// 카메라 배열과 수는 기본으로 ShadowDepth 상수에서 읽는다. 다른 상수를 쓰는 pass는 include하기 전에
// SHADOW_CULL_CAMERAS와 SHADOW_CULL_CAMERA_COUNT를 정한다(TranslucentShadowDepth.rsf).
//
// 사용 예(VS):
//   varyings.position = ShadowDepthInstanceClip(instance, VertexInputDrawLimits(instance), clip);
#pragma once

#if !defined(SHADOW_CULL_CAMERAS)
#include "/Engine/Generated/RendererShaders/ShadowDepthConstants.rsh"
#define SHADOW_CULL_CAMERAS shadowCullCameras
#define SHADOW_CULL_CAMERA_COUNT shadowLinearDepth.z
#endif
#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Private/Scene/InstanceDrawDistance.rsh"

// 카메라 배열의 칸 수다(C++ MaxShadowCullCameras와 같다).
static const uint ShadowCullCameraLimit = 4u;

// 그리기 거리 밖의 인스턴스를 clip 공간 밖으로 보낸다(Renderer 55.5절). 그림자를 보는 카메라 가운데 하나에서라도 거리
// 안이면 그린다. 카메라 수가 0이면 버리지 않는다.
float4 ShadowDepthInstanceClip(GpuSceneInstance instance, float4 limits, float4 clip) {
    const uint cameraCount = (uint)SHADOW_CULL_CAMERA_COUNT;
    float4 position = clip;
    if (cameraCount != 0u && InstanceHasDrawDistance(limits)) {
        const float3 center = GpuSceneTranslatedWorldPosition(instance, instance.localBoundsCenter);
        bool shown = false;
        [unroll] for (uint camera = 0u; camera < ShadowCullCameraLimit; ++camera) {
            const float3 offset = center - SHADOW_CULL_CAMERAS[camera].xyz;
            shown = shown || (camera < cameraCount && InstanceInDrawDistance(limits, dot(offset, offset)));
        }

        position = shown ? clip : InstanceHiddenClipPosition;
    }

    return position;
}
