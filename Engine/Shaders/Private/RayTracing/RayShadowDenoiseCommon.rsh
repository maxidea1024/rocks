// 광선 추적 그림자의 잡음을 없애는 CS들이 함께 쓰는 값이다(Docs/Design/RayScene 7.5절 — UE ScreenSpaceDenoise의
// SSDSignalFramework.ush, SSDSignalAccumulator.ush, SSDCommon.ush). View 상수와 rayShadowLightData를 읽는다.
#pragma once

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Private/RayTracing/RayShadowLightData.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 픽셀 반경에서 3 × 3 이웃의 가장 먼 픽셀까지의 거리다(2√2).
static const float RayShadowPixelReach = 2.8284271;
// 길이가 있는 광원의 흐림 크기는 길이의 이 비율보다 작지 않다(RYD43).
static const float RayShadowCapsuleShare = 0.25;
static const float RayShadowMinLightDistance = 0.001;
// 허용 거리의 아래 한계(cm)다.
static const float RayShadowMinTolerance = 0.01;
static const float RayShadowPlaneScale = 6.0;
// 평면을 따라 잰 거리에 곱해 거친 법선을 봐준다.
static const float RayShadowNormalForgiveness = -0.25;

// ---- 표면 텍스처(RayShadowSurfaceFormat) ----

// 화면의 표면 하나다. depth가 0이면 표면이 없다.
struct RayShadowSurface {
    float depth;
    float3 normal;
    bool profile;
};

// 정수 23 bit라 float에 그대로 담긴다.
float2 PackRayShadowSurface(float depth, float3 normal, bool profile) {
    const float levels = float(RayShadowNormalLevels - 1u);
    const uint2 code = uint2(saturate(EncodeOctahedral(normal) * 0.5 + 0.5) * levels + 0.5);
    const uint packed =
        code.x + code.y * RayShadowNormalLevels + (profile ? RayShadowNormalLevels * RayShadowNormalLevels : 0u);
    return float2(depth, float(packed));
}

RayShadowSurface UnpackRayShadowSurface(float2 stored) {
    const uint packed = uint(stored.y);
    const uint2 code = uint2(packed % RayShadowNormalLevels, (packed / RayShadowNormalLevels) % RayShadowNormalLevels);
    RayShadowSurface surface;
    surface.depth = stored.x;
    surface.normal = DecodeOctahedral(float2(code) * (2.0 / float(RayShadowNormalLevels - 1u)) - 1.0);
    surface.profile = packed >= RayShadowNormalLevels * RayShadowNormalLevels;
    return surface;
}

// 화면 UV와 view 깊이에서 그 프레임의 카메라에 상대적인 world 위치(cm)다.
float3 RayShadowPositionAt(float2 uv, float depth, float4x4 projection, float4x4 worldToView) {
    const float2 screen = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    const float w = depth * projection[2][3] + projection[3][3];
    const float2 across = (screen * w - depth * float2(projection[2][0], projection[2][1]) -
                           float2(projection[3][0], projection[3][1])) /
                          float2(projection[0][0], projection[1][1]);
    // 회전만 있는 행렬이라 view 축은 열이다.
    const float3x3 axes = (float3x3)worldToView;
    return mul(axes, float3(across, depth));
}

// 픽셀 하나의 반경(cm)이다(UE GetDepthPixelRadiusForProjectionType).
float RayShadowPixelRadius(float depth) {
    const bool orthographic = viewToClip[3][3] >= 1.0;
    return (orthographic ? 1.0 : depth) / (viewToClip[0][0] * renderSize.x);
}

// ---- 신호(RayShadowSignalFormat) ----

// 모은 값이다. seen과 transmission은 count를 곱한 합이다.
struct RayShadowSignal {
    float seen;
    float count;
    float transmission;
};

RayShadowSignal MakeRayShadowSignal(float seen, float count, float transmission) {
    RayShadowSignal signal;
    signal.seen = seen;
    signal.count = count;
    signal.transmission = transmission;
    return signal;
}

