// alpha holdout view 판정이다(Docs/Design/Renderer 46.5절 HO2·46.6절 HO3). View 상수 viewFlags의
// bit(Shared/AlphaHoldoutDefinitions.h — C++ RendererShaderParameters.h ViewFlag*)를 읽는다.
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Shared/AlphaHoldoutDefinitions.h"

// view가 출력 알파를 전파하고 반사 capture view가 아니다(UE bPropagateAlphaNonReflection).
bool ViewPropagatesAlpha() {
    return (viewFlags & VIEW_FLAG_PROPAGATE_ALPHA) != 0u;
}

// view가 primitive alpha holdout을 한다(UE View.bPrimitiveAlphaHoldoutEnabled).
bool ViewPrimitiveAlphaHoldout() {
    return (viewFlags & VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT) != 0u;
}

// 하늘 대기 holdout bit다(UE IsSkyAtmosphereHoldout — AP 볼륨 CS는 view holdout 켬을 보지 않는다).
bool SkyAtmosphereHoldoutFlag() {
    return (viewFlags & VIEW_FLAG_SKY_ATMOSPHERE_HOLDOUT) != 0u;
}

// 하늘 대기 holdout ∧ view holdout 켬이다(UE IsSkyAtmosphereHoldout ∧ bPrimitiveAlphaHoldoutEnabled).
bool SkyAtmosphereHoldoutActive() {
    return SkyAtmosphereHoldoutFlag() && ViewPrimitiveAlphaHoldout();
}

// 볼륨 구름 holdout ∧ view holdout 켬이다(UE IsVolumetricCloudHoldout ∧ bPrimitiveAlphaHoldoutEnabled —
// 44.5f절 VC6i).
bool VolumetricCloudHoldoutActive() {
    return (viewFlags & VIEW_FLAG_VOLUMETRIC_CLOUD_HOLDOUT) != 0u && ViewPrimitiveAlphaHoldout();
}

// height fog holdout ∧ view holdout 켬이다(UE IsExponentialFogHoldout ∧ bPrimitiveAlphaHoldoutEnabled).
bool HeightFogHoldoutActive() {
    return (viewFlags & VIEW_FLAG_HEIGHT_FOG_HOLDOUT) != 0u && ViewPrimitiveAlphaHoldout();
}
