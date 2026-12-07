// sky atmosphere 공용 식이다(Docs/Design/Renderer 28.5절 RS5d2 — UE SkyAtmosphere.usf·SkyAtmosphereCommon.ush
// 기본 경로의 옮김). CPU 참조 Renderer/SkyAtmosphere.cpp와 같은 식·같은 LUT 표본(Load bilinear)이고 self-test가
// 둘을 비교한다. 상수는 공유 slot SkyAtmosphere(SkyAtmosphereConstants)다. include하는 쪽이 앞에 Texture2D
// transmittanceLut·multiScatteringLut를 선언한다(파라미터 구조체 생성 원문). 거리는 km다.
#ifndef ROCKS_SKY_ATMOSPHERE_COMMON_RSH
#define ROCKS_SKY_ATMOSPHERE_COMMON_RSH

#include "/Engine/Generated/RendererShaders/SkyAtmosphereConstants.rsh"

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

// LUT trilinear 표본이다(Load 여덟 — CPU SampleSkyLut3D와 같다).
float4 SkySampleLut3D(Texture3D<float4> lut, uint3 size, float3 uvw) {
    const float3 position = uvw * float3(size) - 0.5;
    const float3 base = floor(position);
    const float3 fraction = position - base;
    const int3 maximum = int3(size) - 1;
    const int3 p0 = clamp(int3(base), int3(0, 0, 0), maximum);
    const int3 p1 = clamp(int3(base) + 1, int3(0, 0, 0), maximum);
    const float4 front =
        lerp(lerp(lut.Load(int4(p0.x, p0.y, p0.z, 0)), lut.Load(int4(p1.x, p0.y, p0.z, 0)), fraction.x),
             lerp(lut.Load(int4(p0.x, p1.y, p0.z, 0)), lut.Load(int4(p1.x, p1.y, p0.z, 0)), fraction.x),
             fraction.y);
    const float4 back =
        lerp(lerp(lut.Load(int4(p0.x, p0.y, p1.z, 0)), lut.Load(int4(p1.x, p0.y, p1.z, 0)), fraction.x),
             lerp(lut.Load(int4(p0.x, p1.y, p1.z, 0)), lut.Load(int4(p1.x, p1.y, p1.z, 0)), fraction.x),
             fraction.y);
    return lerp(front, back, fraction.z);
}

float3 SkySampleTransmittance(float lightZenithCos, float height) {
    const float2 uv = SkyTransmittanceLutUv(height, lightZenithCos);
    const float3 encoded = SkySampleLut2D(transmittanceLut, SkyTransmittanceLutSize, uv).rgb;
    return encoded * encoded;
}

float3 SkySampleMultiScattering(float3 position, float viewZenithCos) {
    const float u = saturate(viewZenithCos * 0.5 + 0.5);
    const float v = saturate((length(position) - SkyBottomRadiusKm()) / (SkyTopRadiusKm() - SkyBottomRadiusKm()));
    return SkySampleLut2D(multiScatteringLut, SkyMultiScatteringLutSize, float2(u, v)).rgb;
}

// 매질 한 점이다(UE SampleAtmosphereMediumRGB 가운데 쓰는 칸).
struct SkyMedium {
    float3 scattering;
    float3 extinction;
    float3 scatteringMie;
    float3 scatteringRay;
};

SkyMedium SkySampleMedium(float3 planetPosition) {
    const float height = max(0.0, length(planetPosition) - SkyBottomRadiusKm());
    const float mie = exp(atmosphereMieScattering.w * height);
    const float ray = exp(atmosphereRayleigh.w * height);
    const float ozone = saturate(height < atmosphereAbsorption.w
                                     ? atmosphereAbsorptionDensity.y * height + atmosphereAbsorptionDensity.x
                                     : atmosphereAbsorptionDensity.w * height + atmosphereAbsorptionDensity.z);
    SkyMedium medium;
    medium.scatteringMie = atmosphereMieScattering.xyz * mie;
    medium.scatteringRay = atmosphereRayleigh.xyz * ray;
    medium.scattering = medium.scatteringMie + medium.scatteringRay;
    medium.extinction = atmosphereMieExtinction.xyz * mie + medium.scatteringRay + atmosphereAbsorption.xyz * ozone;
    return medium;
}

