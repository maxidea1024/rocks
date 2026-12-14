// 편집 보기 모드다(Docs/Design/Renderer 42절 RN6 — UE EViewModeIndex). 값은 View 상수 viewMode(C++ RenderViewMode)와
// 같다.
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"

static const uint ViewModeLit = 0u;
static const uint ViewModeUnlitValue = 1u;
static const uint ViewModeWireframe = 2u;
static const uint ViewModeDetailLighting = 3u;
static const uint ViewModeLightingOnly = 4u;
static const uint ViewModeReflections = 5u;
// Unlit 보기 모드의 반사율 배율(UE EnvBRDFApproxFullyRough — BasePassPixelShader.usf:1623–1628)이다.
static const float ViewModeUnlitSpecularScale = 0.45;

// Unlit 보기 모드인가(UE UnlitViewmodeMask)다.
bool ViewModeUnlit() {
    return viewMode == ViewModeUnlitValue;
}

// Unlit 보기 모드의 표면 색(발광 제외)이다: 확산 + 0.45·F0. Unlit shading model은 0이다(발광만).
float3 ViewModeUnlitColor(ShadingParameters shading) {
    if (shading.shadingModel == ShadingModelUnlit) {
        return float3(0.0, 0.0, 0.0);
    }

    return shading.diffuseColor + ViewModeUnlitSpecularScale * shading.f0;
}
