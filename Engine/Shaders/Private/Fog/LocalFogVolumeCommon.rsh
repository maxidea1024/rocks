// 지역 안개 볼륨 평가다(Docs/Design/Renderer 40.5e절 LFV1 — UE LocalFogVolumeCommon.ush:168–435). include하는
// 쪽이 LOCAL_FOG_VOLUME_DATA(Buffer<float4> — 머리 float4 넷 + 볼륨마다 일곱)와 LOCAL_FOG_VOLUME_TILES(Buffer<uint>
// — tile마다 (수, 번호…))를 정의하고, sky 항을 쓰려면 SKY_LIGHTING_IRRADIANCE와 Lighting/SkyLightingSh.rsh를 먼저
// include한다. 머리: 0 (tile px, tile 가로 수, tile 칸 수, 볼륨 수), 1 (directional 색, 전역 시작 거리),
// 2 (directional 방향 — 광원 쪽, 0), 3 (sky 색 × volumetric 배율, 0), 4 (볼륨 안개 주입 1·0, 볼륨 안개 최대 밀도,
// tile 세로 수, 볼륨 안개 발광 1·0 — 40.5f절 LFV2)다. CPU 짝은 Renderer/LocalFogVolume.h
// (PackLocalFogVolumeData·EvaluateLocalFogVolume·EvaluateLocalFogVolumeFroxelMedium)다.
#ifndef ROCKS_LOCAL_FOG_VOLUME_COMMON_RSH
#define ROCKS_LOCAL_FOG_VOLUME_COMMON_RSH

#include "/Engine/Private/Common/HenyeyGreenstein.rsh"

#if !defined(LOCAL_FOG_VOLUME_DATA) || !defined(LOCAL_FOG_VOLUME_TILES)
#error "Define LOCAL_FOG_VOLUME_DATA and LOCAL_FOG_VOLUME_TILES before including LocalFogVolumeCommon.rsh"
#endif

static const uint LocalFogVolumeHeaderFloat4Count = 5u;
static const uint LocalFogVolumeInstanceFloat4Count = 7u;
// cm → m(UE CENTIMETER_TO_METER), 높이 적분의 방향 하한·지수 하한(UE 1e-4·−80)이다.
static const float LocalFogVolumeCentimeterToMeter = 0.01;
static const float LocalFogVolumeSafeDirection = 1.0e-4;
static const float LocalFogVolumeMinExponent = -80.0;
// coverage 곱이 1이 되어 log(0)이 되지 않게 한 하한이다(투과율은 0에 가깝다).
static const float LocalFogVolumeMinCombinedTransmittance = 1.0e-30;
// froxel 반경 밀도 보정 지수(UE MaterialSetupCS 0.82)와 froxel 두께 하한(UE 0.0001)이다.
static const float LocalFogVolumeFroxelRadialExponent = 0.82;
static const float LocalFogVolumeFroxelMinThickness = 1.0e-4;

struct LocalFogVolumeInstance {
    float3 center;
    float radius;
    float3 axisX;
    float startDistance;
    float3 axisY;
    float heightOffset;
    float3 axisZ;
    float phaseG;
    float radialExtinction;
    float heightExtinction;
    float heightFalloff;
    float3 albedo;
    float3 emissive;
};

LocalFogVolumeInstance LocalFogVolumeLoad(uint index) {
    const uint base = LocalFogVolumeHeaderFloat4Count + index * LocalFogVolumeInstanceFloat4Count;
    const float4 d0 = LOCAL_FOG_VOLUME_DATA[base];
    const float4 d1 = LOCAL_FOG_VOLUME_DATA[base + 1u];
    const float4 d2 = LOCAL_FOG_VOLUME_DATA[base + 2u];
    const float4 d3 = LOCAL_FOG_VOLUME_DATA[base + 3u];
    const float4 d4 = LOCAL_FOG_VOLUME_DATA[base + 4u];
    const float4 d5 = LOCAL_FOG_VOLUME_DATA[base + 5u];
    const float4 d6 = LOCAL_FOG_VOLUME_DATA[base + 6u];
    LocalFogVolumeInstance volume;
    volume.center = d0.xyz;
    volume.radius = d0.w;
    volume.axisX = d1.xyz;
    volume.startDistance = d1.w;
    volume.axisY = d2.xyz;
    volume.heightOffset = d2.w;
    volume.axisZ = d3.xyz;
    volume.phaseG = d3.w;
    volume.radialExtinction = d4.x;
    volume.heightExtinction = d4.y;
    volume.heightFalloff = d4.z;
    volume.albedo = d5.xyz;
    volume.emissive = d6.xyz;
    return volume;
}

