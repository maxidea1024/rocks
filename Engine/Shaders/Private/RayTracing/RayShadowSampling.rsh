// 그림자 광선이 향할 광원 위의 점을 고른다(Docs/Design/RayScene 7.3절 — UE RayTracingDirectionalLight.ush,
// RayTracingSphereLight.ush, RayTracingCapsuleLight.ush, RayTracingRectLight.ush, MonteCarlo.ush, RectLight.ush의
// 구면 사각형). 위치는 모두 카메라에 상대적인 world(cm)다.
//
// 사용 예:
//   const RayShadowSample target = SampleRayShadowLight(light, position, random, axisRandom);
//   if (target.valid) { ... MakeRay(position, 0.0, target.direction, target.reach) ... }
#pragma once

#include "/Engine/Private/Lighting/ForwardLightData.rsh"
#include "/Engine/Private/Lighting/RectLightShape.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"

// 방향광의 광선 길이다(장면의 끝을 넘는다).
static const float RayShadowDirectionalReach = 1.0e7;
// 이보다 작은 입체각은 면적에서 고른다(UE SPHERICAL_RECT_MIN_SOLIDANGLE).
static const float RayShadowMinRectSolidAngle = 1.0e-3;
// 이보다 작은 sin²에서는 1 − cos를 급수로 구한다(UE UniformSampleConeRobust).
static const float RayShadowSmallConeSinSquared = 0.01;

// 광원의 모양이다(GPU 광원 데이터에서 푼 것).
struct RayShadowLight {
    uint kind;
    float3 position;
    float invRadius;
    // 광원이 비추는 방향의 반대다.
    float3 direction;
    float cosOuterCone;
    float3 tangent;
    // 방향광은 각지름의 반의 sin, 사각은 너비의 반이다.
    float sourceRadius;
    // 캡슐의 길이, 사각은 높이의 반이다.
    float sourceLength;
    float rectBarnCosAngle;
    float rectBarnLength;
};

// 표본 하나다. valid가 거짓이면 빛이 닿지 않는 자리다.
struct RayShadowSample {
    bool valid;
    float3 direction;
    float reach;
};

RayShadowSample MakeRayShadowSample(float3 direction, float reach) {
    RayShadowSample result;
    result.valid = true;
    result.direction = direction;
    result.reach = reach;
    return result;
}

RayShadowSample NoRayShadowSample() {
    RayShadowSample result;
    result.valid = false;
    result.direction = float3(0.0, 0.0, 1.0);
    result.reach = 0.0;
    return result;
}

// axis 둘레 원뿔에서 입체각에 고르게 고른 방향이다. sinSquared는 원뿔 반각의 sin²(1 이하)다. cosine은 축과의 cos다.
float3 SampleRayShadowCone(float3 axis, float sinSquared, float2 random, out float oneMinusCosine) {
    const float widest = sinSquared < RayShadowSmallConeSinSquared ? sinSquared * (0.5 + 0.125 * sinSquared)
                                                                   : 1.0 - sqrt(max(1.0 - sinSquared, 0.0));
    const float2 disk = ConcentricSquareToDisk(random);
    const float radiusSquared = dot(disk, disk);
    oneMinusCosine = widest * radiusSquared;
    // sin θ = sqrt((1 − cos)(1 + cos))이고 원판의 점은 길이가 sqrt(radiusSquared)다.
    const float2 across = disk * sqrt(widest * (2.0 - oneMinusCosine));
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(axis, tangent, bitangent);
    return normalize(tangent * across.x + bitangent * across.y + axis * (1.0 - oneMinusCosine));
}

RayShadowSample SampleRayShadowSphere(float3 toCenter, float radius, float2 random) {
    const float distanceSquared = dot(toCenter, toCenter);
    const float radiusSquared = radius * radius;
    RayShadowSample result = NoRayShadowSample();
    if (!(distanceSquared > 0.0)) {
        return result;
    }

    if (distanceSquared > radiusSquared) {
        const float distance = sqrt(distanceSquared);
        float oneMinusCosine;
        const float3 direction =
            SampleRayShadowCone(toCenter / distance, radiusSquared / distanceSquared, random, oneMinusCosine);
        // 구의 가까운 면까지다. 중심에서 광선까지의 거리² = d²·sin²θ다.
        const float acrossSquared = distanceSquared * oneMinusCosine * (2.0 - oneMinusCosine);
        const float reach = distance * (1.0 - oneMinusCosine) - sqrt(max(radiusSquared - acrossSquared, 0.0));
        result = MakeRayShadowSample(direction, max(reach, 0.0));
    } else {
        // 표면이 구 안에 있다.
        const float3 toSurface = toCenter + UniformSphere(random) * radius;
        const float reach = length(toSurface);
        if (reach > 0.0) {
            result = MakeRayShadowSample(toSurface / reach, reach);
        }
    }

    return result;
}

