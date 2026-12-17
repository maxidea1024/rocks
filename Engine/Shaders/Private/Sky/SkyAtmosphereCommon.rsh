// sky atmosphere 공용 식이다(Docs/Design/Renderer 28.5절 RS5d2 — UE SkyAtmosphere.usf·SkyAtmosphereCommon.ush
// 기본 경로의 옮김). CPU 참조 Renderer/SkyAtmosphere.cpp와 같은 식·같은 LUT 표본(Load bilinear)이고 self-test가
// 둘을 비교한다. 상수는 공유 slot SkyAtmosphere(SkyAtmosphereConstants)다. include하는 쪽이 앞에 Texture2D
// transmittanceLut·multiScatteringLut를 선언한다(파라미터 구조체 생성 원문). 거리는 km다. 구름 그림자(Renderer 44.5d절
// VC4b5)를 읽는 셰이더는 SKY_CLOUD_SHADOW를 정의하고 /Engine/Private/Fog/VolumetricCloudShadowSample.rsh를 먼저
// include한다. 그 헤더 앞에 CLOUD_SKY_AO_MAP도 정의하면 구름 sky AO(44.5e절 VC5b)를 광원 0의 다중 산란 항에 곱한다.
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
    // 소멸의 Mie·Rayleigh·오존 몫이다(44.5f절 VC6a2 — UE ExtinctionMie·Ray·Ozo).
    float3 extinctionMie;
    float3 extinctionRay;
    float3 extinctionOzone;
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
    medium.extinctionMie = atmosphereMieExtinction.xyz * mie;
    medium.extinctionRay = medium.scatteringRay;
    medium.extinctionOzone = atmosphereAbsorption.xyz * ozone;
    return medium;
}

// IntegrateSingleScatteredLuminance 입력이다. 광원 1은 useLight1이 참일 때만 적분한다(28.9절 RS5g2 —
// UE SECOND_ATMOSPHERE_LIGHT_ENABLED 퍼뮤테이션 대신 균일 갈래).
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
    bool useLight1;
    float3 light1Direction;
    float3 light1Illuminance;
    float viewDistanceScale;
    float maxTraceKm;
    // 구름 그림자를 곱하는가와 표본 위치가 sky view 기준 축 local인가다(44.5d절 VC4b5).
    bool cloudShadow;
    bool cloudShadowLocal;
    // Mie만·Rayleigh만 휘도·투과율도 적분하는가다(44.5f절 VC6a2 — UE SEPARATE_MIE_RAYLEIGH_SCATTERING).
    bool separateMieRayleigh;
};

struct SkyIntegrationResult {
    float3 luminance;
    float3 opticalDepth;
    float3 transmittance;
    float3 multiScatteringAsOne;
    // separateMieRayleigh일 때만 의미가 있다(UE LMieOnly·LRayOnly·TransmittanceMieOnly·RayOnly).
    float3 luminanceMie;
    float3 luminanceRay;
    float3 transmittanceMie;
    float3 transmittanceRay;
};

SkyIntegration SkyDefaultIntegration() {
    SkyIntegration input;
    input.variableSampling = false;
    input.sampleCount = 0.0;
    input.minSampleCount = 0.0;
    input.maxSampleCount = 0.0;
    input.distanceToMaxInv = 0.0;
    input.ground = false;
    input.separateMieRayleigh = false;
    input.mieRayPhase = false;
    input.useTransmittance = false;
    input.useMultiScattering = false;
    input.lightDirection = float3(0.0, 0.0, 1.0);
    input.lightIlluminance = float3(0.0, 0.0, 0.0);
    input.useLight1 = false;
    input.light1Direction = float3(0.0, 0.0, 1.0);
    input.light1Illuminance = float3(0.0, 0.0, 0.0);
    input.viewDistanceScale = 1.0;
    input.maxTraceKm = SkyDefaultMaxTraceKm;
    input.cloudShadow = false;
    input.cloudShadowLocal = false;
    return input;
}

// km → cm다.
static const float SkyKilometersToCentimeters = 100000.0;

// sky view 기준 축 local 위치를 world 축으로 돌린다(SkyToReferential의 역 — 기준 축은 정규 직교).
float3 SkyFromReferential(float3 local) {
    return atmosphereReferentialForward.xyz * local.x + atmosphereReferentialLeft.xyz * local.y +
           atmosphereReferentialUp.xyz * local.z;
}

