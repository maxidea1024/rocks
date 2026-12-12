// rect light 통합이다(Docs/Design/Renderer 32.14절 RS9e2b — UE 5.8 RectLight.ush GetRect(barn door)·
// RectIrradianceLambert·PolygonIrradiance·IntegrateEdge·GetRectLTC_GGX·RectApproxLTC, RectLightIntegrate.ush
// CreateAreaLight). CPU 짝은 Renderer/RectLightLtc.h(LTC 반사)와 Sandbox ForwardLightingReference다.
//
// 포함하기 전에 LTC 표 텍스처 이름을 정의해야 한다:
//   DIRECT_LIGHTING_LTC_MATRIX     — 64×64 역행렬(RGBA16Float, Renderer LtcMatrixFormat)
//   DIRECT_LIGHTING_LTC_AMPLITUDE  — 64×64 진폭(RG16Float)
//   DIRECT_LIGHTING_LTC_MATRIX_SAMPLER·DIRECT_LIGHTING_LTC_AMPLITUDE_SAMPLER — 각 텍스처의 bilinear clamp sampler
#pragma once

#if !defined(DIRECT_LIGHTING_LTC_MATRIX) || !defined(DIRECT_LIGHTING_LTC_AMPLITUDE) ||                 \
    !defined(DIRECT_LIGHTING_LTC_MATRIX_SAMPLER) || !defined(DIRECT_LIGHTING_LTC_AMPLITUDE_SAMPLER)
#error "RectLight.rsh requires DIRECT_LIGHTING_LTC_MATRIX, DIRECT_LIGHTING_LTC_AMPLITUDE and their samplers"
#endif

// UE RECT_LIGHT_SAFE_THRESHOLD(모서리 적분의 1 − cos²·1 + cos 하한)다.
static const float RectLightSafeThreshold = 1.0e-4;
// barn door를 계산하는 cos 하한(UE 0.035 — 88°보다 열리면 가림 없음)과 0 나눔 방지 값(UE 0.0001·0.001)이다.
static const float RectLightBarnCosThreshold = 0.035;
static const float RectLightBarnMinLength = 0.0001;
static const float RectLightBarnMinCosEta = 0.001;
// 음영점이 면 앞에 있어야 하는 거리(UE IntegrateBxDF Distance > 0.001)와 rect BxDF roughness 하한(UE 0.02)이다.
static const float RectLightMinDistance = 0.001;
static const float RectLightMinRoughness = 0.02;
// UE IntegrateEdge 유리 근사 계수(θ / (2π sin θ))와 Lambert 쪽 모서리 무게(π/2 − 0.175 c)다.
static const float RectLtcEdgeNumerator0 = 0.8543985;
static const float RectLtcEdgeNumerator1 = 0.4965155;
static const float RectLtcEdgeNumerator2 = 0.0145206;
static const float RectLtcEdgeDenominator0 = 3.4175940;
static const float RectLtcEdgeDenominator1 = 4.1616724;
static const float RectLambertEdgeHalfPi = 1.5708;
static const float RectLambertEdgeSlope = 0.175;
// LTC 표 한 변 칸 수(UE GGX_LTC_Size)와 F90 배율(UE saturate(50 F0))이다.
static const float RectLtcTableSize = 64.0;
static const float RectLtcF90Scale = 50.0;

// UE FRect다: origin은 음영점 → (보이는) 사각형 중심, axisX·axisY·axisZ는 (가로, 세로, 면 법선 — 광원 데이터
// direction), extent는 보이는 반 크기다.
struct RectLightRect {
    float3 origin;
    float3 axisX;
    float3 axisY;
    float3 axisZ;
    float2 extent;
};

