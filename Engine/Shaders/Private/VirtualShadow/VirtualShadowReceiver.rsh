// 화면의 화소가 가상 그림자의 광원을 받는지 정한다(Docs/Design/VirtualShadows 3.4절). 페이지를 요청하는 셰이더와 화면
// 마스크를 만드는 셰이더(6.1절)가 같은 판정을 쓴다. 한쪽만 바꾸면 요청하지 않은 페이지를 읽는다.
//
// include하기 전에 광원 데이터 버퍼의 이름을 VIRTUAL_SHADOW_LIGHT_DATA로 정해야 한다.
#pragma once

#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"
#include "/Engine/Private/Lighting/ForwardLightData.rsh"
#include "/Engine/Private/Shading/SurfaceAttributes.rsh"

// 광원 데이터에서 판정에 쓰는 값이다.
struct VirtualShadowLight {
    // 첫 맵 번호 + 1이다. 0이면 가상 그림자를 쓰지 않는다.
    uint map;
    uint kind;
    bool transmission;
    float3 position;
    float invRadius;
    // 빛이 오는 쪽이다. spot과 rect는 비추는 방향의 반대다.
    float3 direction;
    float cosOuterCone;
    // 광원의 면이 중심에서 뻗는 거리(cm)의 상한이다. 방향광은 각반지름의 sin이다.
    float extent;
};

struct VirtualShadowReceiver {
    // 카메라에서 잰 위치(cm)다.
    float3 position;
    float3 normal;
    // GBuffer B의 w다.
    float packedModel;
};

VirtualShadowLight LoadVirtualShadowLight(uint lightIndex) {
    const uint base = lightIndex * ForwardLightFloat4Count;
    const float4 d0 = VIRTUAL_SHADOW_LIGHT_DATA[base];
    const float4 d2 = VIRTUAL_SHADOW_LIGHT_DATA[base + 2u];
    const float4 d3 = VIRTUAL_SHADOW_LIGHT_DATA[base + 3u];
    const uint kindAndChannels = ForwardLightInteger(d2.w);
    const uint channels = kindAndChannels / ForwardLightChannelScale;
    VirtualShadowLight light;
    light.map = (channels & ForwardPrimitiveLightingChannels) != 0u
                    ? ForwardLightVirtualShadow(VIRTUAL_SHADOW_LIGHT_DATA[base + 6u].y)
                    : 0u;
    light.kind = kindAndChannels % ForwardLightChannelScale;
    light.transmission =
        (ForwardLightInteger(VIRTUAL_SHADOW_LIGHT_DATA[base + 5u].z) & ForwardLightFlagTransmission) != 0u;
    light.position = d0.xyz;
    light.invRadius = d0.w;
    light.direction = d2.xyz;
    light.cosOuterCone = d3.x;
    light.extent = d3.z + d3.w + VIRTUAL_SHADOW_LIGHT_DATA[base + 4u].w;
    return light;
}

// 빛이 표면을 지나와서, 막은 물체까지의 거리를 두께로 읽는 화소인가다(6.4절).
bool IsVirtualShadowTransmissive(VirtualShadowLight light, float packedModel) {
    const uint model = DecodeGBufferShadingModel(packedModel);
    return ShadingModelUsesSubsurfaceShadow(model) ||
           (model == ShadingModelSubsurfaceProfile && light.transmission);
}

// 빛을 등지면 검은 화소인가다. 법선 하나로 비추고 투과가 없는 모델만이다. ClearCoat는 아래층의 법선이 따로 있고, 여러
// 겹 화소는 겹마다 법선이 다르고, Toon은 등진 면에도 색을 준다.
bool VirtualShadowBackSideIsBlack(VirtualShadowLight light, float packedModel) {
    const uint model = DecodeGBufferShadingModel(packedModel);
    return !IsGBufferLayeredPixel(packedModel) &&
           (model == ShadingModelDefaultLit || model == ShadingModelCloth ||
            (model == ShadingModelSubsurfaceProfile && !light.transmission));
}

// 화소가 이 광원의 빛을 받는가다. 거짓이면 그림자를 요청하지도 읽지도 않는다.
bool ReceivesVirtualShadow(VirtualShadowLight light, VirtualShadowReceiver receiver) {
    float3 toLight = light.direction;
    bool reaches = true;
    if (light.kind != ForwardLightKindDirectional) {
        toLight = light.position - receiver.position;
        const float distanceSqr = dot(toLight, toLight);
        reaches = distanceSqr * light.invRadius * light.invRadius < 1.0;
        const float along = dot(toLight, light.direction);
        if (light.kind == ForwardLightKindSpot) {
            reaches = reaches && along > light.cosOuterCone * sqrt(distanceSqr);
        } else if (light.kind == ForwardLightKindRect) {
            reaches = reaches && along >= 0.0;
        }
    }

    // 광원의 면 가운데 가장 높은 점까지 지평선 아래면 등진 것이다.
    const bool faces = dot(receiver.normal, toLight) + light.extent > 0.0;
    return reaches && (faces || !VirtualShadowBackSideIsBlack(light, receiver.packedModel));
}
