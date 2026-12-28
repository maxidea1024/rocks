#pragma once

#include "MaterialSceneProceduralMesh.h"

// 장면 PM의 편집 메시 부분이다(Docs/Design/DynamicMesh 6.6절 DM9f). 절차 메시 부분과 입력과
// World를 함께 쓴다. SandboxSource만 컴파일한다(구현은 Programs/Sandbox/EditorSource).
namespace sandbox {

// 판 셋짜리 메시와 뒷면만 보이는 판 하나를 놓고 여덟 단계를 그려 깊이와 색을 대조한다: (a) 슬롯의
// 머티리얼, (b) 보조 삼각형의 머티리얼, (c) 숨긴 보조 삼각형, (d) 정점 색, (e) 한 색, (f) 묶음 색,
// (g) 깎은 메시, (h) 양면. 여덟 단계를 왼쪽부터 이어 DynamicMesh_<장치>.png로 쓴다.
void RunDynamicMeshScene(const ProceduralMeshSceneInput& input,
                         TerrainWorldSceneCheck check) noexcept;

} // namespace sandbox
