// Polyte 래스터 셰이더들이 함께 쓰는 자원과 함수다(Docs/Design/Polyte 5.5절, UE NaniteRasterizationCommon.ush).
// 파라미터 묶음은 PolyteRasterParameters다. 소프트웨어와 하드웨어가 같은 정점에서 같은 clip 값을 얻어야 틈이 없으므로
// 정점 계산은 PolyteInstance.rsh 하나이고 모두 precise다.
//
// root 상수 PolyteRaster: polyteRasterSize = (view 픽셀 크기 xy, 보이는 목록의 용량, view 사각형의 시작 x | y << 16)이다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Generated/RendererShaders/PolyteRasterConstants.rsh"
#include "/Engine/Generated/RendererShaders/PolyteRasterParameters.rsh"
#include "/Engine/Private/Polyte/PolyteDeform.rsh"
#include "/Engine/Private/Polyte/PolyteInstance.rsh"
#include "/Engine/Private/Polyte/PolytePage.rsh"
#include "/Engine/Private/Polyte/PolytePose.rsh"
#include "/Engine/Private/Polyte/PolyteVisibility.rsh"

PolyteTransform LoadPolyteTransform(PolyteDrawCluster cluster) {
    const uint view = cluster.view * PolyteViewFloat4Count;
    const uint clip = view + PolyteViewClip;
    return MakePolyteTransform(
        cluster.row, GpuSceneCurrentPositionFloat4, GpuSceneCurrentMatrixFloat4,
        polyteViews[view + PolyteViewCameraHigh].xyz, polyteViews[view + PolyteViewCameraLow].xyz,
        float4x4(polyteViews[clip], polyteViews[clip + 1u], polyteViews[clip + 2u], polyteViews[clip + 3u]));
}