// 표본 한 점(행성 중심 기준 km)에서 대기 광원 light의 행성 그림자 항에 곱할 구름 그림자다(44.5d절 VC4b5 — UE
// SkyAtmosphere.usf:739–742·770–773 saturate(lerp(1, T, 대기 강도))). local 위치는 두 광원 모두 world로 돌린다(UE는
// 광원 1을 SAMPLE_OPAQUE_SHADOW 갈래에서만 돌린다 — 따르지 않음). SKY_CLOUD_SHADOW가 없는 셰이더와 대기 강도 0(맵이
// 없는 광원 포함)은 1이다.
float SkyCloudShadow(SkyIntegration input, uint light, float3 planetPosition) {
    float shadow = 1.0;
#if defined(SKY_CLOUD_SHADOW)
    const float strength = CloudShadowSamplingOf(light).z;
    if (input.cloudShadow && strength > 0.0) {
        const float3 world = input.cloudShadowLocal ? SkyFromReferential(planetPosition) : planetPosition;
        // 하늘 카메라 translated + (world − 카메라 행성 위치) × 1e5(UE 행성 translated 중심 + P × 1e5와 같은 값).
        const float3 translated =
            atmosphereSkyCameraTranslated.xyz + (world - atmosphereCameraPlanetKm.xyz) * SkyKilometersToCentimeters;
        shadow = saturate(lerp(1.0, SampleCloudShadowTransmittance(light, translated), strength));
    }
#endif
    return shadow;
}

// 표본 한 점(행성 중심 기준 km)에서 대기 광원 0의 다중 산란 항에 곱할 구름 sky AO다(44.5e절 VC5b — UE
// SkyAtmosphere.usf:734–738 SAMPLE_CLOUD_SKYAO, 표본 위치는 구름 그림자와 같다). SKY_CLOUD_SHADOW·CLOUD_SKY_AO_MAP이
// 없는 셰이더와 맵이 없는 view는 1이다.
float SkyCloudSkyAo(SkyIntegration input, float3 planetPosition) {
    float occlusion = 1.0;
#if defined(SKY_CLOUD_SHADOW) && defined(CLOUD_SKY_AO_MAP)
    if (input.cloudShadow) {
        const float3 world = input.cloudShadowLocal ? SkyFromReferential(planetPosition) : planetPosition;
        const float3 translated =
            atmosphereSkyCameraTranslated.xyz + (world - atmosphereCameraPlanetKm.xyz) * SkyKilometersToCentimeters;
        occlusion = SampleCloudSkyAoTransmittance(translated);
    }
#endif
    return occlusion;
}

// 표본 한 점에서 광원 하나의 source 항이다(UE IntegrateSingleScatteredLuminance :776 — transmittance·위상·
// 다중 산란·행성 그림자). 위상 값은 광원마다 ray 전체에서 같아 부르는 쪽이 한 번 구한다. cloudShadow는 행성 그림자
// 항에만 곱한다(다중 산란은 단일 산란 뒤 확산광 — UE 주석). multiScatteringOcclusion은 다중 산란 항에 곱한다(44.5e절
// VC5b — 광원 0의 구름 sky AO, 광원 1은 1).
struct SkyLightSource {
    float3 total;
    // Mie·Rayleigh 몫이다(44.5f절 VC6a2 — UE SMieOnly·SRayOnly, 합 = total).
    float3 mie;
    float3 ray;
};

