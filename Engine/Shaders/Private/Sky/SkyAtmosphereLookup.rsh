// 대기 LUT 조회와 화면 광선이다(Docs/Design/Renderer 28.5절 RS5d2·53.6절 FU6). LUT를 인자로 받아 하늘 pass,
// 볼륨 구름, 머티리얼 pass(하늘 값 공급)가 같이 쓴다. 화면 광선 함수는 View 상수 clipToTranslatedWorld를 읽으므로
// include하는 셰이더가 View 상수를 먼저 선언한다. 거리는 km다.
#ifndef ROCKS_SKY_ATMOSPHERE_LOOKUP_RSH
#define ROCKS_SKY_ATMOSPHERE_LOOKUP_RSH

#include "/Engine/Private/Sky/SkyAtmosphereBase.rsh"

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

// 화면 점의 하늘 광선 시작 위치(행성 중심 기준 km)다. 원근은 하늘 카메라, 직교는 근평면 위의 점이고 지면 +
// 5 m보다 낮으면 그 높이로 올린다(Renderer 53.6절 — CPU SkyAtmosphereRayStartKm).
float3 SkyPixelRayStart(float2 ndc) {
    float3 start = atmosphereCameraPlanetKm.xyz;
    if (SkyAtmosphereOrthographic()) {
        const float4 nearPoint = mul(float4(ndc, SkyNearDeviceDepth, 1.0), clipToTranslatedWorld);
        start += (nearPoint.xyz / nearPoint.w - atmosphereSkyCameraTranslated.xyz) * 0.00001;
        start *= max(1.0, (SkyBottomRadiusKm() + SkyCameraAboveGroundKm) / length(start));
    }

    return start;
}

// 행성 중심 기준 위치(km)에서 방향(단위 벡터) 쪽 대기 투과율이다(UE GetAtmosphereTransmittance): 행성 구와 만나면
// (근 하나라도 양) 0, 아니면 투과율 LUT 해독 값이다. CPU ComputeSkyAtmosphereTransmittance와 같다.
float3 SkyAtmosphereTransmittanceTo(Texture2D<float4> lut, float3 position, float3 direction) {
    const float2 hit = SkyRayIntersectSphere(position, direction, float3(0.0, 0.0, 0.0), SkyBottomRadiusKm());
    if (hit.x > 0.0 || hit.y > 0.0) {
        return float3(0.0, 0.0, 0.0);
    }

    const float height = length(position);
    const float2 uv = SkyTransmittanceLutUv(height, dot(direction, position / height));
    const float3 encoded = SkySampleLut2D(lut, SkyTransmittanceLutSize, uv).rgb;
    return encoded * encoded;
}

// UE GetLightDiskLuminance(노출 1, 64000 상한). toLight는 광원 쪽 단위 벡터, cosHalfApex는 원반 cos 반각(1이면
// 광원 없음 — 0)이다.
float3 SkyLightDiskLuminance(Texture2D<float4> lut, float3 planetCamera, float3 direction, float3 toLight,
                             float cosHalfApex, float3 diskLuminance) {
    if (SkyRaySphereIntersectNearest(planetCamera, direction, float3(0.0, 0.0, 0.0), SkyBottomRadiusKm()) >= 0.0) {
        return float3(0.0, 0.0, 0.0);
    }

    const float viewDotLight = dot(direction, toLight);
    if (!(viewDotLight > cosHalfApex)) {
        return float3(0.0, 0.0, 0.0);
    }

    const float3 transmittance = SkyAtmosphereTransmittanceTo(lut, planetCamera, direction);
    const float softEdge = saturate(2.0 * (viewDotLight - cosHalfApex) / (1.0 - cosHalfApex));
    return min(transmittance * diskLuminance * softEdge, SkyMaxLightDiskLuminance);
}

// 방향의 하늘 휘도다(sky view LUT × 하늘 휘도 배율, 원반 없음). LUT는 하늘 카메라 높이 하나로 만든다(직교 view도 —
// 53.6절).
float3 SkyViewLuminance(Texture2D<float4> lut, float3 direction) {
    const float2 uv = SkyViewLutUv(SkyToReferential(direction), length(atmosphereCameraPlanetKm.xyz));
    return SkySampleLut2D(lut, SkyViewLutSize, uv).rgb * atmosphereSkyLuminanceFactor.xyz;
}

#endif
