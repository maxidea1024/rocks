// skinned 메시 정점 입력 타입 SkinnedMesh의 원문이다(Docs/Design/Renderer 38.5a절 RS12a). 정적 메시 원문과 같은 계약
// 함수를 주고 위치·tangent 기저를 skin한다(STATIC_MESH_SKINNED — 영향 번호·가중치 location 8–11, skin 자료
// sceneResources_skinData). 정점 입력 축 셰이더는 /Engine/Generated/VertexInput.rsh로 이 파일을 받는다.
#pragma once

#define STATIC_MESH_SKINNED 1
#include "/Engine/Private/VertexInput/StaticMeshVertexInput.rsh"