SkyLightSource SkyLightSampleSource(SkyIntegration input, SkyMedium medium, float3 samplePosition, float height,
                                    float3 up, float3 lightDirection, float3 lightIlluminance, float miePhase,
                                    float rayleighPhase, float cloudShadow, float multiScatteringOcclusion) {
    const float lightZenithCos = dot(lightDirection, up);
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
        multiScattered = SkySampleMultiScattering(samplePosition, lightZenithCos) * multiScatteringOcclusion;
    }

    const float planetT =
        SkyRaySphereIntersectNearest(samplePosition, lightDirection, up * SkyPlanetRadiusOffsetKm, SkyBottomRadiusKm());
    const float planetShadow = (planetT >= 0.0 ? 0.0 : 1.0) * cloudShadow;
    SkyLightSource source;
    source.total = lightIlluminance * (transmittanceToLight * phaseTimesScattering * planetShadow +
                                       multiScattered * medium.scattering);
    source.mie = float3(0.0, 0.0, 0.0);
    source.ray = float3(0.0, 0.0, 0.0);
    if (input.separateMieRayleigh) {
        const float uniformPhase = 1.0 / (4.0 * Pi);
        const float3 phaseMie = medium.scatteringMie * (input.mieRayPhase ? miePhase : uniformPhase);
        const float3 phaseRay = medium.scatteringRay * (input.mieRayPhase ? rayleighPhase : uniformPhase);
        source.mie = lightIlluminance *
                     (transmittanceToLight * phaseMie * planetShadow + multiScattered * medium.scatteringMie);
        source.ray = lightIlluminance *
                     (transmittanceToLight * phaseRay * planetShadow + multiScattered * medium.scatteringRay);
    }

    return source;
}

// 지면 한 점의 광원 하나 반사다(UE :823–832 — 행성 그림자 없음).
float3 SkyLightGroundLuminance(float3 groundPosition, float height, float3 up, float3 lightDirection,
                               float3 lightIlluminance, float3 throughput) {
    const float lightZenithCos = dot(lightDirection, up);
    const float3 transmittanceToLight = SkySampleTransmittance(lightZenithCos, height);
    const float nDotL = saturate(dot(up, lightDirection));
    return lightIlluminance * transmittanceToLight * throughput * atmosphereGroundAlbedo.xyz * (nDotL / Pi);
}

// 대기 ray 구간 [0, tMax]의 적분이다(UE IntegrateSingleScatteredLuminance :530–849). tBottom은 지면 교점(없으면
// 0)이다. 반환이 하나다(FXC는 결과 구조체가 커지면 이른 반환을 초기화 안 된 값 사용으로 본다).
SkyIntegrationResult SkyIntegrateSegment(float3 position, float3 direction, SkyIntegration input, float tBottom,
                                         float tMax) {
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
    const float cosTheta1 = dot(input.light1Direction, direction);
    const float miePhase1 = SkyHenyeyGreensteinPhase(atmospherePlanetKm.w, -cosTheta1);
    const float rayleighPhase1 = SkyRayleighPhase(cosTheta1);
    float3 luminance = float3(0.0, 0.0, 0.0);
    float3 throughput = float3(1.0, 1.0, 1.0);
    float3 opticalDepth = float3(0.0, 0.0, 0.0);
    float3 multiScatteringAsOne = float3(0.0, 0.0, 0.0);
    float3 luminanceMie = float3(0.0, 0.0, 0.0);
    float3 luminanceRay = float3(0.0, 0.0, 0.0);
    float3 transmittanceMie = float3(1.0, 1.0, 1.0);
    float3 transmittanceRay = float3(1.0, 1.0, 1.0);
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
        const SkyLightSource source0 = SkyLightSampleSource(
            input, medium, samplePosition, height, up, input.lightDirection, input.lightIlluminance, miePhase,
            rayleighPhase, SkyCloudShadow(input, 0u, samplePosition), SkyCloudSkyAo(input, samplePosition));
        float3 source = source0.total;
        float3 mieSource = source0.mie;
        float3 raySource = source0.ray;
        if (input.useLight1) {
            const SkyLightSource source1 = SkyLightSampleSource(
                input, medium, samplePosition, height, up, input.light1Direction, input.light1Illuminance, miePhase1,
                rayleighPhase1, SkyCloudShadow(input, 1u, samplePosition), 1.0);
            source += source1.total;
            mieSource += source1.mie;
            raySource += source1.ray;
        }

        const float3 safeExtinction = max(medium.extinction, SkyMinExtinction);
        multiScatteringAsOne += throughput * medium.scattering * dt;
        const float3 integrated = (source - source * sampleTransmittance) / safeExtinction;
        luminance += throughput * integrated;
        // Mie만·Rayleigh만(44.5f절 VC6a2 — UE :654–658·:803–808): source는 나누고 throughput·소멸은 전체 값,
        // 투과율은 각자 소멸 + 오존이다.
        if (input.separateMieRayleigh) {
            luminanceMie += throughput * (mieSource - mieSource * sampleTransmittance) / safeExtinction;
            luminanceRay += throughput * (raySource - raySource * sampleTransmittance) / safeExtinction;
            const float scaledDt = dt * input.viewDistanceScale;
            transmittanceMie *= exp(-(medium.extinctionMie + medium.extinctionOzone) * scaledDt);
            transmittanceRay *= exp(-(medium.extinctionRay + medium.extinctionOzone) * scaledDt);
        }

        throughput *= sampleTransmittance;
    }

    if (input.ground && tMax == tBottom) {
        const float3 groundPosition = position + direction * tBottom;
        const float height = length(groundPosition);
        const float3 up = groundPosition / height;
        luminance += SkyLightGroundLuminance(groundPosition, height, up, input.lightDirection, input.lightIlluminance,
                                             throughput);
        if (input.useLight1) {
            luminance += SkyLightGroundLuminance(groundPosition, height, up, input.light1Direction,
                                                 input.light1Illuminance, throughput);
        }
    }

    SkyIntegrationResult result;
    result.luminance = luminance;
    result.opticalDepth = opticalDepth;
    result.transmittance = throughput;
    result.multiScatteringAsOne = multiScatteringAsOne;
    result.luminanceMie = luminanceMie;
    result.luminanceRay = luminanceRay;
    result.transmittanceMie = transmittanceMie;
    result.transmittanceRay = transmittanceRay;
    return result;
}

