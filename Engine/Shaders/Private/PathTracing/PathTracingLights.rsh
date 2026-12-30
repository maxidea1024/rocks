// 경로 추적이 광원의 면에서 방향을 고르고, 주어진 방향에 광원이 있는지 보는 함수다(Docs/Design/RayScene 10.5·10.6절, UE
// PathTracingLightSampling.ush와 Light/의 광원들). 광원 데이터와 감쇠, IES, light function은 Raster의 직접광과 같은 것을
// 읽는다. CPU 짝은 IgnisCore BakeLightEmitter다.
//
// include하기 전에 Lighting/DirectLighting.rsh를 include해야 한다. 위치는 카메라에 상대적인 world(cm)이고 밝기는 노출을
// 곱하지 않은 값이다.
//
// 사용 예:
//   const float estimate = EstimatePathLight(light, position, normal, transmits);
//   const PathLightRay picked = SamplePathLight(light, position, random);
//   const PathLightRay met = HitPathLight(light, position, direction);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/PathTracing/PathTracingCapsule.rsh"

// 이보다 작은 입체각은 크기가 없는 광원으로 본다. 방향의 반올림 오차가 광원의 크기와 비슷해져 튕긴 광선으로는 맞힐 수 없다.
static const float PathLightMinSolidAngle = 1.0e-9;
// 이보다 작은 구는 입체각이 약분된 식(1 ÷ 거리²)을 쓴다(UE PointLight_SampleLight).
static const float PathLightSmallSphere = 0.001;
// 사각 광원의 텍스처를 가장 촘촘한 mip에서 읽는 level이다.
static const float PathLightFinestLevel = -32.0;

// 광원의 면으로 가는 광선 하나다. 광원의 색은 곱했고 IES, light function, 대기는 곱하지 않았다(PathLightTint).
struct PathLightRay {
    bool valid;
    float3 direction;
    // 면까지의 거리(cm)다.
    float reach;
    float3 radiance;
    // 0이면 크기가 없는 광원이다. 그때는 radianceOverPdf만 뜻이 있다.
    float pdf;
    float3 radianceOverPdf;
};

PathLightRay NoPathLightRay() {
    PathLightRay result = (PathLightRay)0;
    result.direction = float3(0.0, 0.0, 1.0);
    return result;
}

// value는 색 1인 면의 밝기다.
PathLightRay MakePathLightRay(float3 color, float3 direction, float reach, float value, float inversePdf) {
    PathLightRay result;
    result.valid = true;
    result.direction = direction;
    result.reach = reach;
    result.radiance = color * value;
    result.pdf = inversePdf > PathLightMinSolidAngle ? 1.0 / inversePdf : 0.0;
    result.radianceOverPdf = result.radiance * inversePdf;
    return result;
}

// local 광원의 색에 거리 감쇠의 창과 스폿을 곱한다. 거리²에 반비례하지 않는 감쇠는 면의 밝기가 그만큼 커진 것으로 본다.
float3 PathLocalLightColor(ForwardLight light, float3 toLight) {
    const float distanceSquared = dot(toLight, toLight);
    const float mask = ForwardLocalLightMask(light, toLight * rsqrt(distanceSquared), distanceSquared);
    return light.color * (mask * (light.falloffExponent == 0.0 ? 1.0 : distanceSquared));
}

// 국소 광원의 중심에서 가장 먼 면까지의 거리를 넘지 않는 크기(cm)다.
float PathLightSize(ForwardLight light) {
    return light.sourceRadius + light.sourceLength;
}

RectLightRect PathLightRect(ForwardLight light, float3 toLight) {
    return MakeRectLightRect(toLight, light.direction, light.tangent, light.sourceRadius, light.sourceLength,
                             light.rectBarnCosAngle, light.rectBarnLength, light.rectAtlasUv, light.rectAtlasMaxMip);
}

// 이 자리에 줄 빛의 어림이다. 광원을 고르는 비율이 된다. 표면의 뒤에만 있는 광원은 0이다.
float EstimatePathLight(ForwardLight light, float3 position, float3 normal, bool transmits) {
    float estimate = 0.0;
    float height = 0.0;
    if ((light.channels & ForwardPrimitiveLightingChannels) == 0u) {
        return estimate;
    }

    if (light.kind == ForwardLightKindDirectional) {
        estimate = Luminance(light.color);
        height = dot(normal, light.direction) + light.sourceRadius;
    } else {
        const float3 toLight = light.position - position;
        const float distanceSquared = max(dot(toLight, toLight), 1.0e-6);
        estimate = Luminance(PathLocalLightColor(light, toLight)) / distanceSquared;
        height = dot(normal, toLight);
        if (light.kind == ForwardLightKindRect) {
            const float facing = saturate(dot(light.direction, toLight) * rsqrt(distanceSquared));
            estimate *= facing * 4.0 * light.sourceRadius * light.sourceLength;
            height += light.sourceRadius + light.sourceLength;
        } else {
            height += light.sourceRadius + 0.5 * light.sourceLength;
        }
    }

    return transmits || height > 0.0 ? estimate : 0.0;
}

