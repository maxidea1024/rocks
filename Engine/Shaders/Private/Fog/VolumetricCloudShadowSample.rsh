// 볼륨 구름 그림자 맵 표본이다(Docs/Design/Renderer 44.5d절 VC4b — UE VolumetricCloudCommon.ush:54–68
// GetCloudVolumetricShadow). 맵은 RGBA16Float (앞 깊이 km, 평균 소멸 1/m, 최대 광학 깊이)이고 bilinear·clamp로 읽는다.
// 포함하는 셰이더는 공유 slot CloudShadowSampling 상수(/Engine/Generated/RendererShaders/CloudShadowSamplingConstants.rsh)와
// 파라미터 구조체의 cloudShadowMaps 묶음(cloudShadowMaps_map0·cloudShadowMaps_map1과 짝 샘플러)을 먼저 선언해야 한다. 맵이
// 없는 광원(있음 0)은 광학 깊이 0·투과율 1이다. CPU 참조는 Renderer/VolumetricCloudShadow.h SampleVolumetricCloudShadow다.
// CLOUD_SHADOW_SAMPLING_BUFFER(float4 buffer 이름)를 정의하면 상수 대신 같은 값을 올린 buffer를 읽는다(44.5d절 VC4b4 —
// GLES uniform 상한을 넘는 볼륨 안개 LightScattering, C++ PackCloudShadowSamplingBuffer 배치).
#pragma once

#if defined(CLOUD_SHADOW_SAMPLING_BUFFER)
// buffer 칸 번호다(행렬 0의 행 넷, 행렬 1의 행 넷, sampling0·1, lights — C++ CloudShadowSamplingBuffer*와 같다).
static const uint CloudShadowSamplingBufferMatrixRows = 4u;
static const uint CloudShadowSamplingBufferSampling = 8u;
static const uint CloudShadowSamplingBufferLights = 10u;

// 대기 광원 light(0·1)의 translated → 맵 clip 행렬이다.
float4x4 CloudShadowTranslatedToClip(uint light) {
    const uint base = light * CloudShadowSamplingBufferMatrixRows;
    return float4x4(CLOUD_SHADOW_SAMPLING_BUFFER[base], CLOUD_SHADOW_SAMPLING_BUFFER[base + 1u],
                    CLOUD_SHADOW_SAMPLING_BUFFER[base + 2u], CLOUD_SHADOW_SAMPLING_BUFFER[base + 3u]);
}

// 대기 광원 light(0·1)의 (far km, 표면 강도, 대기 강도, 있음)다.
float4 CloudShadowSamplingOf(uint light) {
    return CLOUD_SHADOW_SAMPLING_BUFFER[CloudShadowSamplingBufferSampling + light];
}

// (광원 0·1의 view directional 번호, 대표 맵 번호, 정점 pass 표지)다.
float4 CloudShadowLightsValue() {
    return CLOUD_SHADOW_SAMPLING_BUFFER[CloudShadowSamplingBufferLights];
}
#else
float4x4 CloudShadowTranslatedToClip(uint light) {
    return light == 0u ? cloudShadowTranslatedToClip0 : cloudShadowTranslatedToClip1;
}

float4 CloudShadowSamplingOf(uint light) {
    return light == 0u ? cloudShadowSampling0 : cloudShadowSampling1;
}

float4 CloudShadowLightsValue() {
    return cloudShadowLights;
}
#endif

// km → m다.
static const float CloudShadowSampleKilometersToMeters = 1000.0;

// translated 위치의 맵 (u, v, clip z)다(직교 투영이라 w는 1 — UE처럼 나누지 않는다).
float3 CloudShadowSampleClip(float4x4 translatedToClip, float3 translated) {
    const float4 clip = mul(float4(translated, 1.0), translatedToClip);
    return float3(clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5, clip.z);
}

// 맵 texel (앞 깊이 km, 평균 소멸, 최대 광학 깊이)과 clip z·far km의 광학 깊이다(앞 깊이보다 광원 쪽이면 0).
float CloudShadowSampleOpticalDepthOf(float3 texel, float clipZ, float farKm) {
    const float sampleDepthKm = saturate(1.0 - clipZ) * farKm;
    return min(texel.z, texel.y * max(0.0, sampleDepthKm - texel.x) * CloudShadowSampleKilometersToMeters);
}

// 대기 광원 light(0·1)의 광학 깊이다.
float SampleCloudShadowOpticalDepth(uint light, float3 translated) {
    float opticalDepth = 0.0;
    const float4 sampling = CloudShadowSamplingOf(light);
    if (sampling.w > 0.0) {
        const float3 clip = CloudShadowSampleClip(CloudShadowTranslatedToClip(light), translated);
        float3 texel;
        if (light == 0u) {
            texel = cloudShadowMaps_map0.SampleLevel(cloudShadowMaps_map0Sampler, clip.xy, 0.0).rgb;
        } else {
            texel = cloudShadowMaps_map1.SampleLevel(cloudShadowMaps_map1Sampler, clip.xy, 0.0).rgb;
        }

        opticalDepth = CloudShadowSampleOpticalDepthOf(texel, clip.z, sampling.x);
    }

    return opticalDepth;
}

// 대기 광원 light(0·1)의 투과율 saturate(exp(−광학 깊이))다.
float SampleCloudShadowTransmittance(uint light, float3 translated) {
    return saturate(exp(-SampleCloudShadowOpticalDepth(light, translated)));
}

// 대표 directional 광원(view directional 번호 0)의 구름 그림자다(Renderer 44.5d절 VC4b3b·VC4b4 — UE
// SelectedForwardDirectionalLightProxy가 대기 광원이고 맵이 있고 표면 강도 > 0일 때). 대표 맵 번호
// (cloudShadowLights.z)가 0 이상이면 lerp(1, 투과율, 그 광원의 표면 강도), 아니면 1이다.
float SampleCloudShadowRepresentative(float3 translated) {
    float cloud = 1.0;
    const float representative = CloudShadowLightsValue().z;
    if (representative >= 0.0) {
        const uint light = representative < 0.5 ? 0u : 1u;
        cloud = lerp(1.0, SampleCloudShadowTransmittance(light, translated), CloudShadowSamplingOf(light).y);
    }

    return cloud;
}

// 정점 경로 표지(상수 cloudShadowLights.w의 비트 — C++ Renderer/VolumetricCloudShadow.h
// CloudShadowVertexTranslucent·CloudShadowVertexWater와 같다)다.
static const uint CloudShadowVertexTranslucentBit = 1u;
static const uint CloudShadowVertexWaterBit = 2u;

// 정점 구름 그림자다(Renderer 44.5d절 VC4b3b — UE BasePassVertexShader.usf:212–232). pass 표지 passBit가
// 켜져 있으면 대표 광원의 구름 그림자(SampleCloudShadowRepresentative), 아니면 1이다. 위치는 정점
// translated 위치(WPO 포함)다.
float SampleCloudShadowVertex(uint passBit, float3 translated) {
    const uint passes = (uint)(CloudShadowLightsValue().w + 0.5);
    return (passes & passBit) != 0u ? SampleCloudShadowRepresentative(translated) : 1.0;
}
