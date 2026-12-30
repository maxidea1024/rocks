// 거리장 시각화에서 아무것도 맞지 않은 광선의 색이다(Docs/Design/Renderer 37.5d·37.5j절).
//
// include하기 전에 SceneConstants와 ViewConstants, 파라미터 묶음의 visualizeSkyCube(convolved cube — trilinear clamp)를
// 선언해야 한다.
#pragma once

#include "/Engine/Private/Lighting/SkyLightingCube.rsh"

float3 DistanceFieldVisualizeMiss(float3 direction) {
    float3 color = float3(0.0, 0.0, 0.0);
    if (SkyLightingPresent()) {
        color = SkyLightingCubeReflection(visualizeSkyCube, visualizeSkyCubeSampler, direction, 0.0);
    }

    return color * preExposure;
}
