// compute로 그리는 변위 삼각형을 몇으로 나눌지 정한다(Docs/Design/Polyte 13.4.6절, UE NaniteTessellation.ush의 GetTessFactors와
// GetSplitFactors). cluster 래스터와 patch 나누기가 함께 쓴다: 변을 나눠 갖는 두 삼각형이 서로 다른 셰이더에서 그려져도 같은
// 수를 얻도록, 둘 다 WPO와 변위를 더하기 전의 자리를 같은 식으로 구한다.
//
// polyteScene, polyteSkin, polyteAttachments, polyteInstanceCustomData, polytePages, polyteViews, polyteDisplacement를
// 선언하거나 같은 버퍼로 정의하고 include한다. 가상 그림자에 그리면 POLYTE_VIRTUAL_SHADOWS를 1로 정의한다: 줄을 모든 view가 함께
// 쓰므로 변위 값을 view에 맞춘다.
//
// 사용 예:
//   const PolyteDiceBase base = LoadPolyteDiceBase(draw, cluster, displacementRow);
//   const float3 position = PolyteDicePosition(base, cluster, vertexIndex);   // 꼭짓점 셋
//   const uint3 factors = PolyteDiceFactors(base, positions);
//   if (PolyteLargestFactor(factors) <= PolyteImmediatePatchFactor) { ... }   // 바로 그린다
//   else { const uint3 counts = PolyteDiceSplitCounts(factors); ... }         // patch로 나눈다
#pragma once

#include "/Engine/Private/Polyte/PolyteAttributes.rsh"
#include "/Engine/Private/Polyte/PolyteDeform.rsh"
#include "/Engine/Private/Polyte/PolyteDisplacementTable.rsh"
#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolytePose.rsh"
#include "/Engine/Private/Polyte/PolyteTessellation.rsh"
#include "/Engine/Private/Polyte/PolyteTransform.rsh"
#include "/Engine/Shared/PolyteCullLayout.h"
#include "/Engine/Shared/PolyteMaterialRasterLayout.h"

#ifndef POLYTE_VIRTUAL_SHADOWS
#define POLYTE_VIRTUAL_SHADOWS 0
#endif

// 변위가 사라진 거리의 변은 이만큼만 나눈다(UE LowTessMultiple).
static const float PolyteFarDiceScale = 0.25;
// float에서 정수로 바꿔도 넘치지 않는 가장 큰 factor다.
static const float PolyteDiceFactorLimit = 1048576.0;

// cluster 하나의 삼각형을 나누는 데 쓰는 값이다.
struct PolyteDiceBase {
    PolyteTransform transform;
    PolyteDeform deform;
    PolytePose pose;
    PolyteDisplacementUse use;
    // 인스턴스가 가장 크게 늘이는 축의 배율과, 변위가 사라지는 view 깊이(cm)다.
    float scale;
    float farDepth;
};

// view의 카메라에서 잰 자리를 clip 좌표로 옮기는 행렬이다.
float4x4 LoadPolyteViewClip(uint view) {
    const uint clip = view * PolyteViewFloat4Count + PolyteViewClip;
    return float4x4(polyteViews[clip], polyteViews[clip + 1u], polyteViews[clip + 2u], polyteViews[clip + 3u]);
}

// view에 맞춘 변위 값이다. displacementRow는 polyteDisplacement의 줄이다.
PolyteDisplacementUse LoadPolyteViewDisplacement(uint view, uint displacementRow) {
    PolyteDisplacementUse use = LoadPolyteDisplacement(displacementRow);
#if POLYTE_VIRTUAL_SHADOWS
    const uint base = view * PolyteViewFloat4Count;
    const float4x4 toClip = LoadPolyteViewClip(view);
    const float3 up = float3(toClip[0].y, toClip[1].y, toClip[2].y);
    const uint flags = (uint)polyteViews[base + PolyteViewForward].w;
    const float nearDepth = (flags & PolyteViewOrtho) != 0u ? 1.0 : polyteViews[base + PolyteViewCameraHigh].w;
    use = PolyteDisplacementInView(use, 0.5 * length(up) * polyteViews[base + PolyteViewSizes].y, nearDepth);
#endif
    return use;
}