// 반경 밀도 σ(1 − d²)의 단위 구 광학 깊이 × ¾다(UE iquilezles sphere density).
float LocalFogVolumeRadialDepth(float3 startU, float3 dirU, float rayLength, float extinction) {
    float depth = 0.0;
    const float b = dot(dirU, startU);
    const float c = dot(startU, startU) - 1.0;
    const float h = b * b - c;
    if (extinction > 0.0 && h >= 0.0) {
        const float root = sqrt(h);
        const float length0 = max(-b - root, 0.0);
        const float length1 = min(max(-b + root, 0.0), rayLength);
        const float integral0 = -(c * length0 + b * length0 * length0 + length0 * length0 * length0 / 3.0);
        const float integral1 = -(c * length1 + b * length1 * length1 + length1 * length1 * length1 / 3.0);
        depth = max(0.0, extinction * (integral1 - integral0) * 0.75);
    }

    return depth;
}

// 높이 밀도 σ·exp(−falloff·(z − offset))의 단위 구 광학 깊이다(UE 재구성 식 — 지수 하한 −80).
float LocalFogVolumeHeightDepth(float3 startU, float3 dirU, float rayLength, float extinction, float falloff, float offset) {
    float depth = 0.0;
    if (extinction > 0.0) {
        const float startHeight = startU.z - offset;
        const float directionSign = dirU.z >= 0.0 ? 1.0 : -1.0;
        const float safeDirection = abs(dirU.z) < LocalFogVolumeSafeDirection ? LocalFogVolumeSafeDirection * directionSign : dirU.z;
        const float factor0 = max(LocalFogVolumeMinExponent, startHeight * falloff);
        const float factor1 = safeDirection * rayLength * falloff;
        depth = (extinction / (falloff * safeDirection)) * (exp(-factor0) - exp(-(factor0 + factor1)));
    }

    return depth;
}