float PathSphereRadiusSquared(ForwardLight light, float distanceSquared) {
    return min(PathLightInsideClamp * distanceSquared, light.sourceRadius * light.sourceRadius);
}

PathLightRay SamplePathSphere(ForwardLight light, float3 toLight, float2 random) {
    const float distanceSquared = dot(toLight, toLight);
    const float radiusSquared = PathSphereRadiusSquared(light, distanceSquared);
    const float sinSquared = radiusSquared / distanceSquared;
    const float distance = sqrt(distanceSquared);
    float oneMinusCosine;
    const float3 direction = SampleRayShadowCone(toLight / distance, sinSquared, random, oneMinusCosine);
    const float sideSquared = oneMinusCosine * (2.0 - oneMinusCosine);
    const float reach = distance * (1.0 - oneMinusCosine - sqrt(max(sinSquared - sideSquared, 0.0)));
    const float3 color = PathLocalLightColor(light, toLight);
    PathLightRay result = MakePathLightRay(color, direction, reach, InversePi / max(radiusSquared, 1.0e-20),
                                           PathConeSolidAngle(sinSquared));
    if (sinSquared < PathLightSmallSphere) {
        result.radianceOverPdf = color / distanceSquared;
    }

    return result;
}

PathLightRay HitPathSphere(ForwardLight light, float3 toLight, float3 direction) {
    const float distanceSquared = dot(toLight, toLight);
    const float radiusSquared = PathSphereRadiusSquared(light, distanceSquared);
    const float forward = dot(direction, toLight);
    const float3 miss = cross(direction, toLight);
    const float insideSquared = radiusSquared - dot(miss, miss);
    PathLightRay result = NoPathLightRay();
    if (forward > 0.0 && insideSquared > 0.0) {
        result = MakePathLightRay(PathLocalLightColor(light, toLight), direction, forward - sqrt(insideSquared),
                                  InversePi / radiusSquared, PathConeSolidAngle(radiusSquared / distanceSquared));
    }

    return result;
}

// 사각형 위의 점(보는 점 기준)으로 가는 광선이다.
PathLightRay PathRectRayTo(ForwardLight light, float3 toLight, RectLightRect rect, SphericalRect shape,
                            float3 toPoint) {
    const float distanceSquared = dot(toPoint, toPoint);
    const float reach = sqrt(distanceSquared);
    const float3 direction = toPoint / reach;
    const float2 inRect = float2(dot(rect.axisX, toPoint - rect.origin), dot(rect.axisY, toPoint - rect.origin));
    const float2 uv = (inRect + rect.offset) / max(1.0e-4, rect.fullExtent) * float2(0.5, -0.5) + 0.5;
    const float3 color = PathLocalLightColor(light, toLight) * SampleRectLightAtlas(rect, uv, PathLightFinestLevel);
    return MakePathLightRay(color, direction, reach, 1.0, SphericalRectInversePdf(shape, direction, distanceSquared));
}

SphericalRect PathRectShape(RectLightRect rect) {
    return MakeSphericalRect(rect.origin, rect.axisX, rect.axisY, rect.axisZ, rect.extent);
}

PathLightRay SamplePathRect(ForwardLight light, float3 toLight, float2 random) {
    const RectLightRect rect = PathLightRect(light, toLight);
    PathLightRay result = NoPathLightRay();
    if (RectLightVisible(rect)) {
        const SphericalRect shape = PathRectShape(rect);
        result = PathRectRayTo(light, toLight, rect, shape, SampleSphericalRect(shape, random));
    }

    return result;
}

PathLightRay HitPathRect(ForwardLight light, float3 toLight, float3 direction) {
    const RectLightRect rect = PathLightRect(light, toLight);
    const float facing = dot(direction, rect.axisZ);
    PathLightRay result = NoPathLightRay();
    if (RectLightVisible(rect) && facing > 0.0) {
        const float3 toPoint = direction * (dot(rect.axisZ, rect.origin) / facing);
        const float3 offset = toPoint - rect.origin;
        if (abs(dot(rect.axisX, offset)) <= rect.extent.x && abs(dot(rect.axisY, offset)) <= rect.extent.y) {
            result = PathRectRayTo(light, toLight, rect, PathRectShape(rect), toPoint);
        }
    }

    return result;
}

