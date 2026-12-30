// sky atmosphere 기본 식이다(Docs/Design/Renderer 28.5절 RS5d2·RS5d3): 상수, 크기, LUT 표본(Load bilinear·trilinear),
// 카메라 AP 볼륨 조회. LUT 전역을 요구하지 않아 투명 pass(머티리얼 셰이더)도 include한다 — 적분·LUT 조회는
// SkyAtmosphereCommon.rsh다. 상수는 공유 slot SkyAtmosphere(SkyAtmosphereConstants)이고 거리는 km다.
#ifndef ROCKS_SKY_ATMOSPHERE_BASE_RSH
#define ROCKS_SKY_ATMOSPHERE_BASE_RSH

#include "/Engine/Generated/RendererShaders/SkyAtmosphereConstants.rsh"
#include "/Engine/Private/Common/TextureLoadFilter.rsh"
#include "/Engine/Private/Math/MathConstants.rsh"

// LUT 크기다(C++ Renderer/SkyAtmosphere.h와 같다).
static const uint2 SkyTransmittanceLutSize = uint2(256u, 64u);
static const uint2 SkyMultiScatteringLutSize = uint2(32u, 32u);
static const uint2 SkyViewLutSize = uint2(192u, 104u);
static const uint3 SkyAerialPerspectiveLutSize = uint3(32u, 32u, 16u);
// AP 볼륨 깊이(km)다.
static const float SkyAerialPerspectiveDepthKm = 96.0;
// 표본 수다(UE CVar 기본).
static const float SkyTransmittanceSampleCount = 10.0;
static const float SkyMultiScatteringSampleCount = 15.0;
static const float SkySampleCountMin = 2.0;
static const float SkyViewSampleCountMin = 4.0;
static const float SkyDistanceToSampleCountMaxInvKm = 1.0 / 150.0;
// 정밀도 offset(km — UE PLANET_RADIUS_OFFSET)이다.
static const float SkyPlanetRadiusOffsetKm = 0.001;
// 하늘 카메라의 최소 지면 높이(km)다.
static const float SkyCameraAboveGroundKm = 0.005;
// sky view LUT를 쓰는 높이 상한 비율(UE PLANET_RADIUS_RATIO_SAFE_EDGE)이다.
static const float SkyPlanetRadiusRatioSafeEdge = 1.00000155763;
// ray march 표본 위치(UE DEFAULT_SAMPLE_OFFSET)다.
static const float SkySampleOffset = 0.3;
// 기본 ray 끝 상한(km)이다.
static const float SkyDefaultMaxTraceKm = 9000000.0;
// 원반 휘도·출력 상한이다(UE MaxLightLuminance, Max10BitsFloat × 0.5).
static const float SkyMaxLightDiskLuminance = 64000.0;
static const float SkyMaxOutputLuminance = 32256.0;
// 소광 하한(UE SafeMediumExtinction)이다.
static const float SkyMinExtinction = 1.0e-9;
// AP 아래 지평선 보정 높이(km)와 지면 판정 한계, 반 조각 깊이, 근거리 fade 역폭(1/km)이다.
static const float SkyAerialPerspectiveCameraLiftKm = 0.02;
static const float SkyAerialPerspectiveGroundDotLimit = 0.0001;
static const float SkyAerialPerspectiveHalfSliceDepth = 0.70710678118654752440;
static const float SkyAerialPerspectiveNearFadeInvKm = 100000.0;
// 화면 방향을 만드는 두 NDC 깊이(reversed-Z)다.
static const float SkyNearDeviceDepth = 1.0;
static const float SkyMidDeviceDepth = 0.5;

// 대기가 있는가다(대기가 없는 view의 SkyAtmosphere 상수는 0이라 꼭대기 반경이 0이다).
bool SkyAtmospherePresent() {
    return atmospherePlanetKm.y > 0.0;
}

// atmosphereFlags.x 표지 bit다(RendererShaderParameters.h SkyAtmosphereFlag*와 같은 값).
static const uint SkyAtmosphereFlagAerialPerspectiveOnSurfaces = 1u;
static const uint SkyAtmosphereFlagSeparatedAerialPerspective = 2u;
static const uint SkyAtmosphereFlag360AerialPerspective = 4u;
static const uint SkyAtmosphereFlagSkipSkyPixels = 8u;
static const uint SkyAtmosphereFlagOrthographic = 16u;

