// probe를 놓을 화면의 표면을 읽는다(Docs/Design/Renderer 37.5m절 4). RadiaProbeCommon.rsh의 파라미터에서 sceneDepth,
// gbufferA, gbufferB를 쓴다.
#pragma once

#include "/Engine/Private/Common/DeviceDepth.rsh"
#include "/Engine/Private/Common/SceneDepthPosition.rsh"
#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"
#include "/Engine/Private/Shading/SurfaceAttributes.rsh"

struct RadiaProbeSurface {
    // 하늘과 Unlit 표면은 거짓이다.
    bool valid;
    bool foliage;
    // view 깊이(cm)다.
    float depth;
    float3 position;
    float3 normal;
};

// position에서 카메라를 보는 방향이다. 직교 투영에서는 어디서나 같다.
float3 RadiaTowardCamera(float3 position) {
    return viewToClip[3][3] >= 1.0
               ? -float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z)
               : -position / max(length(position), 1.0e-3);
}

RadiaProbeSurface LoadRadiaProbeSurface(uint2 pixel) {
    const int2 texel = int2(viewRectMin) + int2(pixel);
    const float deviceZ = sceneDepth.Load(int3(texel, 0));
    RadiaProbeSurface surface;
    surface.valid = deviceZ > 0.0;
    surface.foliage = false;
    surface.depth = ConvertFromDeviceZ(max(deviceZ, 1.0e-12));
    surface.position = ScreenToTranslatedWorld(float2(texel) + 0.5, max(deviceZ, 1.0e-12));
    float3 normal = float3(0.0, 0.0, 1.0);
    if (RadiaProbeHas(RadiaProbeFlagGBuffer)) {
        const uint shadingModel = DecodeGBufferShadingModel(gbufferB.Load(int3(texel, 0)).w);
        surface.valid = surface.valid && shadingModel != ShadingModelUnlit;
        surface.foliage = shadingModel == ShadingModelTwoSidedFoliage;
        normal = gbufferA.Load(int3(texel, 0)).xyz * 2.0 - 1.0;
    } else {
        normal = ReconstructNormalFromDepth(sceneDepth, texel, int2(viewRectMin + renderSize) - 1);
    }

    surface.normal = normal / sqrt(max(dot(normal, normal), 1.0e-20));
    return surface;
}
