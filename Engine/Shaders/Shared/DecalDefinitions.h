// decal stage·대상 모드 번호다(Docs/Design/Renderer 30.5절 개정 136 — UE EDecalRenderStage·
// EDecalRenderTargetMode 값, DecalRenderingCommon.h:35·60). HLSL(Decal/DecalCommon.rsh)은 전처리
// 정의로, C++ 렌더러(Renderer/DecalRendering.h)는 열거 값 대조(static_assert)로 같은 값을 쓴다.
#pragma once

#define DECAL_RENDERSTAGE_NONE 0
#define DECAL_RENDERSTAGE_BEFOREBASEPASS 1
#define DECAL_RENDERSTAGE_BEFORELIGHTING 2
#define DECAL_RENDERSTAGE_EMISSIVE 5
#define DECAL_RENDERSTAGE_AO 6

#define DECAL_RENDERTARGETMODE_NONE 0
#define DECAL_RENDERTARGETMODE_DBUFFER 1
#define DECAL_RENDERTARGETMODE_GBUFFER 2
#define DECAL_RENDERTARGETMODE_GBUFFER_NONORMAL 3
#define DECAL_RENDERTARGETMODE_SCENECOLOR 4
#define DECAL_RENDERTARGETMODE_AO 5

// MeshDraw.drawFlags bit(C++ MeshDrawFlagReceivesDecals — 30.5절 RS7d3): 이 base pass 묶음의
// 인스턴스가 decal을 받는다.
#define MESH_DRAW_FLAG_RECEIVES_DECALS 1
// MeshDraw.drawFlags bit(C++ MeshDrawFlagCastContactShadow — 34.2절 RS10e1): 이 base pass 묶음의
// 인스턴스가 contact shadow를 드리운다(GBuffer pass가 per-object 값에 싣는다).
#define MESH_DRAW_FLAG_CAST_CONTACT_SHADOW 2
// MeshDraw.drawFlags bit(C++ MeshDrawFlagSelfShadowOnly — 53.3절): 이 base pass 묶음의 인스턴스가 자기
// 전용 물체별 그림자를 받는다(UE bSelfShadowOnly). 4·8은 AlphaHoldoutDefinitions.h다.
#define MESH_DRAW_FLAG_SELF_SHADOW_ONLY 16