PathLightRay PathCapsuleRay(ForwardLight light, float3 toLight, PathCapsule capsule, float3 direction) {
    PathLightRay result = NoPathLightRay();
    float reach = 0.0;
    if (HitPathCapsule(capsule, direction, reach)) {
        result = MakePathLightRay(PathLocalLightColor(light, toLight), direction, reach, capsule.radiance,
                                  PathCapsuleInversePdf(capsule, direction));
    }

    return result;
}

PathCapsule PathLightCapsule(ForwardLight light, float3 toLight) {
    return MakePathCapsule(toLight, light.tangent, light.sourceRadius, light.sourceLength);
}

// 방향광의 밝기는 조도 ÷ 원뿔의 입체각이다. 그래서 각지름이 바뀌어도 조도는 그대로다.
PathLightRay PathDirectionalRay(ForwardLight light, float3 direction) {
    const float solidAngle = PathConeSolidAngle(Pow2(saturate(light.sourceRadius)));
    PathLightRay result = MakePathLightRay(light.color, direction, PathTracingRoot.pathTracingScale.z,
                                           1.0 / max(solidAngle, 1.0e-20), solidAngle);
    result.radianceOverPdf = light.color;
    return result;
}

// 광원의 면에서 방향 하나를 고른다. 면에 닿지 않는 방향이면 valid가 거짓이고, 그 표본의 빛은 0이다.
PathLightRay SamplePathLight(ForwardLight light, float3 position, float2 random) {
    const float3 toLight = light.position - position;
    PathLightRay result = NoPathLightRay();
    if (light.kind == ForwardLightKindDirectional) {
        float oneMinusCosine;
        result = PathDirectionalRay(light, SampleRayShadowCone(light.direction, Pow2(saturate(light.sourceRadius)),
                                                               random, oneMinusCosine));
    } else if (light.kind == ForwardLightKindRect) {
        result = SamplePathRect(light, toLight, random);
    } else if (light.sourceLength > 0.0) {
        const PathCapsule capsule = PathLightCapsule(light, toLight);
        result = PathCapsuleRay(light, toLight, capsule, SamplePathCapsule(capsule, random));
    } else {
        result = SamplePathSphere(light, toLight, random);
    }

    return result;
}

// direction 쪽에 있는 광원의 면이다. 크기가 없는 광원은 방향으로 닿을 수 없다.
PathLightRay HitPathLight(ForwardLight light, float3 position, float3 direction) {
    const float3 toLight = light.position - position;
    PathLightRay result = NoPathLightRay();
    if (light.kind == ForwardLightKindDirectional) {
        const float3 miss = cross(direction, light.direction);
        if (dot(direction, light.direction) > 0.0 && dot(miss, miss) < Pow2(saturate(light.sourceRadius))) {
            result = PathDirectionalRay(light, direction);
        }
    } else if (light.kind == ForwardLightKindRect) {
        result = HitPathRect(light, toLight, direction);
    } else if (light.sourceLength > 0.0) {
        result = PathCapsuleRay(light, toLight, PathLightCapsule(light, toLight), direction);
    } else {
        result = HitPathSphere(light, toLight, direction);
    }

    result.valid = result.valid && result.pdf > 0.0;
    return result;
}

// IES, light function, 대기의 투과, 구름 그림자다. indirectly면 광원의 간접광 배율도 곱한다(칸 10.z).
float3 PathLightTint(uint lightIndex, ForwardLight light, float3 position, bool indirectly) {
    float3 tint = ComputeLightFunctionMultiplier(position, light.kind, light.lightFunctionRow).xxx;
    if (light.kind == ForwardLightKindDirectional) {
        tint *= AtmosphereTransmittanceLightColor(lightIndex * ForwardLightFloat4Count, float3(1.0, 1.0, 1.0), position,
                                                  light.direction) *
                DirectLightingCloudShadow(lightIndex, position);
    } else {
        tint *=
            ComputeLightProfileMultiplier(position, light.position, -light.direction, light.tangent, light.iesSlice);
    }

    if (indirectly) {
        tint *= DIRECT_LIGHTING_LIGHT_DATA[lightIndex * ForwardLightFloat4Count + 10u].z;
    }

    return tint;
}
