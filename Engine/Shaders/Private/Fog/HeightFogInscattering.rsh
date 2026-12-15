// 안개 inscattering 색이다(Docs/Design/Renderer 40.5b절 VF2r — UE HeightFogCommon.ush ComputeInscatteringColor, inscattering
// cubemap 없음, 대기 하늘 ambient 켬). 해석 안개(Fog/HeightFog.rsh)와 볼륨 안개 덮어쓰기 sky(Fog/VolumetricFog.rsf)가 같이
// 쓴다. 상수는 공유 slot Fog(HeightFogConstants)이고, 먼 하늘빛 LUT skyDistantLightLut(1×1)는 include하는 셰이더의
// 파라미터가 먼저 선언한다.
#ifndef ROCKS_HEIGHT_FOG_INSCATTERING_RSH
#define ROCKS_HEIGHT_FOG_INSCATTERING_RSH

#include "/Engine/Generated/RendererShaders/HeightFogConstants.rsh"

// 안개 색 + 하늘 ambient(대기 heightFogContribution × 색 배율 × 먼 하늘빛 — 대기가 없으면 ambient 상수 0)다.
float3 HeightFogInscatteringColor() {
    return exponentialFogColorParameter.xyz + skyAtmosphereAmbient.xyz * skyDistantLightLut.Load(int3(0, 0, 0)).xyz;
}

#endif
