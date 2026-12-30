// 반투명 간접광 볼륨을 만드는 CS들이 함께 쓰는 함수다(Docs/Design/Renderer 37.5p절 4, UE
// LumenTranslucencyVolumeLightingShared.ush). 파라미터 묶음은 RadiaTranslucency이고, CS마다 자기가 쓰는 자원만 묶인다.
//
// root 상수 RadiaTranslucencyRoot: translucencyGrid = (격자의 폭, 높이, slice 수, 광선의 한 변), translucencyControl = (칸 한
// 변의 픽셀 수, 잡음의 프레임, RadiaTranslucencyFlag*, surface cache 한 변의 texel 수), translucencyJitter = (칸 안에서 추적할
// 자리 xyz, 장면 깊이 앞으로 띄울 slice 수 — 음수면 당기지 않는다), translucencyTrace = (광선의 최대 거리(cm), 노출을 곱한
// 밝기의 상한, 당기는 양의 상한(slice), 지난 프레임의 무게), translucencyLeak = (막힌 광선에 더하는 하늘의 비율 rgb, 다 더하는
// 거리(cm)), translucencyFilter = (섞는 축, 앞뒤로 섞는 칸 수, 1 ÷ (2 × 편차²), surface cache의 빛에 곱할 배율)이다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Generated/RendererShaders/RadiaTranslucencyParameters.rsh"
#include "/Engine/Generated/RendererShaders/RadiaTranslucencyConstants.rsh"
#include "/Engine/Private/Radia/RadiaTranslucencyMath.rsh"

bool RadiaTranslucencyHas(uint flag) {
    return (RadiaTranslucencyRoot.translucencyControl.z & flag) != 0u;
}

uint3 RadiaTranslucencyCells() {
    return RadiaTranslucencyRoot.translucencyGrid.xyz;
}

bool RadiaTranslucencyInGrid(uint2 texel) {
    const uint3 cells = RadiaTranslucencyCells();
    return texel.x < cells.x * cells.z && texel.y < cells.y;
}

void StoreRadiaTranslucency(uint3 cell, float3 average, float3 moment, float valid) {
    const uint3 cells = RadiaTranslucencyCells();
    const uint2 texel = RadiaTranslucencyTexelOf(cell, cells);
    radiaTranslucencyTarget[texel] = float4(average, valid);
    radiaTranslucencyTarget[texel + uint2(0u, cells.y)] = float4(moment, 0.0);
}

RadiaTranslucencyLight LoadRadiaTranslucency(uint3 cell) {
    const uint3 cells = RadiaTranslucencyCells();
    const int2 texel = int2(RadiaTranslucencyTexelOf(cell, cells));
    const float4 average = radiaTranslucencyVolume.Load(int3(texel, 0));
    RadiaTranslucencyLight light;
    light.average = average.rgb;
    light.moment = radiaTranslucencyVolume.Load(int3(texel + int2(0, int(cells.y)), 0)).rgb;
    light.valid = average.a;
    return light;
}
