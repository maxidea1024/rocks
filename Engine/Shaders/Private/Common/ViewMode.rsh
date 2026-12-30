// 편집 보기 모드다(Docs/Design/Renderer 42절 RN6 — UE EViewModeIndex). 값은 View 상수 viewMode(C++ RenderViewMode)와
// 같다.
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Common/ViewModeIds.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"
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

// 보기 모드 재정의 값이다(42.5b절 RN6b — UE OverrideDiffuseAndSpecular·LightingOnlyOverride·ReflectionOverride,
// EditorViewportClient.cpp:4669–4692). 확산 = 확산·D.w + D.xyz, 반사율 = F0·S.w + S.xyz다. 나머지 모드는 항등
// (0, 0, 0, 1)이다.
static const float ViewModeDetailDiffuse = 0.3;
static const float ViewModeDetailSpecular = 0.1;

float4 ViewModeDiffuseOverride() {
    if (viewMode == ViewModeDetailLighting || viewMode == ViewModeLightingOnly) {
        return float4(ViewModeDetailDiffuse, ViewModeDetailDiffuse, ViewModeDetailDiffuse, 0.0);
    }

    return viewMode == ViewModeReflections ? float4(0.0, 0.0, 0.0, 0.0) : float4(0.0, 0.0, 0.0, 1.0);
}

float4 ViewModeSpecularOverride() {
    if (viewMode == ViewModeDetailLighting) {
        return float4(ViewModeDetailSpecular, ViewModeDetailSpecular, ViewModeDetailSpecular, 0.0);
    }

    if (viewMode == ViewModeLightingOnly) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    return viewMode == ViewModeReflections ? float4(1.0, 1.0, 1.0, 0.0) : float4(0.0, 0.0, 0.0, 1.0);
}

// 직접광을 더하는가다(UE ReflectionOverride는 직접광을 건너뛴다 — LightRendering.cpp:1458–1460).
bool ViewModeDirectLighting() {
    return viewMode != ViewModeReflections;
}

// 확산·반사율 재정의를 셰이딩 값에 건다(UE base pass·GBuffer 해독 — shading model 조정 뒤). Unlit 모델은 조명이
// 없어 그대로다.
void ApplyViewModeShadingOverride(inout ShadingParameters shading) {
    if (shading.shadingModel == ShadingModelUnlit) {
        return;
    }

    const float4 diffuse = ViewModeDiffuseOverride();
    const float4 specular = ViewModeSpecularOverride();
    shading.diffuseColor = shading.diffuseColor * diffuse.w + diffuse.xyz;
    shading.f0 = shading.f0 * specular.w + specular.xyz;
}

// 보기 모드 재정의를 건 셰이딩 값이다(MakeShadingParameters 뒤 — 조명을 계산하는 호출자가 쓴다).
ShadingParameters MakeViewShadingParameters(SurfaceAttributes surface) {
    ShadingParameters shading = MakeShadingParameters(surface);
    ApplyViewModeShadingOverride(shading);
    return shading;
}

// 머티리얼 거칠기 재정의다(UE GetMaterialRoughness — saturate(R)·Ry + Rx). Reflections만 (0, 0)이고 나머지는
// 손대지 않는다(항등 (0, 1)의 saturate가 Lit 결과를 바꾸지 않게).
void ApplyViewModeSurface(inout SurfaceAttributes surface) {
    if (viewMode == ViewModeReflections) {
        surface.roughness = 0.0;
    }
}

// 불투명 pass의 Lighting Only 발광이다: UE는 불투명 lit 머티리얼을 발광 없는 LevelColorationLitMaterial로
// 바꾼다(PrimitiveDrawingUtils.cpp:1666–1701). Rocks는 머티리얼을 두고 발광만 0으로 둔다(Unlit 모델·반투명은
// 그대로 — UE와 같다).
void ApplyViewModeOpaqueSurface(inout SurfaceAttributes surface) {
    ApplyViewModeSurface(surface);
    if (viewMode == ViewModeLightingOnly && surface.shadingModel != ShadingModelUnlit) {
        surface.emissive = float3(0.0, 0.0, 0.0);
    }
}
