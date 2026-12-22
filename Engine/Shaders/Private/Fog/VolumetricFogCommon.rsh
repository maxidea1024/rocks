// 볼륨 안개 공통 함수다(Docs/Design/Renderer 40.5b절 VF2 — UE Common.ush ComputeZSliceFromDepth·
// ComputeDepthFromZSlice, HeightFogCommon.ush CombineVolumetricFog). 상수는 공유 slot Fog의 volumetricFog* 칸이다
// (HeightFogConstants). 적분 볼륨은 include하는 셰이더가 VOLUMETRIC_FOG_INTEGRATED로 이름을 준다(적용 함수만).
#ifndef ROCKS_VOLUMETRIC_FOG_COMMON_RSH
#define ROCKS_VOLUMETRIC_FOG_COMMON_RSH

#include "/Engine/Generated/RendererShaders/HeightFogConstants.rsh"
#include "/Engine/Private/Common/AlphaHoldout.rsh"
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
// 적분 볼륨 표본이다(Renderer 43.5g절 BW6a — UE HeightFogCommon.ush SampleVolumetricFogFiltered, CPU 짝
// SampleVolumetricFogFilteredReference). 품질 0은 Load 삼선형, 1은 xy 3차 B-스플라인(삼선형 4탭 — z는 uvw 그대로),
// 2는 xyz(8탭 — UE처럼 h0.z = uvw.z)다. h1.xy는 UV 상한(volumetricFogSvPosToVolumeUv.zw)으로 자른다. 품질은
// 상수(volumetricFogTemporal.w)라 분기는 view 안에서 같다(UE는 permutation).
float4 SampleVolumetricFogFiltered(float3 uvw, uint quality) {
    const uint3 size = volumetricFogGridSize.xyz;
    // FXC는 값을 돌려주는 함수의 중간 return을 미초기화 경고(X4000)로 볼 수 있어 결과 하나로 모은다.
    float4 result;
    [branch] if (quality == 0u) {
        result = LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, uvw);
    } else {
        const float3 gridSize = float3(size);
        const float3 pixel = uvw * gridSize + 0.5;
        const float3 base = floor(pixel);
        const float3 gradient = pixel - base;
        const float3 oneMinusGradient = 1.0 - gradient;
        const float3 w0 = 1.0 / 6.0 * oneMinusGradient * oneMinusGradient * oneMinusGradient;
        const float3 w1 = 2.0 / 3.0 - 0.5 * gradient * gradient * (2.0 - gradient);
        const float3 w2 = 2.0 / 3.0 - 0.5 * oneMinusGradient * oneMinusGradient * (2.0 - oneMinusGradient);
        const float3 w3 = 1.0 / 6.0 * gradient * gradient * gradient;
        const float3 g0 = w0 + w1;
        const float3 g1 = w2 + w3;
        float3 h0 = ((w1 / g0) - 1.5 + base) / gridSize;
        float3 h1 = ((w3 / g1) + 0.5 + base) / gridSize;
        h1.xy = min(h1.xy, volumetricFogSvPosToVolumeUv.zw);
        h0.z = uvw.z;
        float4 tex000 = LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, h0);
        tex000 = lerp(LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, float3(h1.x, h0.y, h0.z)), tex000, g0.x);
        float4 tex010 = LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, float3(h0.x, h1.y, h0.z));
        tex010 = lerp(LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, float3(h1.x, h1.y, h0.z)), tex010, g0.x);
        tex000 = lerp(tex010, tex000, g0.y);
        result = tex000;
        [branch] if (quality >= 2u) {
            float4 tex001 = LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, float3(h0.x, h0.y, h1.z));
            tex001 = lerp(LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, float3(h1.x, h0.y, h1.z)), tex001, g0.x);
            float4 tex011 = LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, float3(h0.x, h1.y, h1.z));
            tex011 = lerp(LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, size, h1), tex011, g0.x);
            tex001 = lerp(tex011, tex001, g0.y);
            result = lerp(tex001, tex000, g0.z);
        }
    }

    return result;
}

// 안개(rgb 노출 전 배율 없음, a 투과율)에 볼륨 안개를 얹는다: (VF.rgb + fog.rgb·VF.a, VF.a·fog.a)다(UE
// CombineVolumetricFog — 삼선형, 시작 거리보다 가까우면 볼륨 없음). svPosInView는 view 사각형 기준 픽셀 위치,
// viewDepth는 수신점의 view 깊이, distance는 카메라 → 수신점 거리다. 적분 볼륨은 노출 전 배율이 곱해져
// 있어 나눈다. VOLUMETRIC_FOG_FILTERED를 정의한 pass(높이 안개 pass — 43.5g절 BW6a)만 필터 품질을 쓰고
// 나머지(반투명 pass)는 삼선형이다(UE와 같다). 안개 주 pass 숨김(44.5f절 VC6c1 — fogDistances.w)이면 UE처럼
// 받은 안개까지 버리고 (0, 1)이다.
float4 CombineVolumetricFog(float4 fog, float2 svPosInView, float viewDepth, float distance) {
    float4 result = fog;
    if (fogDistances.w > 0.0) {
        result = float4(0.0, 0.0, 0.0, 1.0);
    } else if (VolumetricFogApplied() && distance >= volumetricFogControls.y) {
        const float3 uvw = float3(min(svPosInView * volumetricFogSvPosToVolumeUv.xy, volumetricFogSvPosToVolumeUv.zw),
                                  VolumetricFogSliceFromDepth(viewDepth) / float(volumetricFogGridSize.z));
#if defined(VOLUMETRIC_FOG_FILTERED)
        float4 volume = SampleVolumetricFogFiltered(uvw, volumetricFogTemporal.w);
#else
        float4 volume = LoadTrilinear3D(VOLUMETRIC_FOG_INTEGRATED, volumetricFogGridSize.xyz, uvw);
#endif
        volume.rgb /= max(preExposure, 1.0e-10);
        result = float4(volume.rgb + fog.rgb * volume.a, volume.a * fog.a);
    }

    // 안개 holdout(46.6절 HO3 — UE CombineVolumetricFog HeightFogCommon.ush:576–581, 볼륨 안개가 없어도)은
    // 볼륨 조회와 받은 안개의 색을 버린다(투과 그대로).
    if (HeightFogHoldoutActive()) {
        result.rgb = float3(0.0, 0.0, 0.0);
    }

    return result;
}
#endif

#endif
