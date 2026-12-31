// alpha holdout bit다(Docs/Design/Renderer 46.5절 HO2). HLSL(BasePass/MeshPassCommon.rsh)은 전처리
// 정의로, C++ 렌더러(RendererShaders/RendererShaderParameters.h)는 같은 값의 상수와 대조
// (static_assert — Renderer.cpp)로 쓴다.
#pragma once

// View 상수 viewFlags bit(C++ ViewFlagPrimitiveAlphaHoldout): 이 view가 primitive alpha holdout을
// 한다(UE View.bPrimitiveAlphaHoldoutEnabled).
#define VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT 4
// View 상수 viewFlags bit(C++ ViewFlagPropagateAlpha — 46.6절 HO3): 이 view가 출력 알파를 전파하고
// 반사 capture view가 아니다(UE bPropagateAlphaNonReflection). 하늘·안개 합성이 alpha에 투과를
// 곱한다.
#define VIEW_FLAG_PROPAGATE_ALPHA 8
// View 상수 viewFlags bit(46.6절 HO3 — UE EnvironmentComponentsFlags *_HOLDOUT): 장면의 하늘
// 대기·볼륨 구름·height fog가 holdout이고 view가 holdout을 허용한다(capture view는 0).
#define VIEW_FLAG_SKY_ATMOSPHERE_HOLDOUT 16
#define VIEW_FLAG_VOLUMETRIC_CLOUD_HOLDOUT 32
#define VIEW_FLAG_HEIGHT_FOG_HOLDOUT 64
// MeshDraw.drawFlags bit(C++ MeshDrawFlagAlphaHoldout): 이 base pass 묶음의 인스턴스가 holdout이다
// (UE PRIMITIVE_SCENE_DATA_FLAG_HOLDOUT).
#define MESH_DRAW_FLAG_ALPHA_HOLDOUT 4
// MeshDraw.drawFlags bit(C++ MeshDrawFlagTranslucentHoldoutPass — 46.7절 HO4): 이 그리기가 반투명
// holdout 누적 pass다(UE TranslucentBasePass.TranslucencyPass == TPT_TranslucencyHoldout).
#define MESH_DRAW_FLAG_TRANSLUCENT_HOLDOUT_PASS 8
