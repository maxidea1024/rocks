// 볼륨 안개 공통 함수다(Docs/Design/Renderer 40.5b절 VF2 — UE Common.ush ComputeZSliceFromDepth·
// ComputeDepthFromZSlice, HeightFogCommon.ush CombineVolumetricFog). 상수는 공유 slot Fog의 volumetricFog* 칸이다
// (HeightFogConstants). 적분 볼륨은 include하는 셰이더가 VOLUMETRIC_FOG_INTEGRATED로 이름을 준다(적용 함수만).
#ifndef ROCKS_VOLUMETRIC_FOG_COMMON_RSH
#define ROCKS_VOLUMETRIC_FOG_COMMON_RSH

#include "/Engine/Generated/RendererShaders/HeightFogConstants.rsh"
#include "/Engine/Private/Common/TextureLoadFilter.rsh"

// 볼륨 안개를 적용하는가다(꺼지면 나머지 칸은 읽지 않는다).
bool VolumetricFogApplied() {
    return volumetricFogControls.x > 0.0;
}

// view 깊이(cm) → slice다: log2(z·B + O)·S(인자가 0 이하면 0 — near + 9.5보다 가까움).
float VolumetricFogSliceFromDepth(float depth) {
    const float argument = depth * volumetricFogGridZParams.x + volumetricFogGridZParams.y;
    return argument > 0.0 ? log2(argument) * volumetricFogGridZParams.z : 0.0;
}

// slice → view 깊이(cm)다.
float VolumetricFogDepthFromSlice(float slice) {
    return (exp2(slice / volumetricFogGridZParams.z) - volumetricFogGridZParams.y) / volumetricFogGridZParams.x;
}

// 해석 안개가 볼륨 뒤에서만 시작하게 빼는 거리다(UE ExcludeDistance = 원평면 / cos — 카메라 → 수신점 방향과
// view 전방 사이). 볼륨이 꺼졌으면 0이다.
float VolumetricFogExcludeDistance(float3 cameraToReceiver, float3 viewForward) {
    if (!VolumetricFogApplied()) {
        return 0.0;
    }

    const float cosine = dot(normalize(cameraToReceiver), viewForward);
    return cosine > 0.0 ? volumetricFogGridZParams.w / cosine : 0.0;
}

#if defined(VOLUMETRIC_FOG_INTEGRATED)
// 안개(rgb 노출 전 배율 없음, a 투과율)에 볼륨 안개를 얹는다: (VF.rgb + fog.rgb·VF.a, VF.a·fog.a)다(UE
// CombineVolumetricFog — 삼선형, 시작 거리보다 가까우면 볼륨 없음). svPosInView는 view 사각형 기준 픽셀 위치,
// viewDepth는 수신점의 view 깊이, distance는 카메라 → 수신점 거리다. 적분 볼륨은 노출 전 배율이 곱해져
// 있어 나눈다.
float4 CombineVolumetricFog(float4 fog, float2 svPosInView, float viewDepth, float distance) {
    if (!VolumetricFogApplied() || distance < volumetricFogControls.y) {
        return fog;
    }

    const float3 uvw = float3(min(svPosInView * volumetricFogSvPosToVolumeUv.xy, volumetricFogSvPosToVolumeUv.zw),
                              VolumetricFogSliceFromDepth(viewDepth) / float(volumetricFogGridSize.z));
    float4 volume = LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, volumetricFogGridSize.xyz, uvw);
    volume.rgb /= max(preExposure, 1.0e-10);
    return float4(volume.rgb + fog.rgb * volume.a, volume.a * fog.a);
}
#endif

#endif