// UE GetRect(bComputeVisibleRect 참)다: barn door가 가린 만큼 사각형을 줄이고 중심을 옮긴다.
RectLightRect MakeRectLightRect(float3 toLight, float3 direction, float3 tangent, float halfWidth, float halfHeight,
                                float barnCosAngle, float barnLength) {
    RectLightRect rect;
    rect.origin = toLight;
    rect.axisY = tangent;
    rect.axisZ = direction;
    rect.axisX = cross(rect.axisY, rect.axisZ);
    rect.extent = float2(halfWidth, halfHeight);
    if (barnCosAngle > RectLightBarnCosThreshold) {
        const float3 lightDpDv = -rect.axisY;
        const float3 lightDpDu = -rect.axisX;
        const float2 lightExtent = float2(halfWidth, halfHeight);
        float3 shadingPoint = float3(dot(rect.axisX, toLight), dot(rect.axisY, toLight), dot(rect.axisZ, toLight));
        const float cosTheta = barnCosAngle;
        const float sinTheta = sqrt(1.0 - cosTheta * cosTheta);
        const float barnDepth = min(shadingPoint.z, cosTheta * barnLength);
        const float ratio = barnDepth / max(RectLightBarnMinLength, cosTheta * barnLength);
        const float barnSide = sinTheta * barnLength * ratio;
        // HLSL sign은 int를 돌려준다.
        const float2 signs = float2(sign(shadingPoint.xy));
        shadingPoint.xy = signs * max(abs(shadingPoint.xy), lightExtent + barnSide.xx);
        const float3 corner = float3(signs * (lightExtent + barnSide.xx), barnDepth);
        const float3 projected = shadingPoint - corner;
        const float cosEta = max(projected.z, RectLightBarnMinCosEta);
        const float2 tanEta = abs(projected.xy) / cosEta;
        const float2 shadowSide = barnDepth * tanEta;
        const float2 minXY = clamp(-lightExtent + (shadowSide - barnSide.xx) * max(0.0, -signs), -lightExtent,
                                   lightExtent);
        const float2 maxXY = clamp(lightExtent - (shadowSide - barnSide.xx) * max(0.0, signs), -lightExtent,
                                   lightExtent);
        const float2 offset = 0.5 * (minXY + maxXY);
        rect.extent = 0.5 * (maxXY - minXY);
        rect.origin = rect.origin + lightDpDu * offset.x + lightDpDv * offset.y;
    }

    return rect;
}

// UE IsRectVisible와 IntegrateBxDF의 면 앞 거리 조건이다.
bool RectLightVisible(RectLightRect rect) {
    return rect.extent.x != 0.0 && rect.extent.y != 0.0 && dot(rect.axisZ, rect.origin) > RectLightMinDistance;
}

// UE SphereHorizonCosWrap(Hermite 근사 — DirectLighting.rsh ForwardSphereHorizonCosWrap과 같은 식)이다.
float RectSphereHorizonCosWrap(float NoL, float sinAlphaSqr) {
    const float sinAlpha = sqrt(sinAlphaSqr);
    if (NoL < sinAlpha) {
        NoL = max(NoL, -sinAlpha);
        NoL = (sinAlpha + NoL) * (sinAlpha + NoL) / (4.0 * sinAlpha);
    }

    return NoL;
}

// UE RectIrradianceLambert(최적화 갈래)다: 사각형 공간 네 꼭짓점의 vector irradiance 방향(world 단위)을 돌려주고
// baseIrradiance(∫ cos dω — 휘도 1의 조도)와 NoL(지평 근사)을 낸다.
float3 RectIrradianceLambert(float3 N, RectLightRect rect, out float baseIrradiance, out float NoL) {
    const float3 local = float3(dot(rect.axisX, rect.origin), dot(rect.axisY, rect.origin), dot(rect.axisZ, rect.origin));
    const float x0 = local.x - rect.extent.x;
    const float x1 = local.x + rect.extent.x;
    const float y0 = local.y - rect.extent.y;
    const float y1 = local.y + rect.extent.y;
    const float z0 = local.z;
    const float z0Sqr = z0 * z0;
    const float3 v0 = float3(x0, y0, z0);
    const float3 v1 = float3(x1, y0, z0);
    const float3 v2 = float3(x1, y1, z0);
    const float3 v3 = float3(x0, y1, z0);
    const float3 L0 = v0 * rsqrt(dot(v0.xy, v0.xy) + z0Sqr);
    const float3 L1 = v1 * rsqrt(dot(v1.xy, v1.xy) + z0Sqr);
    const float3 L2 = v2 * rsqrt(dot(v2.xy, v2.xy) + z0Sqr);
    const float3 L3 = v3 * rsqrt(dot(v3.xy, v3.xy) + z0Sqr);
    const float c01 = dot(L0, L1);
    const float c12 = dot(L1, L2);
    const float c23 = dot(L2, L3);
    const float c30 = dot(L3, L0);
    const float w01 = (RectLambertEdgeHalfPi - RectLambertEdgeSlope * c01) * rsqrt(max(c01 + 1.0, RectLightSafeThreshold));
    const float w12 = (RectLambertEdgeHalfPi - RectLambertEdgeSlope * c12) * rsqrt(max(c12 + 1.0, RectLightSafeThreshold));
    const float w23 = (RectLambertEdgeHalfPi - RectLambertEdgeSlope * c23) * rsqrt(max(c23 + 1.0, RectLightSafeThreshold));
    const float w30 = (RectLambertEdgeHalfPi - RectLambertEdgeSlope * c30) * rsqrt(max(c30 + 1.0, RectLightSafeThreshold));
    float3 L = cross(L1, -w01 * L0 + w12 * L2) + cross(L3, w30 * L0 - w23 * L2);
    L = L.x * rect.axisX + L.y * rect.axisY + L.z * rect.axisZ;
    const float lengthSqr = dot(L, L);
    const float invLength = rsqrt(lengthSqr);
    const float vectorLength = lengthSqr * invLength;
    L *= invLength;
    baseIrradiance = 0.5 * vectorLength;
    const float sinAlphaSqr = baseIrradiance * InversePi;
    NoL = RectSphereHorizonCosWrap(dot(N, L), sinAlphaSqr);
    return L;
}