// IntegrateSingleScatteredLuminance 입력이다(광원 하나 — SECOND_ATMOSPHERE_LIGHT 끔).
struct SkyIntegration {
    // 가변 표본(제곱 분포)인가와 고정 표본 수, 가변 최소·최대, 거리 역수다.
    bool variableSampling;
    float sampleCount;
    float minSampleCount;
    float maxSampleCount;
    float distanceToMaxInv;
    bool ground;
    bool mieRayPhase;
    bool useTransmittance;
    bool useMultiScattering;
    float3 lightDirection;
    float3 lightIlluminance;
    float viewDistanceScale;
    float maxTraceKm;
};

struct SkyIntegrationResult {
    float3 luminance;
    float3 opticalDepth;
    float3 transmittance;
    float3 multiScatteringAsOne;
};

SkyIntegration SkyDefaultIntegration() {
    SkyIntegration input;
    input.variableSampling = false;
    input.sampleCount = 0.0;
    input.minSampleCount = 0.0;
    input.maxSampleCount = 0.0;
    input.distanceToMaxInv = 0.0;
    input.ground = false;
    input.mieRayPhase = false;
    input.useTransmittance = false;
    input.useMultiScattering = false;
    input.lightDirection = float3(0.0, 0.0, 1.0);
    input.lightIlluminance = float3(0.0, 0.0, 0.0);
    input.viewDistanceScale = 1.0;
    input.maxTraceKm = SkyDefaultMaxTraceKm;
    return input;
}