// 볼륨 하나의 (휘도, 투과율)이다(UE GetLFVInstanceContribution — 노출 전 배율 없음). excludeDistance(cm)는 볼륨
// 안개가 덮는 앞 구간이다(40.5f절 LFV2 — 볼륨 주입이 아니면 0).
float4 LocalFogVolumeInstanceContribution(LocalFogVolumeInstance volume, float3 rayDirection, float depthDistance,
                                          float globalStart, float3 lightColor, float3 toLight, float3 skyColor,
                                          float excludeDistance) {
    float4 result = float4(0.0, 0.0, 0.0, 1.0);
    const float inverseRadius = 1.0 / volume.radius;
    const float3 toCamera = -volume.center;
    const float3 rayPosU = float3(dot(toCamera, volume.axisX), dot(toCamera, volume.axisY), dot(toCamera, volume.axisZ)) * inverseRadius;
    const float3 rayDirU =
        normalize(float3(dot(rayDirection, volume.axisX), dot(rayDirection, volume.axisY), dot(rayDirection, volume.axisZ)));
    float2 hit = float2(-1.0, -1.0);
    const float b = dot(rayDirU, rayPosU);
    const float c = dot(rayPosU, rayPosU) - 1.0;
    const float h = b * b - c;
    if (h >= 0.0) {
        const float root = sqrt(h);
        hit = float2(-b - root, -b + root);
    }

    const float start = max(globalStart, volume.startDistance) * inverseRadius;
    const float depthU = depthDistance * inverseRadius;
    hit = min(max(float2(start, start), hit), float2(depthU, depthU));
    // 볼륨 안개 구간은 깊이로 자른 뒤 민다(UE와 같은 순서 — 깊이가 더 가까우면 길이 0).
    const float excludeU = excludeDistance * inverseRadius;
    const bool ahead = hit.x > 0.0 || hit.y > 0.0;
    hit = max(hit, float2(excludeU, excludeU));
    const float rayLength = max(0.0, abs(hit.y - hit.x));
    if (ahead && rayLength > 0.0) {
        const float3 startU = rayPosU + rayDirU * hit.x;
        const float radialDepth = LocalFogVolumeRadialDepth(startU, rayDirU, rayLength, volume.radialExtinction);
        const float heightDepth =
            LocalFogVolumeHeightDepth(startU, rayDirU, rayLength, volume.heightExtinction, volume.heightFalloff, volume.heightOffset);
        // 두 광학 깊이를 coverage로 합친다(UE 참조 경로 — 높이 소멸이 0이면 보이지 않는다).
        const float combined =
            max(1.0 - (1.0 - exp(-radialDepth)) * (1.0 - exp(-heightDepth)), LocalFogVolumeMinCombinedTransmittance);
        const float transmittance = exp(log(combined) * volume.radius * LocalFogVolumeCentimeterToMeter);
        float3 inScattering = lightColor * HenyeyGreensteinPhase(-volume.phaseG, dot(rayDirection, toLight));
#if defined(SKY_LIGHTING_IRRADIANCE)
        if (any(skyColor > float3(0.0, 0.0, 0.0))) {
            inScattering += skyColor * SkyLightingShDiffuse(rayDirection * -volume.phaseG);
        }
#endif
        inScattering = inScattering * volume.albedo + volume.emissive;
        result = float4(inScattering * (1.0 - transmittance), transmittance);
    }

    return result;
}

// view 픽셀(view 사각형 기준)의 지역 안개 볼륨 (휘도, 투과율)이다. tile 목록 순서(뒤 → 앞)로 L = L·Tᵢ + Lᵢ, T = T·Tᵢ다.
// volumetricFogExcludeDistance는 볼륨 안개 제외 거리(cm — 볼륨 안개가 없으면 0)다. 볼륨 주입일 때만 뺀다.
float4 LocalFogVolumeContribution(uint2 viewPixel, float3 rayDirection, float depthDistance,
                                  float volumetricFogExcludeDistance) {
    const float4 h0 = LOCAL_FOG_VOLUME_DATA[0u];
    const float4 h1 = LOCAL_FOG_VOLUME_DATA[1u];
    const float4 h2 = LOCAL_FOG_VOLUME_DATA[2u];
    const float4 h3 = LOCAL_FOG_VOLUME_DATA[3u];
    const float4 h4 = LOCAL_FOG_VOLUME_DATA[4u];
    const float excludeDistance = h4.x > 0.5 ? volumetricFogExcludeDistance : 0.0;
    float3 luminance = float3(0.0, 0.0, 0.0);
    float transmittance = 1.0;
    if (uint(h0.w) > 0u) {
        const uint tileSize = max(uint(h0.x), 1u);
        const uint tilesX = uint(h0.y);
        const uint stride = uint(h0.z);
        const uint2 tile = viewPixel / tileSize;
        const uint base = (tile.y * tilesX + tile.x) * stride;
        const uint tileCount = LOCAL_FOG_VOLUME_TILES[base];
        [loop] for (uint index = 0u; index < tileCount; ++index) {
            const uint volumeIndex = LOCAL_FOG_VOLUME_TILES[base + 1u + index];
            const float4 contribution = LocalFogVolumeInstanceContribution(LocalFogVolumeLoad(volumeIndex), rayDirection,
                                                                           depthDistance, h1.w, h1.xyz, h2.xyz, h3.xyz,
                                                                           excludeDistance);
            luminance = luminance * contribution.a + contribution.rgb;
            transmittance *= contribution.a;
        }
    }

    return float4(luminance, transmittance);
}