// 표면(반투명·구름)에 카메라 AP를 적용하는가다(44.5f절 — UE GetAerialPerspectiveLuminanceTransmittance
// :54: 반사 capture가 아닌 view에서 대기를 주 pass에 그리지 않으면 (0, 1)).
bool SkyAerialPerspectiveOnSurfaces() {
    return SkyAtmospherePresent() && (atmosphereFlags.x & SkyAtmosphereFlagAerialPerspectiveOnSurfaces) != 0u;
}

// AP 볼륨이 360 방식(위도·경도 셀 — 실시간 sky light capture, 44.5f절 VC6d2)인가다.
bool SkyAerialPerspective360() {
    return SkyAtmospherePresent() && (atmosphereFlags.x & SkyAtmosphereFlag360AerialPerspective) != 0u;
}

// 직교 view인가다(Renderer 53.6절 — 광선이 화소마다 근평면에서 같은 방향으로 나간다).
bool SkyAtmosphereOrthographic() {
    return (atmosphereFlags.x & SkyAtmosphereFlagOrthographic) != 0u;
}

// 360 AP 볼륨 셀 uv(텍셀 중심 (i + 0.5) ÷ 크기)의 world 방향이다(UE SkyAtmosphere.usf:1559–1571 —
// FromSubUvsToUnit, sin φ = 2v − 1, θ = 2πu, θ > π면 sin θ 음수).
float3 SkyAerialPerspective360Direction(float2 uv) {
    const float2 size = float2(SkyAerialPerspectiveLutSize.xy);
    const float2 unit = (uv - 0.5 / size) * (size / (size - 1.0));
    const float sinPhi = 2.0 * unit.y - 1.0;
    const float cosPhi = sqrt(saturate(1.0 - sinPhi * sinPhi));
    const float theta = TwoPi * unit.x;
    const float cosTheta = cos(theta);
    const float sinTheta = sqrt(saturate(1.0 - cosTheta * cosTheta)) * (theta > Pi ? -1.0 : 1.0);
    return normalize(float3(cosTheta * cosPhi, sinTheta * cosPhi, sinPhi));
}

// world 방향의 360 AP 볼륨 uv다(UE SkyAtmosphereCommon.ush:84–99 — 역사상 뒤 FromUnitToSubUvs). 극 방향의
// cos φ 0 나눗셈과 acos 범위는 막는다(UE는 막지 않는다 — 셀 중심 방향은 극에 닿지 않는다).
float2 SkyAerialPerspective360Uv(float3 direction) {
    const float2 size = float2(SkyAerialPerspectiveLutSize.xy);
    const float sinPhi = direction.z;
    const float cosPhi = max(sqrt(saturate(1.0 - sinPhi * sinPhi)), 0.000001);
    float2 unit;
    unit.y = direction.z * 0.5 + 0.5;
    const float cosTheta = clamp(direction.x / cosPhi, -1.0, 1.0);
    const float sinTheta = direction.y / cosPhi;
    float theta = acos(cosTheta);
    theta = sinTheta < 0.0 ? (Pi - theta) + Pi : theta;
    unit.x = theta / TwoPi;
    return (unit + 0.5 / size) * (size / (size + 1.0));
}

// AP CS가 Mie·Rayleigh 분리 볼륨을 만들었는가다(44.5f절 VC6a2).
bool SkyAerialPerspectiveSeparated() {
    return (atmosphereFlags.x & SkyAtmosphereFlagSeparatedAerialPerspective) != 0u;
}

float SkyBottomRadiusKm() {
    return atmospherePlanetKm.x;
}

float SkyTopRadiusKm() {
    return atmospherePlanetKm.y;
}

float SkyGreyScale(float3 value) {
    return (value.x + value.y + value.z) / 3.0;
}

// UE RayIntersectSphere: 두 근, 없으면 (−1, −1).
float2 SkyRayIntersectSphere(float3 origin, float3 direction, float3 center, float radius) {
    const float3 local = origin - center;
    const float a = dot(direction, direction);
    const float b = 2.0 * dot(direction, local);
    const float c = dot(local, local) - radius * radius;
    const float discriminant = b * b - 4.0 * a * c;
    if (discriminant < 0.0) {
        return float2(-1.0, -1.0);
    }

    const float root = sqrt(discriminant);
    return float2((-b - root) / (2.0 * a), (-b + root) / (2.0 * a));
}

