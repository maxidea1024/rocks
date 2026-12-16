// 볼륨 구름 그림자 맵 표본이다(Docs/Design/Renderer 44.5d절 VC4b — UE VolumetricCloudCommon.ush:54–68
// GetCloudVolumetricShadow). 맵은 RGBA16Float (앞 깊이 km, 평균 소멸 1/m, 최대 광학 깊이)이고 bilinear·clamp로 읽는다.
// 포함하는 셰이더는 공유 slot CloudShadowSampling 상수(/Engine/Generated/RendererShaders/CloudShadowSamplingConstants.rsh)와
// 파라미터 구조체의 cloudShadowMaps 묶음(cloudShadowMaps_map0·cloudShadowMaps_map1과 짝 샘플러)을 먼저 선언해야 한다. 맵이
// 없는 광원(있음 0)은 광학 깊이 0·투과율 1이다. CPU 참조는 Renderer/VolumetricCloudShadow.h SampleVolumetricCloudShadow다.
#pragma once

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
    if (light == 0u) {
        if (cloudShadowSampling0.w > 0.0) {
            const float3 clip = CloudShadowSampleClip(cloudShadowTranslatedToClip0, translated);
            const float3 texel = cloudShadowMaps_map0.SampleLevel(cloudShadowMaps_map0Sampler, clip.xy, 0.0).rgb;
            opticalDepth = CloudShadowSampleOpticalDepthOf(texel, clip.z, cloudShadowSampling0.x);
        }
    } else if (cloudShadowSampling1.w > 0.0) {
        const float3 clip = CloudShadowSampleClip(cloudShadowTranslatedToClip1, translated);
        const float3 texel = cloudShadowMaps_map1.SampleLevel(cloudShadowMaps_map1Sampler, clip.xy, 0.0).rgb;
        opticalDepth = CloudShadowSampleOpticalDepthOf(texel, clip.z, cloudShadowSampling1.x);
    }

    return opticalDepth;
}

// 대기 광원 light(0·1)의 투과율 saturate(exp(−광학 깊이))다.
float SampleCloudShadowTransmittance(uint light, float3 translated) {
    return saturate(exp(-SampleCloudShadowOpticalDepth(light, translated)));
}

// 정점 경로 표지(상수 cloudShadowLights.w의 비트 — C++ Renderer/VolumetricCloudShadow.h
// CloudShadowVertexTranslucent·CloudShadowVertexWater와 같다)다.
static const uint CloudShadowVertexTranslucentBit = 1u;
static const uint CloudShadowVertexWaterBit = 2u;

// 정점 구름 그림자다(Renderer 44.5d절 VC4b3b — UE BasePassVertexShader.usf:212–232). pass 표지 passBit가
// 켜져 있고 대표 맵 번호(cloudShadowLights.z)가 0 이상이면 lerp(1, 투과율, 그 광원의 표면 강도), 아니면
// 1이다. 위치는 정점 translated 위치(WPO 포함)다.
float SampleCloudShadowVertex(uint passBit, float3 translated) {
    float cloud = 1.0;
    const uint passes = (uint)(cloudShadowLights.w + 0.5);
    if ((passes & passBit) != 0u && cloudShadowLights.z >= 0.0) {
        if (cloudShadowLights.z < 0.5) {
            cloud = lerp(1.0, SampleCloudShadowTransmittance(0u, translated), cloudShadowSampling0.y);
        } else {
            cloud = lerp(1.0, SampleCloudShadowTransmittance(1u, translated), cloudShadowSampling1.y);
        }
    }

    return cloud;
}
