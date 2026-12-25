// 반사 광선을 추적하는 CS들이 함께 쓰는 것이다(Docs/Design/Renderer 37.5o절 5.3).
#pragma once

#include "/Engine/Private/Common/DeviceDepth.rsh"
#include "/Engine/Private/Common/SceneDepthPosition.rsh"
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"

struct RadiaReflectionRay {
    // 쏘지 않는 texel은 거짓이다.
    bool valid;
    uint2 pixel;
    // view 깊이(cm)와, 카메라에 상대적인 world(cm)다.
    float depth;
    float3 position;
    float3 direction;
    // 라디안이다. 거울은 0이다.
    float coneAngle;
};

float3 RadiaReflectionPosition(uint2 pixel, float depth) {
    return ScreenToTranslatedWorld(viewRectMin + float2(pixel) + 0.5, ConvertToDeviceZ(max(depth, 1.0e-3)));
}

// pixel은 이 texel이 쏘는 픽셀이다.
RadiaReflectionRay LoadRadiaReflectionRay(uint2 texel, uint2 pixel) {
    const float4 stored = radiaReflectionRays.Load(int3(int2(texel), 0));
    RadiaReflectionRay ray;
    ray.pixel = pixel;
    ray.depth = radiaReflectionRayDepth.Load(int3(int2(texel), 0));
    ray.valid = ray.depth > 0.0;
    ray.position = RadiaReflectionPosition(pixel, ray.depth);
    // half로 담겨 길이가 조금 다르다.
    ray.direction = stored.xyz / sqrt(max(dot(stored.xyz, stored.xyz), 1.0e-8));
    ray.coneAngle = stored.w;
    return ray;
}

// 광선 하나가 이웃을 모두 덮지 않게 밝기를 자른다. 색은 지킨다.
float3 LimitRadiaReflection(float3 radiance) {
    const float brightest = max(radiance.x, max(radiance.y, radiance.z));
    return radiance * min(RadiaProbeRoot.probeField.w / max(brightest, 1.0e-6), 1.0);
}
