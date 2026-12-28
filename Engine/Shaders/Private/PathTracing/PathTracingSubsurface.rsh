// 표면의 빛 가운데 표면 아래를 걸을 몫과 그 매질이다(Docs/Design/RayScene 12.5절, UE GetMaterialSSSInfo와
// AdjustDiffuseSSSContribution). 걷는 계산은 PathTracingWalk.rsh, 경로에 적는 것은 PathTracingWalkEntry.rsh다.
//
// include하기 전에 SUBSURFACE_PROFILE_ATLAS를 정의해야 한다.
//
// 사용 예:
//   const PathSubsurface below = PathSubsurfaceOf(shadingModel, detail.slab, diffuse);
//   if (below.weight > 0.0) { ... below.color, below.radius ... }
#pragma once

#include "/Engine/Private/Layered/LayeredSurfaceTypes.rsh"
#include "/Engine/Private/Shading/SubsurfaceBurley.rsh"
#include "/Engine/Private/Shading/SubsurfacePerPixel.rsh"

// 가장 긴 평균 자유 경로가 이보다 짧으면(cm) 그 비율만큼 확산으로 돌린다. 걸을 때의 하한이기도 하다.
static const float PathSubsurfaceSmallestRadius = 0.02;
// 확산 평균 자유 경로를 평균 자유 경로로 바꾸는 값이다(UE GetMFPFromDMFPApprox).
static const float PathSubsurfaceMeanFreePathScale = 0.6;

struct PathSubsurface {
    float3 color;
    // 평균 자유 경로(cm)다.
    float3 radius;
    float phaseG;
    // 확산 가운데 걷는 비율이다. 0이면 걷지 않는다.
    float weight;
};

// 앞과 뒤로 떠나는 색의 합이 1을 넘지 않게 한다.
void BalancePathColors(inout float3 front, inout float3 back) {
    const float3 sum = front + back;
    const float largest = max(sum.x, max(sum.y, sum.z));
    const float scale = largest > 1.0 ? 1.0 / largest : 1.0;
    front *= scale;
    back *= scale;
}

// profile의 평균 자유 경로(cm)다. 분리형 커널을 쓰는 profile은 0이다.
float3 PathProfileRadius(uint profile, float opacity, float3 color) {
    const SubsurfaceBurleyParameters burley = SubsurfaceBurleyParametersOf(SubsurfaceBurleyRow(profile), opacity);
    const float3 path = burley.diffuseMeanFreePath.rgb * burley.worldUnitScale / SubsurfaceBurleyCmToMm;
    const float3 radius = path * PathSubsurfaceMeanFreePathScale * SubsurfacePerpendicularScalingFactor(color) /
                          SubsurfaceSearchLightScalingFactor3(burley.surfaceAlbedo.rgb);
    return SubsurfaceProfileUsesBurley(profile) ? radius : float3(0.0, 0.0, 0.0);
}

// color는 표면이 되비추는 확산색이다.
PathSubsurface PathSubsurfaceOf(uint shadingModel, LayeredSlab slab, float3 color) {
    PathSubsurface below;
    below.color = color;
    below.radius = float3(0.0, 0.0, 0.0);
    below.phaseG = slab.phaseAnisotropy;
    if (HasLayeredState(slab.state, LayeredStateMeanFreePath)) {
        below.radius = slab.meanFreePath;
    } else if (LayeredScatterKind(slab.state) == LayeredScatterProfile) {
        below.radius = PathProfileRadius(slab.scatterProfile, slab.scatterRadius, color);
    }

    const float longest = max(below.radius.x, max(below.radius.y, below.radius.z));
    // 홍채는 걷지 않는다.
    const float outside = shadingModel == ShadingModelEye ? 1.0 - slab.hazeWeight : 1.0;
    below.weight = any(color > 0.0) ? saturate(longest / PathSubsurfaceSmallestRadius) * outside : 0.0;
    below.radius = max(below.radius, PathSubsurfaceSmallestRadius);
    return below;
}