// UE IntegrateEdge(LTC 쪽 근사)다.
float RectLtcEdgeWeight(float3 L0, float3 L1) {
    const float c01 = dot(L0, L1);
    const float a = abs(c01);
    float w01 = (RectLtcEdgeNumerator0 + (RectLtcEdgeNumerator1 + RectLtcEdgeNumerator2 * a) * a) /
                (RectLtcEdgeDenominator0 + (RectLtcEdgeDenominator1 + a) * a);
    if (!(c01 > 0.0)) {
        w01 = 0.5 * rsqrt(max(1.0 - c01 * c01, RectLightSafeThreshold)) - w01;
    }

    return w01;
}

// UE RectGGXApproxLTC(source texture 없음 — RS9e2c 전)다: GGX 반사를 사각형 위에서 LTC로 적분한 값(× 광원 휘도는
// 부르는 쪽 — F90 = saturate(50 F0)). roughness는 이미 rect 하한을 지난 값이다.
float3 RectGgxApproxLtc(float roughness, float3 specularColor, float3 N, float3 V, RectLightRect rect) {
    float3 result = float3(0.0, 0.0, 0.0);
    if (rect.extent.x != 0.0 && rect.extent.y != 0.0) {
        const float NoV = saturate(abs(dot(N, V)) + 1e-5);
        float2 uv = float2(roughness, sqrt(1.0 - NoV));
        uv = uv * ((RectLtcTableSize - 1.0) / RectLtcTableSize) + 0.5 / RectLtcTableSize;
        const float4 m = DIRECT_LIGHTING_LTC_MATRIX.SampleLevel(DIRECT_LIGHTING_LTC_MATRIX_SAMPLER, uv, 0.0);
        const float2 amplitude = DIRECT_LIGHTING_LTC_AMPLITUDE.SampleLevel(DIRECT_LIGHTING_LTC_AMPLITUDE_SAMPLER, uv, 0.0).xy;
        // 역행렬 행 (x, 0, z), (0, 1, 0), (y, 0, w) × 접선 틀(행 T1, T2, N)이다.
        const float3 T1 = normalize(V - N * dot(N, V));
        const float3 T2 = cross(N, T1);
        const float3 row0 = T1 * m.x + N * m.z;
        const float3 row2 = T1 * m.y + N * m.w;
        float3 corners[4];
        corners[0] = rect.origin - rect.axisX * rect.extent.x - rect.axisY * rect.extent.y;
        corners[1] = rect.origin + rect.axisX * rect.extent.x - rect.axisY * rect.extent.y;
        corners[2] = rect.origin + rect.axisX * rect.extent.x + rect.axisY * rect.extent.y;
        corners[3] = rect.origin - rect.axisX * rect.extent.x + rect.axisY * rect.extent.y;
        float3 L[4];
        [unroll] for (uint index = 0u; index < 4u; ++index) {
            L[index] = normalize(float3(dot(row0, corners[index]), dot(T2, corners[index]), dot(row2, corners[index])));
        }

        const float w01 = RectLtcEdgeWeight(L[0], L[1]);
        const float w12 = RectLtcEdgeWeight(L[1], L[2]);
        const float w23 = RectLtcEdgeWeight(L[2], L[3]);
        const float w30 = RectLtcEdgeWeight(L[3], L[0]);
        const float3 irradiance = cross(L[1], -w01 * L[0] + w12 * L[2]) + cross(L[3], w30 * L[0] - w23 * L[2]);
        const float lengthSqr = dot(irradiance, irradiance);
        const float invLength = rsqrt(lengthSqr);
        const float vectorLength = lengthSqr * invLength;
        const float NoL = RectSphereHorizonCosWrap(irradiance.z * invLength, vectorLength);
        // 음수·NaN을 0으로 둔다(UE −min(−x, 0)).
        const float value = -min(-(vectorLength * NoL), 0.0);
        const float3 f90 = saturate(RectLtcF90Scale * specularColor);
        result = (f90 * amplitude.y + (amplitude.x - amplitude.y) * specularColor) * value;
    }

    return result;
}
