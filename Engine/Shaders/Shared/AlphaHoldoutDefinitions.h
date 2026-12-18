// alpha holdout bit다(Docs/Design/Renderer 46.5절 HO2). HLSL(BasePass/MeshPassCommon.rsh)은 전처리
// 정의로, C++ 렌더러(RendererShaders/RendererShaderParameters.h)는 같은 값의 상수와 대조
// (static_assert — Renderer.cpp)로 쓴다.
#pragma once

// View 상수 viewFlags bit(C++ ViewFlagPrimitiveAlphaHoldout): 이 view가 primitive alpha holdout을
// 한다(UE View.bPrimitiveAlphaHoldoutEnabled).
#define VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT 4
// MeshDraw.drawFlags bit(C++ MeshDrawFlagAlphaHoldout): 이 base pass 묶음의 인스턴스가 holdout이다
// (UE PRIMITIVE_SCENE_DATA_FLAG_HOLDOUT).
#define MESH_DRAW_FLAG_ALPHA_HOLDOUT 4
