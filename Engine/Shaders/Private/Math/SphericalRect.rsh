// 한 점에서 본 사각형을 입체각에 고르게 고른다(Ureña, Fajardo, King, "An Area-Preserving Parametrization for Spherical
// Rectangles", EGSR 2013 — UE RectLight.ush FSphericalRect). 입체각이 아주 작으면 면을 고르게 고른다. 광선 추적 그림자와
// 경로 추적이 쓴다. CPU 짝은 IgnisCore BakeSphericalRect다.
//
// 사용 예:
//   const SphericalRect rect = MakeSphericalRect(toCenter, axisX, axisY, axisZ, extent);
//   const float3 toPoint = SampleSphericalRect(rect, random);
//   const float inversePdf = SphericalRectInversePdf(rect, normalize(toPoint), dot(toPoint, toPoint));
#pragma once

// 이보다 작은 입체각은 면적에서 고른다(UE SPHERICAL_RECT_MIN_SOLIDANGLE).
static const float SphericalRectMinSolidAngle = 1.0e-3;

// 좌표는 사각형의 축이고 원점은 보는 점이다. 식은 사각형이 −z에 있다고 본다.
struct SphericalRect {
    float3 axisX;
    float3 axisY;
    float3 axisZ;
    float x0;
    float x1;
    float y0;
    float y1;
    // 중심까지의 거리를 axisZ에 내린 값이다(부호 그대로).
    float depth;
    float b0;
    float b1;
    float k;
    float solidAngle;
};

// value ÷ √(value² + otherSquared)다. 둘 다 0이면 0이다.
float SphericalRectSine(float value, float otherSquared) {
    const float lengthSquared = value * value + otherSquared;
    return lengthSquared > 0.0 ? value * rsqrt(lengthSquared) : 0.0;
}

float SphericalRectAngle(float first, float second) {
    return asin(clamp(first * second, -1.0, 1.0));
}

// center는 보는 점에서 사각형 중심까지의 벡터, extent는 반 크기, 축은 서로 직교하는 단위 벡터다.
SphericalRect MakeSphericalRect(float3 center, float3 axisX, float3 axisY, float3 axisZ, float2 extent) {
    const float3 local = float3(dot(axisX, center), dot(axisY, center), dot(axisZ, center));
    SphericalRect rect;
    rect.axisX = axisX;
    rect.axisY = axisY;
    rect.axisZ = axisZ;
    rect.x0 = local.x - extent.x;
    rect.x1 = local.x + extent.x;
    rect.y0 = local.y - extent.y;
    rect.y1 = local.y + extent.y;
    rect.depth = local.z;
    const float squared = local.z * local.z;
    const float n0 = SphericalRectSine(-rect.y0, squared);
    const float n1 = SphericalRectSine(rect.x1, squared);
    const float n2 = SphericalRectSine(rect.y1, squared);
    const float n3 = SphericalRectSine(-rect.x0, squared);
    rect.b0 = n0;
    rect.b1 = n2;
    rect.k = SphericalRectAngle(n2, n3) + SphericalRectAngle(n3, n0);
    rect.solidAngle = SphericalRectAngle(n0, n1) + SphericalRectAngle(n1, n2) + rect.k;
    return rect;
}

// 사각형 위의 한 점까지의 벡터다(정규화하지 않는다).
float3 SampleSphericalRect(SphericalRect rect, float2 random) {
    float x = lerp(rect.x0, rect.x1, random.x);
    float y = lerp(rect.y0, rect.y1, random.y);
    if (rect.solidAngle > SphericalRectMinSolidAngle) {
        const float z = -abs(rect.depth);
        const float angle = random.x * rect.solidAngle - rect.k;
        const float sine = sin(angle);
        // sin이 0이면 f가 끝없이 커져 c가 0이 된다.
        float c = 0.0;
        if (sine != 0.0) {
            const float f = (cos(angle) * rect.b0 + rect.b1) / sine;
            c = clamp(rsqrt(max(f * f + rect.b0 * rect.b0, 1.0e-20)) * (f > 0.0 ? 1.0 : -1.0), -1.0, 1.0);
        }

        x = clamp(-(c * z) * rsqrt(max(1.0 - c * c, 1.0e-12)), rect.x0, rect.x1);
        const float planeSquared = x * x + z * z;
        const float h0 = SphericalRectSine(rect.y0, planeSquared);
        const float h1 = SphericalRectSine(rect.y1, planeSquared);
        const float h = h0 + random.y * (h1 - h0);
        const float rest = 1.0 - h * h;
        y = rest > 0.0 ? clamp(h * sqrt(planeSquared / rest), rect.y0, rect.y1) : rect.y1;
    }

    return rect.axisX * x + rect.axisY * y + rect.axisZ * rect.depth;
}

// direction 쪽의 점을 고를 확률(입체각)의 역수다. distanceSquared는 그 점까지의 거리²이다.
float SphericalRectInversePdf(SphericalRect rect, float3 direction, float distanceSquared) {
    float inverse = rect.solidAngle;
    if (rect.solidAngle <= SphericalRectMinSolidAngle) {
        const float area = (rect.x1 - rect.x0) * (rect.y1 - rect.y0);
        inverse = area * abs(dot(direction, rect.axisZ)) / distanceSquared;
    }

    return inverse;
}
