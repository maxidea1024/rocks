// 볼륨 구름 늦은 안개다(Docs/Design/Renderer 44.5f절 VC6b·VC6h3 — UE VolumetricRenderTarget.usf
// ApplyFogToCloudSampleFromVPosAndDepth :31–82). 합성 PS(VolumetricCloudCompose.rsf)와 재구성 안개 판
// (VolumetricCloudReconstructFog.rsf)이 같은 식으로 구름 표본에 안개를 덮는다. include하는 쪽이 ViewConstants·
// VolumetricCloudConstants와, 늦은 안개 자원 다섯(skyDistantLightLut·volumetricFogIntegrated·localFogVolumeData·
// localFogVolumeTiles·localFogVolumeSkyIrradiance — 파라미터 생성 헤더)을 먼저 include한다. 셋은 height fog pass와
// 같다(height fog·볼륨 안개 삼선형·지역 안개 볼륨).
#ifndef ROCKS_VOLUMETRIC_CLOUD_LATE_FOG_RSH
#define ROCKS_VOLUMETRIC_CLOUD_LATE_FOG_RSH

#include "/Engine/Private/Fog/HeightFog.rsh"
#define VOLUMETRIC_FOG_INTEGRATED volumetricFogIntegrated
#include "/Engine/Private/Fog/VolumetricFogCommon.rsh"
#define SKY_LIGHTING_IRRADIANCE localFogVolumeSkyIrradiance
#include "/Engine/Private/Lighting/SkyLightingSh.rsh"
#define LOCAL_FOG_VOLUME_DATA localFogVolumeData
#define LOCAL_FOG_VOLUME_TILES localFogVolumeTiles
#include "/Engine/Private/Fog/LocalFogVolumeCommon.rsh"

static const float VolumetricCloudLateFogKilometersToCentimeters = 100000.0;
// 방향을 되돌리는 device 깊이(UE GetScreenWorldDir 0.5)다.
static const float VolumetricCloudLateFogDirectionDeviceZ = 0.5;

// 덮개가 있는 표본에 안개를 덮는다(VolumetricCloudLateFog가 표지·덮개를 본 뒤 부른다).
float4 VolumetricCloudLateFogOver(float2 fullResolutionPixel, float depthKm, float4 rgbt, float coverage) {
    const float2 viewUv = (fullResolutionPixel - viewRectMin) * invRenderSize;
    const float2 ndc = float2(viewUv.x * 2.0 - 1.0, 1.0 - viewUv.y * 2.0);
    const float4 directionPoint = mul(float4(ndc, VolumetricCloudLateFogDirectionDeviceZ, 1.0), clipToTranslatedWorld);
    const float3 direction = normalize(directionPoint.xyz / directionPoint.w);
    const float fogDistance = depthKm * VolumetricCloudLateFogKilometersToCentimeters;
    const float3 position = direction * fogDistance;
    const float3 viewForward =
        float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z);
    const float excludeDistance = VolumetricFogExcludeDistance(position, viewForward);
    float4 fog = EvaluateHeightFogExcluding(position, excludeDistance);
    const float4 localFog = LocalFogVolumeContribution(uint2(max(fullResolutionPixel - viewRectMin, float2(0.0, 0.0))),
                                                       direction, fogDistance, excludeDistance);
    const bool localFogIntoVolumetricFog = localFogVolumeData[4u].x > 0.5;
    if (localFogIntoVolumetricFog) {
        fog = float4(localFog.rgb + fog.rgb * localFog.a, localFog.a * fog.a);
    }

    const float4 clip = mul(float4(position, 1.0), translatedWorldToClip);
    const float2 volumeUv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
    fog = CombineVolumetricFog(fog, volumeUv / invRenderSize, clip.w, fogDistance);
    if (!localFogIntoVolumetricFog) {
        fog = float4(localFog.rgb + fog.rgb * localFog.a, localFog.a * fog.a);
    }

    return float4(rgbt.rgb * fog.a + coverage * fog.rgb * preExposure, rgbt.a);
}

// 합성 표본 하나(rgb 노출 곱함, a 투과율)에 그 전체 해상도 픽셀 방향·앞 깊이(km)의 안개를 덮는다(늦은 안개 표지가
// 꺼졌거나 덮개 0이면 그대로). 순서는 UE와 같다: height fog → (볼륨 안개 주입이면) 지역 안개 볼륨 → 볼륨 안개 →
// (아니면) 지역 안개 볼륨.
// 반환은 하나다(FXC — 이른 반환 뒤 [loop] 든 LFV 적분이 오면 X4000으로 본다).
float4 VolumetricCloudLateFog(float2 fullResolutionPixel, float depthKm, float4 rgbt) {
    const float coverage = saturate(1.0 - rgbt.a);
    float4 result = rgbt;
    if (cloudFog.z > 0.0 && coverage > 0.0) {
        result = VolumetricCloudLateFogOver(fullResolutionPixel, depthKm, rgbt, coverage);
    }

    return result;
}

#endif
