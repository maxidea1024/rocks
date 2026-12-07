// sky atmosphere 공용 식이다(Docs/Design/Renderer 28.5절 RS5d2 — UE SkyAtmosphere.usf·SkyAtmosphereCommon.ush
// 기본 경로의 옮김). CPU 참조 Renderer/SkyAtmosphere.cpp와 같은 식·같은 LUT 표본(Load bilinear)이고 self-test가
// 둘을 비교한다. 상수는 공유 slot SkyAtmosphere(SkyAtmosphereConstants)다. include하는 쪽이 앞에 Texture2D
// transmittanceLut·multiScatteringLut를 선언한다(파라미터 구조체 생성 원문). 거리는 km다.
#ifndef ROCKS_SKY_ATMOSPHERE_COMMON_RSH
#define ROCKS_SKY_ATMOSPHERE_COMMON_RSH

#include "/Engine/Private/Sky/SkyAtmosphereBase.rsh"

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
