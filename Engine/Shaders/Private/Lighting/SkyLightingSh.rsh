// sky light 조도 SH 평가다(UE GetSkySHDiffuse — 조도 SH 일곱 칸 텍스처 Load). include하는 쪽이
// SKY_LIGHTING_IRRADIANCE(Texture2D<float4>, 7×1)를 정의한다. Lighting/SkyLighting.rsh와 지역 안개
// 볼륨(Fog/LocalFogVolumeCommon.rsh)이 같이 쓴다.
#ifndef ROCKS_SKY_LIGHTING_SH_RSH
#define ROCKS_SKY_LIGHTING_SH_RSH

#if !defined(SKY_LIGHTING_IRRADIANCE)
#error "Define SKY_LIGHTING_IRRADIANCE before including SkyLightingSh.rsh"
#endif

float3 SkyLightingShDiffuse(float3 normal) {
    const float4 n = float4(normal, 1.0);
    const float4 b = n.xyzz * n.yzzx;
    const float c = n.x * n.x - n.y * n.y;
    const float3 intermediate0 = float3(dot(SKY_LIGHTING_IRRADIANCE.Load(int3(0, 0, 0)), n), dot(SKY_LIGHTING_IRRADIANCE.Load(int3(1, 0, 0)), n),
                                        dot(SKY_LIGHTING_IRRADIANCE.Load(int3(2, 0, 0)), n));
    const float3 intermediate1 = float3(dot(SKY_LIGHTING_IRRADIANCE.Load(int3(3, 0, 0)), b), dot(SKY_LIGHTING_IRRADIANCE.Load(int3(4, 0, 0)), b),
                                        dot(SKY_LIGHTING_IRRADIANCE.Load(int3(5, 0, 0)), b));
    const float3 intermediate2 = SKY_LIGHTING_IRRADIANCE.Load(int3(6, 0, 0)).xyz * c;
    return max(float3(0.0, 0.0, 0.0), intermediate0 + intermediate1 + intermediate2);
}

// L0·L1 항만 평가한 값이다(UE GetSkySHDiffuseSimple — 볼륨 구름 먼 sky light가 방향 0으로 쓴다).
float3 SkyLightingShDiffuseSimple(float3 normal) {
    const float4 n = float4(normal, 1.0);
    const float3 intermediate0 = float3(dot(SKY_LIGHTING_IRRADIANCE.Load(int3(0, 0, 0)), n), dot(SKY_LIGHTING_IRRADIANCE.Load(int3(1, 0, 0)), n),
                                        dot(SKY_LIGHTING_IRRADIANCE.Load(int3(2, 0, 0)), n));
    return max(float3(0.0, 0.0, 0.0), intermediate0);
}

#endif
