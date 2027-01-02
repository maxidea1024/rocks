// render target에 머티리얼을 그리는 사각형의 정점 입력 타입 RenderTargetQuad의 원문이다(Docs/Design/RenderTargetTexture
// 7.3절). 정적 메시 원문과 같은 계약 함수를 주고, 정점 버퍼와 GPU Scene 행 대신 셰이더가 만든 값을 쓴다
// (STATIC_MESH_TARGET_QUAD — RenderTargetQuad.rsh). 정점 입력 축 셰이더는 /Engine/Generated/VertexInput.rsh로 이 파일을
// 받는다. 첫 include(VERTEX_INPUT_DECLARE_SUPPLY)는 공급 기능만 정한다. 물체 행이 없으므로 custom primitive data는 0이다.
#if !defined(VERTEX_INPUT_DECLARE_SUPPLY)
#pragma once

#define STATIC_MESH_TARGET_QUAD 1
#include "/Engine/Private/VertexInput/StaticMeshVertexInput.rsh"
#else
#define MATERIAL_SUPPLY_OBJECT_ROW 0
#endif
