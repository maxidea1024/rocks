// 메시 pass의 정점을 곡선을 따라 휜다(Docs/Design/Renderer 56.5절). 식은 SplineMeshFormula.rsh다.
//
// 사용 예(정점 셰이더):
//   const SplineMeshValues spline = LoadSplineMesh(instance, false);
//   const float3 bent = SplineMeshDeformPoint(spline, meshPosition);
#pragma once

#include "/Engine/Private/Scene/GpuSceneRead.rsh"

#define SPLINE_MESH_ROW(index) sceneResources_instanceCustomData[index]
#include "/Engine/Private/VertexInput/SplineMeshFormula.rsh"

// 스플라인 메시 행의 값이다(previous면 이전 프레임). instance.spline이 0이 아닌 행에서만 부른다.
SplineMeshValues LoadSplineMesh(GpuSceneInstance instance, bool previous) {
    return LoadSplineMeshValues(instance.spline, previous);
}