// UE IntegrateSingleScatteredLuminance(SkyAtmosphere.usf:448–849 — 깊이 버퍼 제한 없는 경로). 행성 안이거나 대기를
// 지나지 않는 ray는 휘도 0·투과율 1이다.
SkyIntegrationResult SkyIntegrate(float3 position, float3 direction, SkyIntegration input) {
    SkyIntegrationResult result;
    result.luminance = float3(0.0, 0.0, 0.0);
    result.opticalDepth = float3(0.0, 0.0, 0.0);
    result.transmittance = float3(1.0, 1.0, 1.0);
    result.multiScatteringAsOne = float3(0.0, 0.0, 0.0);
    result.luminanceMie = float3(0.0, 0.0, 0.0);
    result.luminanceRay = float3(0.0, 0.0, 0.0);
    result.transmittanceMie = float3(1.0, 1.0, 1.0);
    result.transmittanceRay = float3(1.0, 1.0, 1.0);
    const float bottom = SkyBottomRadiusKm();
    const float top = SkyTopRadiusKm();
    if (dot(position, position) > bottom * bottom) {
        const float2 bottomHit = SkyRayIntersectSphere(position, direction, float3(0.0, 0.0, 0.0), bottom);
        const float2 topHit = SkyRayIntersectSphere(position, direction, float3(0.0, 0.0, 0.0), top);
        const bool noBottom = bottomHit.x < 0.0 && bottomHit.y < 0.0;
        const bool noTop = topHit.x < 0.0 && topHit.y < 0.0;
        if (!noTop) {
            float tBottom = 0.0;
            float tMax = 0.0;
            if (noBottom) {
                tMax = max(topHit.x, topHit.y);
            } else {
                tBottom = max(0.0, min(bottomHit.x, bottomHit.y));
                tMax = tBottom;
            }

            result = SkyIntegrateSegment(position, direction, input, tBottom, tMax);
        }
    }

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

// 대기 광원 기본 적분 입력이다(28.9절 RS5g2 — 광원 1은 상수 w가 "있음"일 때만, UE
// SECOND_ATMOSPHERE_LIGHT_ENABLED). 방향은 부르는 쪽 좌표계(sky view LUT는 기준 축 local)다.
SkyIntegration SkyLightIntegration(float3 light0Direction, float3 light1Direction) {
    SkyIntegration input = SkyDefaultIntegration();
    input.mieRayPhase = true;
    input.useTransmittance = true;
    input.useMultiScattering = true;
    input.lightDirection = light0Direction;
    input.lightIlluminance = atmosphereLight0Illuminance.xyz;
    input.useLight1 = atmosphereLight1Illuminance.w > 0.0;
    input.light1Direction = light1Direction;
    input.light1Illuminance = atmosphereLight1Illuminance.xyz;
    return input;
}

#endif
