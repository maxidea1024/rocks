// morph target이 있는 skinned 메시 정점 입력 타입 SkinnedMeshMorph의 원문이다(Docs/Design/Renderer 38.5c절 RS12c).
// SkinnedMesh에 정점 번호(SV_VertexID)와 morph 변화량(sceneResources_morphDeltas — gather CS가 쓴 위치·법선 합)을
// 더한다. skin 전에 위치에 변화량을 더하고 법선·tangent를 고친다(UE GpuSkinVertexFactory.ush:742–747).
// 첫 include(VERTEX_INPUT_DECLARE_SUPPLY)는 공급 기능만 정한다 — 이 정점 입력은 더하는 기능이 없다(53.13절 4.2).
#if !defined(VERTEX_INPUT_DECLARE_SUPPLY)
#pragma once

#define STATIC_MESH_SKINNED 1
#define STATIC_MESH_MORPH 1
#include "/Engine/Private/VertexInput/StaticMeshVertexInput.rsh"
#endif
