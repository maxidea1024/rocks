// 반사에 쓰는 표면의 값을 GBuffer에서 읽는다(Docs/Design/Renderer 37.5o절). RadiaProbeCommon.rsh의 파라미터에서 gbufferB와
// gbufferD를 쓴다. GBuffer가 있는 view(RadiaProbeFlagGBuffer)에서만 부른다.
#pragma once

#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"
#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/SurfaceAttributes.rsh"

struct RadiaReflectionSurface {
    uint shadingModel;
    // clear coat는 coat의 것이다. 추적하는 반사가 쓴다.
    float topRoughness;
    // clear coat는 바닥층의 것이다. 거친 반사가 쓴다.
    float roughness;
    float3 normal;
};

// normal은 GBuffer A의 법선이다.
RadiaReflectionSurface LoadRadiaReflectionSurface(uint2 pixel, float3 normal) {
    const int2 texel = int2(viewRectMin) + int2(pixel);
    const float4 encoded = gbufferB.Load(int3(texel, 0));
    RadiaReflectionSurface surface;
    surface.shadingModel = DecodeGBufferShadingModel(encoded.w);
    surface.topRoughness = encoded.z;
    surface.roughness = encoded.z;
    surface.normal = normal;
    [branch] if (surface.shadingModel == ShadingModelClearCoat && RadiaProbeHas(RadiaProbeFlagCustomData)) {
        const float4 custom = gbufferD.Load(int4(texel, GBufferCustomDataLayer, 0));
        surface.topRoughness = custom.y;
        if (RadiaProbeHas(RadiaProbeFlagClearCoatBottomNormal)) {
            surface.normal = DecodeClearCoatBottomNormal(custom.wz, normal);
        }
    }

    return surface;
}
