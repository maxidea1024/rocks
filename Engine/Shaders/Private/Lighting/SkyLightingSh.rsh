// sky light 조도 SH 평가다(UE GetSkySHDiffuse — 조도 SH 일곱 칸 텍스처 Load). include하는 쪽이
// SKY_LIGHTING_IRRADIANCE(Texture2D<float4>, 7×1)를 정의한다. Lighting/SkyLighting.rsh와 지역 안개
// 볼륨(Fog/LocalFogVolumeCommon.rsh)이 같이 쓴다. SKY_LIGHTING_IRRADIANCE_IN_LIGHT_DATA가 1이면 텍스처 대신 view의
// 광원 데이터(DIRECT_LIGHTING_LIGHT_DATA)에서 capture 행 바로 앞의 여덟 행을 읽는다(Renderer 30.6.12절).
#ifndef ROCKS_SKY_LIGHTING_SH_RSH
#define ROCKS_SKY_LIGHTING_SH_RSH

#if !defined(SKY_LIGHTING_IRRADIANCE)
#error "Define SKY_LIGHTING_IRRADIANCE before including SkyLightingSh.rsh"
#endif

#ifndef SKY_LIGHTING_IRRADIANCE_IN_LIGHT_DATA
#define SKY_LIGHTING_IRRADIANCE_IN_LIGHT_DATA 0
#endif

// 조도의 한 칸(0–6 SH, 7 평균 밝기)이다. 조도는 모두 이 함수로 읽는다: 한 곳이라도 텍스처를 직접 읽으면 광원
// 데이터에서 읽는 pass가 텍스처 자리를 다시 쓴다.
float4 SkyIrradianceTexel(uint texel) {
#if SKY_LIGHTING_IRRADIANCE_IN_LIGHT_DATA
    static const uint SkyIrradianceRowCount = 8u;
    return DIRECT_LIGHTING_LIGHT_DATA[reflectionCaptureParameters.z - SkyIrradianceRowCount + texel];
#else
    return SKY_LIGHTING_IRRADIANCE.Load(int3(texel, 0, 0));
#endif
}

float3 SkyLightingShDiffuse(float3 normal) {
    const float4 n = float4(normal, 1.0);
    const float4 b = n.xyzz * n.yzzx;
    const float c = n.x * n.x - n.y * n.y;
    const float3 intermediate0 = float3(dot(SkyIrradianceTexel(0u), n), dot(SkyIrradianceTexel(1u), n),
                                        dot(SkyIrradianceTexel(2u), n));
    const float3 intermediate1 = float3(dot(SkyIrradianceTexel(3u), b), dot(SkyIrradianceTexel(4u), b),
                                        dot(SkyIrradianceTexel(5u), b));
    const float3 intermediate2 = SkyIrradianceTexel(6u).xyz * c;
    return max(float3(0.0, 0.0, 0.0), intermediate0 + intermediate1 + intermediate2);
}

// L0·L1 항만 평가한 값이다(UE GetSkySHDiffuseSimple — 볼륨 구름 먼 sky light가 방향 0으로 쓴다).
float3 SkyLightingShDiffuseSimple(float3 normal) {
    const float4 n = float4(normal, 1.0);
    const float3 intermediate0 = float3(dot(SkyIrradianceTexel(0u), n), dot(SkyIrradianceTexel(1u), n),
                                        dot(SkyIrradianceTexel(2u), n));
    return max(float3(0.0, 0.0, 0.0), intermediate0);
}

#endif
