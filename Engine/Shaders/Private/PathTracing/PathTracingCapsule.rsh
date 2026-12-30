// 한 점에서 본 캡슐 광원이다(Docs/Design/RayScene 10.6절 — UE PathTracingCapsuleLight.ush, CapsuleLightSampling.ush). 캡슐을
// 감싼 구면 사각형과 원뿔 가운데 입체각이 작은 쪽을 고르게 고르고, 캡슐과 만나지 않은 방향은 닿지 않은 것이다. CPU 짝은
// IgnisCore BakeCapsuleLight다.
//
// 사용 예:
//   const PathCapsule capsule = MakePathCapsule(toCenter, axis, radius, length);
//   const float3 direction = SamplePathCapsule(capsule, random);
//   float reach = 0.0;
//   if (HitPathCapsule(capsule, direction, reach)) {
//       ... capsule.radiance, PathCapsuleInversePdf(capsule, direction) ...
//   }
#pragma once

#include "/Engine/Private/Math/MathConstants.rsh"
#include "/Engine/Private/Math/SphericalRect.rsh"
#include "/Engine/Private/RayTracing/RayShadowSampling.rsh"

// 넓이 0으로 나누지 않게 하는 가장 작은 반지름(cm)과, 보는 점이 광원 안에 들지 않게 반지름을 자르는 비(제곱)다.
static const float PathCapsuleMinRadius = 0.01;
static const float PathLightInsideClamp = 0.99;

struct PathCapsule {
    // 보는 점에서 중심까지의 벡터(cm)와 축이다.
    float3 center;
    float3 axis;
    float halfLength;
    float radiusSquared;
    // 광도 1의 면의 밝기다.
    float radiance;
    // 참이면 경계가 원뿔(축, 반각의 sin²)이고 아니면 사각형이다.
    bool usesCone;
    float3 coneAxis;
    float coneSinSquared;
    SphericalRect rect;
};

float PathConeSolidAngle(float sinSquared) {
    return TwoPi * RayShadowConeHeight(sinSquared);
}

// 캡슐의 한쪽 끝(부호 side)에서 경계 사각형이 더 나가야 하는 길이다.
float PathCapsuleExtension(PathCapsule capsule, float radius, float side) {
    const float3 end = capsule.center + capsule.axis * (capsule.halfLength * side);
    const float inverseDistance = rsqrt(max(dot(end, end), 1.0e-12));
    const float sphereSine = saturate(radius * inverseDistance);
    const float sphereCosine = sqrt(max(1.0 - sphereSine * sphereSine, 0.0));
    const float axisCosine = clamp(-dot(capsule.axis, end) * inverseDistance, -1.0, 1.0) * side;
    const float axisSine = sqrt(max(1.0 - axisCosine * axisCosine, 0.0));
    return radius / (axisSine * sphereCosine + axisCosine * sphereSine);
}

void BoundPathCapsuleByCone(inout PathCapsule capsule, float3 axis, float sinSquared) {
    capsule.usesCone = true;
    capsule.coneAxis = normalize(axis);
    capsule.coneSinSquared = sinSquared;
}