// UE RaySphereIntersectNearest: 가장 가까운 양의 근, 없으면 −1.
float SkyRaySphereIntersectNearest(float3 origin, float3 direction, float3 center, float radius) {
    const float2 solution = SkyRayIntersectSphere(origin, direction, center, radius);
    if (solution.x < 0.0 && solution.y < 0.0) {
        return -1.0;
    }

    if (solution.x < 0.0) {
        return max(0.0, solution.y);
    }

    if (solution.y < 0.0) {
        return max(0.0, solution.x);
    }

    return max(0.0, min(solution.x, solution.y));
}

// UE MoveToTopAtmosphere: 대기 밖이면 꼭대기 교차로 옮긴다. 대기를 지나지 않으면 거짓.
// 반환은 한 곳이다(FXC가 inout 인자의 이른 반환을 초기화 안 됨 경고로 본다).
bool SkyMoveToTopAtmosphere(inout float3 position, float3 direction) {
    const float3 start = position;
    const float height = length(start);
    bool crosses = true;
    if (height > SkyTopRadiusKm()) {
        const float top = SkyRaySphereIntersectNearest(start, direction, float3(0.0, 0.0, 0.0), SkyTopRadiusKm());
        crosses = top >= 0.0;
        position = crosses ? start + direction * top - (start / height) * SkyPlanetRadiusOffsetKm : start;
    }

    return crosses;
}

float SkyRayleighPhase(float cosTheta) {
    return 3.0 / (16.0 * Pi) * (1.0 + cosTheta * cosTheta);
}

float SkyHenyeyGreensteinPhase(float g, float cosTheta) {
    const float numerator = 1.0 - g * g;
    const float denominator = 1.0 + g * g + 2.0 * g * cosTheta;
    return numerator / (4.0 * Pi * denominator * sqrt(denominator));
}

// UE getTransmittanceLutUvs.
float2 SkyTransmittanceLutUv(float viewHeight, float viewZenithCos) {
    const float bottom = SkyBottomRadiusKm();
    const float top = SkyTopRadiusKm();
    const float h = sqrt(max(0.0, top * top - bottom * bottom));
    const float rho = sqrt(max(0.0, viewHeight * viewHeight - bottom * bottom));
    const float discriminant = viewHeight * viewHeight * (viewZenithCos * viewZenithCos - 1.0) + top * top;
    const float d = max(0.0, -viewHeight * viewZenithCos + sqrt(max(0.0, discriminant)));
    const float dMin = top - viewHeight;
    const float dMax = rho + h;
    return float2((d - dMin) / (dMax - dMin), rho / h);
}

// UE fromTransmittanceLutUVs.
void SkyTransmittanceLutParams(float2 uv, out float viewHeight, out float viewZenithCos) {
    const float bottom = SkyBottomRadiusKm();
    const float top = SkyTopRadiusKm();
    const float h = sqrt(top * top - bottom * bottom);
    const float rho = h * uv.y;
    viewHeight = sqrt(rho * rho + bottom * bottom);
    const float dMin = top - viewHeight;
    const float dMax = rho + h;
    const float d = dMin + uv.x * (dMax - dMin);
    viewZenithCos = d == 0.0 ? 1.0 : (h * h - rho * rho - d * d) / (2.0 * viewHeight * d);
    viewZenithCos = clamp(viewZenithCos, -1.0, 1.0);
}

// UE FromUnitToSubUvs·FromSubUvsToUnit(서로 역이 아니다 — 그대로 옮긴다).
float SkyUnitToSub(float u, float size) {
    return (u + 0.5 / size) * (size / (size + 1.0));
}

float SkySubToUnit(float u, float size) {
    return (u - 0.5 / size) * (size / (size - 1.0));
}

// LUT bilinear 표본이다(clamp, 텍셀 중심 (i + 0.5)/크기 — Load 넷, CPU SampleSkyLut2D와 같다).
float4 SkySampleLut2D(Texture2D<float4> lut, uint2 size, float2 uv) {
    const float2 position = uv * float2(size) - 0.5;
    const float2 base = floor(position);
    const float2 fraction = position - base;
    const int2 maximum = int2(size) - 1;
    const int2 p0 = clamp(int2(base), int2(0, 0), maximum);
    const int2 p1 = clamp(int2(base) + 1, int2(0, 0), maximum);
    const float4 top = lerp(lut.Load(int3(p0.x, p0.y, 0)), lut.Load(int3(p1.x, p0.y, 0)), fraction.x);
    const float4 bottom = lerp(lut.Load(int3(p0.x, p1.y, 0)), lut.Load(int3(p1.x, p1.y, 0)), fraction.x);
    return lerp(top, bottom, fraction.y);
}