// UE IntegrateSingleScatteredLuminance(SkyAtmosphere.usf:448–849 — 깊이 버퍼 제한 없는 경로).
SkyIntegrationResult SkyIntegrate(float3 position, float3 direction, SkyIntegration input) {
    SkyIntegrationResult result;
    result.luminance = float3(0.0, 0.0, 0.0);
    result.opticalDepth = float3(0.0, 0.0, 0.0);
    result.transmittance = float3(1.0, 1.0, 1.0);
    result.multiScatteringAsOne = float3(0.0, 0.0, 0.0);
    const float bottom = SkyBottomRadiusKm();
    const float top = SkyTopRadiusKm();
    if (dot(position, position) <= bottom * bottom) {
        return result;
    }

    const float2 bottomHit = SkyRayIntersectSphere(position, direction, float3(0.0, 0.0, 0.0), bottom);
    const float2 topHit = SkyRayIntersectSphere(position, direction, float3(0.0, 0.0, 0.0), top);
    const bool noBottom = bottomHit.x < 0.0 && bottomHit.y < 0.0;
    const bool noTop = topHit.x < 0.0 && topHit.y < 0.0;
    if (noTop) {
        return result;
    }

    float tBottom = 0.0;
    float tMax = 0.0;
    if (noBottom) {
        tMax = max(topHit.x, topHit.y);
    } else {
        tBottom = max(0.0, min(bottomHit.x, bottomHit.y));
        tMax = tBottom;
    }

    tMax = min(tMax, input.maxTraceKm);
    float sampleCount = input.sampleCount;
    float sampleCountFloor = input.sampleCount;
    float tMaxFloor = tMax;
    if (input.variableSampling) {
        sampleCount = lerp(input.minSampleCount, input.maxSampleCount, saturate(tMax * input.distanceToMaxInv));
        sampleCountFloor = floor(sampleCount);
        tMaxFloor = tMax * sampleCountFloor / sampleCount;
    }

    float dt = tMax / sampleCount;
    const float cosTheta = dot(input.lightDirection, direction);
    const float miePhase = SkyHenyeyGreensteinPhase(atmospherePlanetKm.w, -cosTheta);
    const float rayleighPhase = SkyRayleighPhase(cosTheta);
    float3 luminance = float3(0.0, 0.0, 0.0);
    float3 throughput = float3(1.0, 1.0, 1.0);
    float3 opticalDepth = float3(0.0, 0.0, 0.0);
    [loop] for (float sampleIndex = 0.0; sampleIndex < sampleCount; sampleIndex += 1.0) {
        float t = 0.0;
        if (input.variableSampling) {
            float t0 = sampleIndex / sampleCountFloor;
            float t1 = (sampleIndex + 1.0) / sampleCountFloor;
            t0 = t0 * t0;
            t1 = t1 * t1;
            t0 = tMaxFloor * t0;
            t1 = t1 > 1.0 ? tMax : tMaxFloor * t1;
            t = t0 + (t1 - t0) * SkySampleOffset;
            dt = t1 - t0;
        } else {
            t = tMax * (sampleIndex + SkySampleOffset) / sampleCount;
        }

        const float3 samplePosition = position + direction * t;
        const float height = length(samplePosition);
        const SkyMedium medium = SkySampleMedium(samplePosition);
        const float3 sampleOpticalDepth = medium.extinction * (dt * input.viewDistanceScale);
        const float3 sampleTransmittance = exp(-sampleOpticalDepth);
        opticalDepth += sampleOpticalDepth;
        const float3 up = samplePosition / height;
        const float lightZenithCos = dot(input.lightDirection, up);
        // LUT 표본은 분기로 감싼다(입력이 상수라 쓰지 않는 LUT 자원은 컴파일 결과에서 빠진다).
        float3 transmittanceToLight = float3(0.0, 0.0, 0.0);
        if (input.useTransmittance) {
            transmittanceToLight = SkySampleTransmittance(lightZenithCos, height);
        }

        float3 phaseTimesScattering = medium.scattering * (1.0 / (4.0 * Pi));
        if (input.mieRayPhase) {
            phaseTimesScattering = medium.scatteringMie * miePhase + medium.scatteringRay * rayleighPhase;
        }

        float3 multiScattered = float3(0.0, 0.0, 0.0);
        if (input.useMultiScattering) {
            multiScattered = SkySampleMultiScattering(samplePosition, lightZenithCos);
        }

        const float planetT =
            SkyRaySphereIntersectNearest(samplePosition, input.lightDirection, up * SkyPlanetRadiusOffsetKm, bottom);
        const float planetShadow = planetT >= 0.0 ? 0.0 : 1.0;
        const float3 source =
            input.lightIlluminance * (transmittanceToLight * phaseTimesScattering * planetShadow +
                                      multiScattered * medium.scattering);
        const float3 safeExtinction = max(medium.extinction, SkyMinExtinction);
        result.multiScatteringAsOne += throughput * medium.scattering * dt;
        const float3 integrated = (source - source * sampleTransmittance) / safeExtinction;
        luminance += throughput * integrated;
        throughput *= sampleTransmittance;
    }

    if (input.ground && tMax == tBottom) {
        const float3 groundPosition = position + direction * tBottom;
        const float height = length(groundPosition);
        const float3 up = groundPosition / height;
        const float lightZenithCos = dot(input.lightDirection, up);
        const float3 transmittanceToLight = SkySampleTransmittance(lightZenithCos, height);
        const float nDotL = saturate(dot(up, input.lightDirection));
        luminance += input.lightIlluminance * transmittanceToLight * throughput * atmosphereGroundAlbedo.xyz *
                     (nDotL / Pi);
    }

    result.luminance = luminance;
    result.opticalDepth = opticalDepth;
    result.transmittance = throughput;
    return result;
}

// sky view 기준 축 local 방향이다(Forward, Left, Up).
float3 SkyToReferential(float3 direction) {
    return float3(dot(atmosphereReferentialForward.xyz, direction), dot(atmosphereReferentialLeft.xyz, direction),
                  dot(atmosphereReferentialUp.xyz, direction));
}

