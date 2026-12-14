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
// 화면 축은 2차 B-스플라인으로 복원해 셀 경계에서 밝기 기울기가 끊기지 않게 한다.
// 깊이는 적분된 두 슬라이스 사이만 보간해 수신점 뒤의 빛이 섞이지 않게 한다.
float4 ReconstructIntegratedFog(float3 uvw) {
    const int3 limit = int3(volumetricFogGridSize.xyz) - 1;
    const float3 p = uvw * float3(volumetricFogGridSize.xyz) - 0.5;
    const int2 center = int2(floor(p.xy + 0.5));
    const float2 d = p.xy - float2(center);
    const float2 lo = 0.5 * (0.5 - d) * (0.5 - d);
    const float2 hi = 0.5 * (0.5 + d) * (0.5 + d);
    const float3 wx = float3(lo.x, 0.75 - d.x * d.x, hi.x);
    const float3 wy = float3(lo.y, 0.75 - d.y * d.y, hi.y);
    const int z = int(floor(p.z));
    const int front = clamp(z, 0, limit.z);
    const int back = clamp(z + 1, 0, limit.z);
    float4 result = 0.0;
    [unroll] for (int y = 0; y < 3; ++y) {
        [unroll] for (int x = 0; x < 3; ++x) {
            const int2 xy = clamp(center + int2(x, y) - 1, int2(0, 0), limit.xy);
            const float4 a = VOLUMETRIC_FOG_INTEGRATED.Load(int4(xy, front, 0));
            const float4 b = VOLUMETRIC_FOG_INTEGRATED.Load(int4(xy, back, 0));
            result += wx[x] * wy[y] * lerp(a, b, frac(p.z));
        }
    }

    return result;
}

// 안개(rgb 노출 전 배율 없음, a 투과율)에 볼륨 안개를 얹는다: (VF.rgb + fog.rgb·VF.a, VF.a·fog.a)다(UE
// CombineVolumetricFog, 시작 거리보다 가까우면 볼륨 없음). svPosInView는 view 사각형 기준 픽셀 위치,
// viewDepth는 수신점의 view 깊이, distance는 카메라 → 수신점 거리다. 적분 볼륨은 노출 전 배율이 곱해져
// 있어 나눈다.
float4 CombineVolumetricFog(float4 fog, float2 svPosInView, float viewDepth, float distance) {
    if (!VolumetricFogApplied() || distance < volumetricFogControls.y) {
        return fog;
    }

    const float3 uvw = float3(min(svPosInView * volumetricFogSvPosToVolumeUv.xy, volumetricFogSvPosToVolumeUv.zw),
                              VolumetricFogSliceFromDepth(viewDepth) / float(volumetricFogGridSize.z));
    float4 volume = ReconstructIntegratedFog(uvw);
    volume.rgb /= max(preExposure, 1.0e-10);
    return float4(volume.rgb + fog.rgb * volume.a, volume.a * fog.a);
}
#endif

#endif