// 사각형의 점 하나를 표면에서 본 입체각에 고르게 고른다(Ureña, Fajardo, King, "An Area-Preserving Parametrization for
// Spherical Rectangles", EGSR 2013).
RayShadowSample SampleRayShadowRect(RectLightRect rect, float2 random) {
    const float3 local =
        float3(dot(rect.axisX, rect.origin), dot(rect.axisY, rect.origin), dot(rect.axisZ, rect.origin));
    const float x0 = local.x - rect.extent.x;
    const float x1 = local.x + rect.extent.x;
    const float y0 = local.y - rect.extent.y;
    const float y1 = local.y + rect.extent.y;
    // 사각형은 −z에 있다고 본다. RectLightVisible이 참이면 local.z > 0이다.
    const float z0 = -local.z;
    const float zSquared = z0 * z0;
    const float n0 = -y0 * rsqrt(zSquared + y0 * y0);
    const float n1 = x1 * rsqrt(zSquared + x1 * x1);
    const float n2 = y1 * rsqrt(zSquared + y1 * y1);
    const float n3 = -x0 * rsqrt(zSquared + x0 * x0);
    const float k = asin(clamp(n2 * n3, -1.0, 1.0)) + asin(clamp(n3 * n0, -1.0, 1.0));
    const float solidAngle = asin(clamp(n0 * n1, -1.0, 1.0)) + asin(clamp(n1 * n2, -1.0, 1.0)) + k;
    float x = lerp(x0, x1, random.x);
    float y = lerp(y0, y1, random.y);
    if (solidAngle > RayShadowMinRectSolidAngle) {
        const float angle = random.x * solidAngle - k;
        const float f = (cos(angle) * n0 + n2) / sin(angle);
        const float c = clamp(rsqrt(f * f + n0 * n0) * (f > 0.0 ? 1.0 : -1.0), -1.0, 1.0);
        x = clamp(-(c * z0) * rsqrt(max(1.0 - c * c, 1.0e-12)), x0, x1);
        const float d2 = x * x + zSquared;
        const float h0 = y0 * rsqrt(d2 + y0 * y0);
        const float h1 = y1 * rsqrt(d2 + y1 * y1);
        const float h = h0 + random.y * (h1 - h0);
        const float rest = 1.0 - h * h;
        y = rest > 0.0 ? clamp(h * sqrt(d2 / rest), y0, y1) : y1;
    }

    const float3 toPoint = rect.axisX * x + rect.axisY * y + rect.axisZ * local.z;
    const float reach = length(toPoint);
    return MakeRayShadowSample(toPoint / reach, reach);
}

// position에서 광원으로 가는 표본이다. axisRandom은 캡슐의 축 위의 점을 고른다.
RayShadowSample SampleRayShadowLight(RayShadowLight light, float3 position, float2 random, float axisRandom) {
    RayShadowSample result = NoRayShadowSample();
    if (light.kind == ForwardLightKindDirectional) {
        const float sine = saturate(light.sourceRadius);
        float oneMinusCosine;
        result = MakeRayShadowSample(SampleRayShadowCone(light.direction, sine * sine, random, oneMinusCosine),
                                     RayShadowDirectionalReach);
        return result;
    }

    const float3 toLight = light.position - position;
    if (light.kind == ForwardLightKindRect) {
        const RectLightRect rect =
            MakeRectLightRect(toLight, light.direction, light.tangent, light.sourceRadius, light.sourceLength,
                              light.rectBarnCosAngle, light.rectBarnLength, float4(0.0, 0.0, 0.0, 0.0), 0.0);
        if (RectLightVisible(rect)) {
            result = SampleRayShadowRect(rect, random);
        }
    } else if (light.kind != ForwardLightKindSpot || dot(normalize(toLight), light.direction) >= light.cosOuterCone) {
        const float3 center = toLight + light.tangent * ((axisRandom - 0.5) * light.sourceLength);
        result = SampleRayShadowSphere(center, light.sourceRadius, random);
    }

    // 광원의 반경 밖이다.
    result.valid = result.valid && result.reach * light.invRadius <= 1.0;
    return result;
}