// UE UvToSkyViewLutParams(정확한 acos — CPU ComputeSkyViewLutDirection).
float3 SkyViewLutDirection(float2 uv, float viewHeight) {
    const float bottom = SkyBottomRadiusKm();
    const float u = SkySubToUnit(uv.x, float(SkyViewLutSize.x));
    const float v = SkySubToUnit(uv.y, float(SkyViewLutSize.y));
    const float horizon = sqrt(viewHeight * viewHeight - bottom * bottom);
    const float cosBeta = horizon / viewHeight;
    const float beta = acos(cosBeta);
    const float zenithHorizonAngle = Pi - beta;
    float viewZenithAngle = 0.0;
    if (v < 0.5) {
        float coord = 1.0 - 2.0 * v;
        coord *= coord;
        viewZenithAngle = zenithHorizonAngle * (1.0 - coord);
    } else {
        float coord = v * 2.0 - 1.0;
        coord *= coord;
        viewZenithAngle = zenithHorizonAngle + beta * coord;
    }

    const float cosZenith = cos(viewZenithAngle);
    const float sinZenith = sqrt(1.0 - cosZenith * cosZenith) * (viewZenithAngle > 0.0 ? 1.0 : -1.0);
    const float longitude = u * TwoPi;
    const float cosLongitude = cos(longitude);
    const float sinLongitude = sqrt(1.0 - cosLongitude * cosLongitude) * (longitude <= Pi ? 1.0 : -1.0);
    return float3(sinZenith * cosLongitude, sinZenith * sinLongitude, cosZenith);
}

// UE SkyViewLutParamsToUv(정확한 acos·atan2 — CPU ComputeSkyViewLutUv).
float2 SkyViewLutUv(float3 localDirection, float viewHeight) {
    const float bottom = SkyBottomRadiusKm();
    const bool intersectGround = SkyRaySphereIntersectNearest(float3(0.0, 0.0, viewHeight), localDirection,
                                                              float3(0.0, 0.0, 0.0), bottom) >= 0.0;
    const float horizon = sqrt(viewHeight * viewHeight - bottom * bottom);
    const float cosBeta = horizon / viewHeight;
    const float beta = acos(cosBeta);
    const float zenithHorizonAngle = Pi - beta;
    const float viewZenithAngle = acos(clamp(localDirection.z, -1.0, 1.0));
    float v = 0.0;
    if (!intersectGround) {
        float coord = viewZenithAngle / zenithHorizonAngle;
        coord = 1.0 - sqrt(max(0.0, 1.0 - coord));
        v = coord * 0.5;
    } else {
        const float coord = (viewZenithAngle - zenithHorizonAngle) / beta;
        v = sqrt(max(0.0, coord)) * 0.5 + 0.5;
    }

    const float u = (atan2(-localDirection.y, -localDirection.x) + Pi) / TwoPi;
    return float2(SkyUnitToSub(u, float(SkyViewLutSize.x)), SkyUnitToSub(v, float(SkyViewLutSize.y)));
}

// 화면 NDC의 시선 방향이다(근평면 → 안쪽 점 — CPU ScreenDirection).
float3 SkyScreenDirection(float2 ndc) {
    const float4 nearPoint = mul(float4(ndc, SkyNearDeviceDepth, 1.0), clipToTranslatedWorld);
    const float4 midPoint = mul(float4(ndc, SkyMidDeviceDepth, 1.0), clipToTranslatedWorld);
    return normalize(midPoint.xyz / midPoint.w - nearPoint.xyz / nearPoint.w);
}

// 대기 광원 기본 적분 입력이다(광원 0만 산란 — UE SECOND_ATMOSPHERE_LIGHT_ENABLED 0).
SkyIntegration SkyLightIntegration(float3 lightDirection) {
    SkyIntegration input = SkyDefaultIntegration();
    input.mieRayPhase = true;
    input.useTransmittance = true;
    input.useMultiScattering = true;
    input.lightDirection = lightDirection;
    input.lightIlluminance = atmosphereLight0Illuminance.xyz;
    return input;
}

#endif