// 볼륨 안개 froxel 하나의 지역 안개 매질이다(40.5f절 LFV2 — UE VolumetricFog.usf MaterialSetupCS
// USE_LOCAL_FOG_VOLUMES).
struct LocalFogVolumeMedium {
    float3 scattering;
    float extinction;
    float3 emissive;
};

// 볼륨 안개에 지역 안개를 주입하는가(머리 4.x)와 볼륨이 있는가다.
bool LocalFogVolumeInVolumetricFog() {
    return LOCAL_FOG_VOLUME_DATA[4u].x > 0.5 && uint(LOCAL_FOG_VOLUME_DATA[0u].w) > 0u;
}

// viewPixel은 froxel 위치를 view 사각형 픽셀로 투영한 값, position은 그 translated world 위치(카메라 원점),
// frontDistance·backDistance는 같은 xy의 froxel 앞·뒤 면까지 카메라 거리(cm)다. 소멸은 1/cm다.
LocalFogVolumeMedium LocalFogVolumeFroxelMedium(float2 viewPixel, float3 position, float frontDistance,
                                                float backDistance) {
    LocalFogVolumeMedium medium;
    medium.scattering = float3(0.0, 0.0, 0.0);
    medium.extinction = 0.0;
    medium.emissive = float3(0.0, 0.0, 0.0);
    const float4 h0 = LOCAL_FOG_VOLUME_DATA[0u];
    const float4 h1 = LOCAL_FOG_VOLUME_DATA[1u];
    const float4 h4 = LOCAL_FOG_VOLUME_DATA[4u];
    if (backDistance > h1.w) {
        const uint tileSize = max(uint(h0.x), 1u);
        const int2 tileLimit = int2(max(int(h0.y), 1), max(int(h4.z), 1)) - int2(1, 1);
        const int2 tile = clamp(int2(floor(viewPixel / float(tileSize))), int2(0, 0), tileLimit);
        const uint base = (uint(tile.y) * uint(h0.y) + uint(tile.x)) * uint(h0.z);
        const uint tileCount = LOCAL_FOG_VOLUME_TILES[base];
        const float thickness = max(LocalFogVolumeFroxelMinThickness, backDistance - frontDistance);
        [loop] for (uint index = 0u; index < tileCount; ++index) {
            const LocalFogVolumeInstance volume = LocalFogVolumeLoad(LOCAL_FOG_VOLUME_TILES[base + 1u + index]);
            const float start = max(h1.w, volume.startDistance);
            if (backDistance >= start) {
                // 시작 면이 froxel 안이면 그 뒤 몫만큼 밀도를 줄인다(UE SoftDensityScale — 계단 줄임).
                const float soft = frontDistance < start && start < backDistance ? (backDistance - start) / thickness : 1.0;
                const float3 offset = position - volume.center;
                const float3 unitPosition =
                    float3(dot(offset, volume.axisX), dot(offset, volume.axisY), dot(offset, volume.axisZ)) / volume.radius;
                const float fade = saturate(1.0 - length(unitPosition));
                float heightExtinction = 0.0;
                float radialExtinction = 0.0;
                if (fade > 0.0) {
                    heightExtinction =
                        volume.heightExtinction * exp(-volume.heightFalloff * (unitPosition.z - volume.heightOffset));
                    radialExtinction = volume.radialExtinction * pow(fade, LocalFogVolumeFroxelRadialExponent);
                }

                // 두 투과율을 coverage 곱으로 합친 소멸이다(UE −log(A − A·B + B)).
                const float factorA = exp(-heightExtinction);
                const float factorB = exp(-radialExtinction);
                const float combined = max(0.0, -log(factorA - factorA * factorB + factorB));
                const float extinction = min(h4.y, combined * LocalFogVolumeCentimeterToMeter) * soft;
                medium.scattering += extinction * volume.albedo;
                medium.extinction += extinction;
                if (h4.w > 0.5) {
                    medium.emissive += extinction * volume.emissive;
                }
            }
        }
    }

    return medium;
}

#endif
