// 표면 한 점의 대기 광원 색이다(Docs/Design/Renderer 53.6절 — UE GetAtmosphereTransmittance, 광원
// bPerPixelAtmosphereTransmittance). 광원 데이터에 붙인 기록(float4 여섯 — C++ Renderer/AtmosphereTransmittance.h
// PackAtmosphereTransmittanceRecord)에서 투과율을 바로 적분한다. 투과율 LUT를 읽지 않으므로 조명 pass의 텍스처 자리를 쓰지
// 않는다(표본 수·위치는 LUT CS와 같다). CPU 참조는 EvaluateAtmosphereTransmittanceRecord다. 포함하는 셰이더는 광원 데이터 buffer를
// DIRECT_LIGHTING_LIGHT_DATA로 먼저 정의한다. 거리는 km다.
#ifndef ROCKS_ATMOSPHERE_TRANSMITTANCE_RSH
#define ROCKS_ATMOSPHERE_TRANSMITTANCE_RSH

// 광원 데이터에서 기록 위치가 든 칸(directional 칸 8의 y — 0이면 기록 없음)이다.
static const uint AtmosphereTransmittanceRecordCell = 8u;
static const float AtmosphereTransmittanceSampleCount = 10.0;
static const float AtmosphereTransmittanceSampleOffset = 0.3;
// 지면 바로 위 높이와 대기 꼭대기 안쪽 여유(km — SkyPlanetRadiusOffsetKm과 같다)다.
static const float AtmosphereTransmittanceRadiusOffsetKm = 0.001;
static const float AtmosphereTransmittanceCentimetersToKilometers = 0.00001;

// 중심이 원점인 구와 광선(단위 방향)의 두 근이다. 만나지 않으면 (−1, −1)이다.
float2 AtmosphereTransmittanceSphere(float3 position, float3 direction, float radius) {
    const float b = dot(position, direction);
    const float discriminant = b * b - (dot(position, position) - radius * radius);
    const float root = sqrt(max(discriminant, 0.0));
    return discriminant < 0.0 ? float2(-1.0, -1.0) : float2(-b - root, -b + root);
}

// record는 기록의 첫 float4 위치, translated는 표면의 translated world 위치(cm), toLight는 광원 쪽 단위 벡터다. 반환은
// 우주 색 × 투과율이다. 광원 쪽이 행성에 가리면 0, 지면 아래 표면은 지면 바로 위로 올려 구한다.
float3 AtmosphereTransmittanceColor(uint record, float3 translated, float3 toLight) {
    const float4 colorAndTop = DIRECT_LIGHTING_LIGHT_DATA[record];
    const float4 centerAndBottom = DIRECT_LIGHTING_LIGHT_DATA[record + 1u];
    const float4 rayleigh = DIRECT_LIGHTING_LIGHT_DATA[record + 2u];
    const float4 mie = DIRECT_LIGHTING_LIGHT_DATA[record + 3u];
    const float4 absorption = DIRECT_LIGHTING_LIGHT_DATA[record + 4u];
    const float4 density = DIRECT_LIGHTING_LIGHT_DATA[record + 5u];
    const float bottom = centerAndBottom.w;
    float3 position = translated * AtmosphereTransmittanceCentimetersToKilometers - centerAndBottom.xyz;
    const float ground = bottom + AtmosphereTransmittanceRadiusOffsetKm;
    const float distanceToCenter = length(position);
    if (distanceToCenter < ground) {
        position = distanceToCenter > 0.0 ? position * (ground / distanceToCenter) : float3(0.0, 0.0, ground);
    }

    const float2 planet = AtmosphereTransmittanceSphere(position, toLight, bottom);
    const float2 top = AtmosphereTransmittanceSphere(position, toLight, colorAndTop.w);
    // 대기 안이면 [0, 나가는 점], 밖이면 [들어가는 점, 나가는 점]이다. 대기를 지나지 않으면 길이 0이다.
    const float start = max(top.x, 0.0);
    const float stepKm = max(top.y - start, 0.0) / AtmosphereTransmittanceSampleCount;
    float3 opticalDepth = float3(0.0, 0.0, 0.0);
    [loop] for (float index = 0.0; index < AtmosphereTransmittanceSampleCount; index += 1.0) {
        const float t = start + (index + AtmosphereTransmittanceSampleOffset) * stepKm;
        const float height = max(0.0, length(position + toLight * t) - bottom);
        const float ozone = saturate(height < absorption.w ? density.y * height + density.x
                                                           : density.w * height + density.z);
        opticalDepth += rayleigh.xyz * exp(rayleigh.w * height) + mie.xyz * exp(mie.w * height) +
                        absorption.xyz * ozone;
    }

    const bool blocked = planet.x > 0.0 || planet.y > 0.0;
    return blocked ? float3(0.0, 0.0, 0.0) : colorAndTop.xyz * exp(-opticalDepth * stepKm);
}

// 광원 데이터가 lightDataBase에서 시작하는 directional의 표면 색이다. 기록이 없으면 color(지면 투과율 색) 그대로다.
float3 AtmosphereTransmittanceLightColor(uint lightDataBase, float3 color, float3 translated, float3 toLight) {
    const float record = DIRECT_LIGHTING_LIGHT_DATA[lightDataBase + AtmosphereTransmittanceRecordCell].y;
    float3 result = color;
    if (record > 0.0) {
        result = AtmosphereTransmittanceColor(uint(record + 0.5), translated, toLight);
    }

    return result;
}

#endif