void BoundPathCapsule(inout PathCapsule capsule) {
    const float radius = sqrt(capsule.radiusSquared);
    const float along = dot(capsule.axis, capsule.center);
    const float3 toAxis = capsule.center - capsule.axis * along;
    const float axisDistanceSquared = dot(toAxis, toAxis);
    if (axisDistanceSquared <= capsule.radiusSquared) {
        // 무한 원기둥 안이면 한쪽 끝의 구만 보인다.
        const float3 cap = capsule.center - capsule.axis * (capsule.halfLength * (along < 0.0 ? -1.0 : 1.0));
        BoundPathCapsuleByCone(capsule, cap, saturate(capsule.radiusSquared / dot(cap, cap)));
    } else {
        const float3 axisZ = -toAxis * rsqrt(axisDistanceSquared);
        const float width = radius / sqrt(1.0 - capsule.radiusSquared / axisDistanceSquared);
        const float before = PathCapsuleExtension(capsule, radius, -1.0);
        const float after = PathCapsuleExtension(capsule, radius, 1.0);
        const float3 center = capsule.center + capsule.axis * (0.5 * (after - before));
        const float extent = capsule.halfLength + 0.5 * (before + after);
        capsule.rect =
            MakeSphericalRect(center, cross(capsule.axis, axisZ), capsule.axis, axisZ, float2(width, extent));
        // 사각형의 두 끝을 잇는 호를 지름으로 하는 원뿔이다.
        const float3 first = normalize(center - capsule.axis * extent);
        const float3 last = normalize(center + capsule.axis * extent);
        const float sinSquared = saturate(0.25 * dot(first - last, first - last));
        if (PathConeSolidAngle(sinSquared) < capsule.rect.solidAngle) {
            BoundPathCapsuleByCone(capsule, first + last, sinSquared);
        }
    }
}

// 인자는 cm다. 반지름과 길이는 광원의 sourceRadius와 sourceLength다.
PathCapsule MakePathCapsule(float3 center, float3 axis, float radius, float length) {
    PathCapsule capsule = (PathCapsule)0;
    capsule.center = center;
    capsule.axis = axis;
    capsule.halfLength = 0.5 * length;
    const float3 nearest = center - axis * clamp(dot(axis, center), -capsule.halfLength, capsule.halfLength);
    const float clamped = max(min(sqrt(PathLightInsideClamp * dot(nearest, nearest)), radius), PathCapsuleMinRadius);
    capsule.radiusSquared = clamped * clamped;
    // 안쪽으로 들어가면 넓이도 줄지만 밝기가 끝없이 커지지 않게 한다.
    const float lit = max(clamped, 0.5 * min(length, radius));
    capsule.radiance = InversePi / (lit * (lit + capsule.halfLength));
    BoundPathCapsule(capsule);
    return capsule;
}

float3 SamplePathCapsule(PathCapsule capsule, float2 random) {
    float3 direction = float3(0.0, 0.0, 1.0);
    if (capsule.usesCone) {
        float oneMinusCosine;
        direction = SampleRayShadowCone(capsule.coneAxis, capsule.coneSinSquared, random, oneMinusCosine);
    } else {
        direction = normalize(SampleSphericalRect(capsule.rect, random));
    }

    return direction;
}

// 고르기와 맞히기가 이 판정을 함께 써야 두 추정이 같은 값으로 모인다. reach는 앞면까지의 거리다.
bool HitPathCapsule(PathCapsule capsule, float3 direction, out float reach) {
    const float along = dot(direction, capsule.axis);
    const float across = 1.0 - along * along;
    // 광선이 축과 나란하면 가까운 쪽 끝이다.
    float offset = dot(capsule.center, capsule.axis) > 0.0 ? -capsule.halfLength : capsule.halfLength;
    if (across > 1.0e-7) {
        offset = clamp(dot(capsule.center, direction * along - capsule.axis) / across, -capsule.halfLength,
                       capsule.halfLength);
    }

    const float3 sphere = capsule.center + capsule.axis * offset;
    const float forward = dot(direction, sphere);
    const float3 miss = cross(direction, sphere);
    const float insideSquared = capsule.radiusSquared - dot(miss, miss);
    reach = max(forward - sqrt(max(insideSquared, 0.0)), 0.0);
    return forward > 0.0 && insideSquared >= 0.0;
}

float PathCapsuleInversePdf(PathCapsule capsule, float3 direction) {
    float inverse = PathConeSolidAngle(capsule.coneSinSquared);
    if (!capsule.usesCone) {
        const float distance = capsule.rect.depth / dot(direction, capsule.rect.axisZ);
        inverse = SphericalRectInversePdf(capsule.rect, direction, distance * distance);
    }

    return inverse;
}
