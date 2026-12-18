// 천 섹션 skinned 메시 정점 입력 타입 SkinnedMeshCloth의 원문이다(Docs/Design/Renderer 38.5e절 RS12e). SkinnedMesh에
// 정점 번호(SV_VertexID)와 천 결과(sceneResources_clothVertices — 천 변형 CS가 쓴 천 점·기저·섞기 무게)를 더한다.
// skin 결과와 천 결과를 섞는다(UE GpuSkinVertexFactory.ush ClothingPosition·SkinTangents — morph 없음).
#pragma once

#define STATIC_MESH_SKINNED 1
#define STATIC_MESH_CLOTH 1
#include "/Engine/Private/VertexInput/StaticMeshVertexInput.rsh"