// displacementRow는 polyteDisplacement의 줄이다.
PolyteDiceBase LoadPolyteDiceBase(PolyteDrawCluster draw, PolyteCluster cluster, uint displacementRow) {
    const uint view = draw.view * PolyteViewFloat4Count;
    const float4x4 toClip = LoadPolyteViewClip(draw.view);
    PolyteDiceBase base;
    base.transform = MakePolyteTransform(draw.row, GpuSceneCurrentPositionFloat4, GpuSceneCurrentMatrixFloat4,
                                         polyteViews[view + PolyteViewCameraHigh].xyz,
                                         polyteViews[view + PolyteViewCameraLow].xyz, toClip);
    base.deform = LoadPolyteDeform(draw.row, false);
    base.pose = LoadPolytePose(polyteScene, polyteSkin, polyteAttachments, draw.row, draw.attachment, cluster, false);
    base.use = LoadPolyteViewDisplacement(draw.view, displacementRow);
    base.scale =
        PolyteLargestScale(base.transform.column0.xyz, base.transform.column1.xyz, base.transform.column2.xyz);
    base.farDepth = base.use.displacement.fadeEnd * base.scale;
    return base;
}

// 인스턴스 local 위치(cm — 스킨과 곡선 변형 뒤, WPO와 변위 앞)다.
float3 PolyteDiceLocalPosition(PolyteDiceBase base, PolyteCluster cluster, uint vertexIndex) {
    return DeformPolytePosition(base.deform,
                                LoadPolytePosedPosition(polytePages, polyteSkin, cluster, vertexIndex, base.pose));
}

// 카메라 상대 위치(cm)다.
float3 PolyteDicePosition(PolyteDiceBase base, PolyteCluster cluster, uint vertexIndex) {
    return PolyteTranslatedPosition(base.transform, PolyteDiceLocalPosition(base, cluster, vertexIndex));
}

// 꼭짓점을 미는 인스턴스 local 방향이다.
float3 PolyteDiceLocalNormal(PolyteDiceBase base, PolyteCluster cluster, PolyteAttributeLayout attributes,
                             uint vertexIndex) {
    float3 normal = LoadPolyteVertexFrame(polytePages, attributes, vertexIndex).normal;
    if (PolytePoseMoves(base.pose)) {
        normal = PolytePoseNormal(base.pose,
                                  LoadPolytePoseMatrix(polytePages, polyteSkin, cluster, vertexIndex, base.pose),
                                  normal);
    }

    if (base.deform.bends) {
        const float3 position = LoadPolytePosedPosition(polytePages, polyteSkin, cluster, vertexIndex, base.pose);
        normal = SplineMeshDeformDirection(base.deform.spline,
                                           SplineMeshSliceAtPosition(base.deform.spline, position), normal);
    }

    return normal;
}

// 변마다의 토막 수(1 이상)다. 차례는 꼭짓점 0–1, 1–2, 2–0이고, 두 끝을 바꿔도 같다.
uint3 PolyteDiceFactors(PolyteDiceBase base, float3 positions[3]) {
    const float4x4 toClip = base.transform.toClip;
    const float4 depthAxis = float4(toClip[0].w, toClip[1].w, toClip[2].w, toClip[3].w);
    uint3 factors;
    [unroll]
    for (uint edge = 0u; edge < 3u; ++edge) {
        const float3 first = positions[edge];
        const float3 second = positions[(edge + 1u) % 3u];
        precise const float depth =
            max(min(dot(float4(first, 1.0), depthAxis), dot(float4(second, 1.0), depthAxis)), base.use.nearDepth);
        const float density = depth > base.farDepth ? PolyteFarDiceScale : 1.0;
        precise const float pieces = distance(first, second) / depth * base.use.scale * density;
        factors[edge] = (uint)clamp(ceil(pieces), 1.0, PolyteDiceFactorLimit);
    }

    return factors;
}

// 한 단계에서 변마다 나누는 수다. 나눈 patch는 patch 표의 가장 큰 factor에 들거나 한 번 더 나뉜다.
uint3 PolyteDiceSplitCounts(uint3 factors) {
    return min((factors + PolytePatchTableFactor - 1u) / PolytePatchTableFactor, PolytePatchSplitFactor);
}