// LUT trilinear 표본이다(Load 여덟 — CPU SampleSkyLut3D와 같다, Common/TextureLoadFilter.rsh).
float4 SkySampleLut3D(Texture3D<float4> lut, uint3 size, float3 uvw) {
    return LoadTrilinear3D(lut, size, uvw);
}

// 카메라 AP 볼륨 조회다(UE GetAerialPerspectiveLuminanceTransmittance — 노출 전 배율은 부르는 쪽이 곱한다).
// translatedPosition은 translated world(cm), ndc는 그 픽셀의 (x, y)다. 반환은 (휘도, 회색 transmittance)다.
// startDepthKm은 깊이 slice를 재는 시작 거리(UE AerialPerspectiveVolumeStartDepth), nearFadeInvKm은
// 근거리 fade(1/km)다(44.5f절 VC6a — 구름은 view 시작 거리·1 cm fade, Mie·Rayleigh 분리는 각자 시작·
// fade). CPU 참조는 Renderer/SkyAtmosphere.h SampleSkyAerialPerspective다.
// sliceOffset은 분리 볼륨(Mie slice 0–15, Rayleigh 16–31 — 44.5f절 VC6a2)의 시작 slice다. 360 방식 볼륨(44.5f절
// VC6d2)이면 ndc 대신 카메라에서 본 방향으로 uv를 구한다.
float4 SkyAerialPerspectiveSlices(Texture3D<float4> volume, float3 translatedPosition, float2 ndc,
                                  float startDepthKm, float nearFadeInvKm, uint sliceOffset) {
    const float3 relativeKm = (translatedPosition - atmosphereSkyCameraTranslated.xyz) * 0.00001;
    const float depthResolution = float(SkyAerialPerspectiveLutSize.z);
    const float sliceLengthKm = SkyAerialPerspectiveDepthKm / depthResolution;
    float distanceKm = length(relativeKm);
    if (SkyAtmosphereOrthographic()) {
        // 직교 view는 근평면에서 광선 방향으로 잰 길이다(53.6절).
        const float3 rayDirection =
            float3(atmosphereReferentialForward.w, atmosphereReferentialLeft.w, atmosphereReferentialUp.w);
        distanceKm = dot(relativeKm, rayDirection) - atmosphereSkyCameraTranslated.w;
    }

    const float tDepth = max(0.0, distanceKm - startDepthKm);
    const float linearW = tDepth / sliceLengthKm / depthResolution;
    const float nonLinearW = sqrt(linearW);
    const float nonLinearSlice = nonLinearW * depthResolution;
    float weight = 1.0;
    if (nonLinearSlice < SkyAerialPerspectiveHalfSliceDepth) {
        weight = saturate(nonLinearSlice * nonLinearSlice * 2.0);
    }

    weight *= saturate(tDepth * nearFadeInvKm);
    float2 uv = float2(ndc.x * 0.5 + 0.5, -ndc.y * 0.5 + 0.5);
    if (SkyAerialPerspective360()) {
        uv = SkyAerialPerspective360Uv(distanceKm > 0.0 ? relativeKm / distanceKm : float3(0.0, 0.0, 1.0));
    }

    const float4 ap = LoadTrilinear3DSlices(volume, SkyAerialPerspectiveLutSize, float3(uv, nonLinearW), sliceOffset);
    return float4(ap.rgb * weight, 1.0 - weight * (1.0 - ap.a));
}

float4 SkyAerialPerspectiveWithStart(Texture3D<float4> volume, float3 translatedPosition, float2 ndc,
                                     float startDepthKm, float nearFadeInvKm) {
    return SkyAerialPerspectiveSlices(volume, translatedPosition, ndc, startDepthKm, nearFadeInvKm, 0u);
}

float4 SkyAerialPerspective(Texture3D<float4> volume, float3 translatedPosition, float2 ndc) {
    return SkyAerialPerspectiveWithStart(volume, translatedPosition, ndc, atmosphereSampleCounts.w,
                                         SkyAerialPerspectiveNearFadeInvKm);
}

#endif