RayShadowSignal AddRayShadowSignal(RayShadowSignal sum, RayShadowSignal value, float weight) {
    return MakeRayShadowSignal(sum.seen + value.seen * weight, sum.count + value.count * weight,
                               sum.transmission + value.transmission * weight);
}

RayShadowSignal ScaleRayShadowSignal(RayShadowSignal signal, float scale) {
    return MakeRayShadowSignal(signal.seen * scale, signal.count * scale, signal.transmission * scale);
}

RayShadowSignal DecodeRayShadowSignal(float4 stored) {
    return MakeRayShadowSignal(stored.x * stored.y, stored.y, stored.w * stored.y);
}

// 표본 수를 1로 맞춘 값이다. 값이 없으면 0이다.
RayShadowSignal DecodeRayShadowUnitSignal(float4 stored) {
    const float count = stored.y > 0.0 ? 1.0 : 0.0;
    return MakeRayShadowSignal(stored.x * count, count, stored.w * count);
}

float4 EncodeRayShadowSignal(RayShadowSignal signal, float blurRadius) {
    const float scale = signal.count > 0.0 ? 1.0 / signal.count : 0.0;
    return float4(signal.seen * scale, signal.count, blurRadius, signal.transmission * scale);
}

// ---- 광원 ----

// 그림자를 번지게 하는 광원의 크기(cm)다. 방향광은 각지름의 반의 sin이다.
float RayShadowLightSize(RayShadowLight light) {
    if (light.kind == ForwardLightKindDirectional) {
        return light.sourceRadius;
    }

    return light.kind == ForwardLightKindRect ? min(light.sourceRadius, light.sourceLength)
                                              : max(light.sourceRadius, light.sourceLength * RayShadowCapsuleShare);
}

// 표면에서 distanceAlong만큼 떨어진 물체의 그림자가 번지는 반경(cm)이다(UE ComputeLightSampleWorldBluringRadius).
float RayShadowBlurRadius(RayShadowLight light, float3 position, float distanceAlong) {
    const float size = RayShadowLightSize(light);
    if (light.kind == ForwardLightKindDirectional) {
        const float sine = min(size, 0.999);
        return sine * rsqrt(1.0 - sine * sine) * distanceAlong;
    }

    return size * distanceAlong /
           max(length(light.position - position) - distanceAlong, RayShadowMinLightDistance);
}

// ---- 이웃의 무게 ----

// 무게를 정하는 표면이다.
struct RayShadowPoint {
    float3 position;
    float3 normal;
    bool profile;
};

RayShadowPoint MakeRayShadowPoint(RayShadowSurface surface, float3 position) {
    RayShadowPoint result;
    result.position = position;
    result.normal = surface.normal;
    result.profile = surface.profile;
    return result;
}

// neighbor의 값을 reference에 섞을 무게(0–1)다. tolerance는 허용 거리(cm)다. 두 위치는 같은 프레임의 공간에 있어야 한다.
// lightOffset은 광원의 위치에 더해 그 공간으로 옮기는 값이다.
float RayShadowNeighborWeight(RayShadowPoint reference, RayShadowPoint neighbor, RayShadowLight light,
                              float3 lightOffset, float tolerance) {
    const float inverse = 1.0 / max(tolerance, RayShadowMinTolerance);
    const float3 toReference = reference.position - neighbor.position;
    const float3 toLight = light.kind == ForwardLightKindDirectional
                               ? light.direction
                               : normalize(light.position + lightOffset - neighbor.position);
    const float3 across = toReference - toLight * dot(toLight, toReference);
    const float acrossWeight = saturate(1.0 - dot(across, across) * inverse * inverse);

    const float planeDistance = dot(reference.normal, toReference);
    const float alongPlane = length(toReference - planeDistance * reference.normal);
    const float size = RayShadowLightSize(light);
    const float error = alongPlane * (reference.profile && size > 0.0 ? size : RayShadowNormalForgiveness);
    const float planeWeight = saturate(1.0 - RayShadowPlaneScale * (abs(planeDistance) + error) * inverse);

    const float facing = max(dot(reference.normal, neighbor.normal), 0.0);
    return acrossWeight * planeWeight * (facing * facing) * (facing * facing);
}
