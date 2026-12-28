#pragma once

#include "MaterialSceneTerrainWorld.h"

#include <RenderData/RenderMaterialDesc.h>

// 장면 PM(절차 메시 컴포넌트 — Docs/Design/DynamicMesh 4.4절 DM4c)이다. World에 놓은
// ProceduralMeshComponent를 장면 연결과 렌더러까지 거쳐 그린다. 지형 장면(TW)의 렌더러 틀을 함께
// 쓰므로 SandboxSource만 컴파일한다(구현은 Programs/Sandbox/EditorSource).
namespace sandbox {

// 장면 PM이 self-test에서 빌리는 값이다. RunProceduralMeshScene 동안 산다.
struct ProceduralMeshSceneInput {
    // 장치·lane·셰이더·출력 자리다. scene은 "PM"이다.
    TerrainWorldSceneInput host;
    // 구간 0의 머티리얼이다(M_UnlitConstant — 빛과 상관없는 한 색).
    rocks::render::RenderMaterialDesc flat;
    // 구간 1의 머티리얼이다(M_LitConstant).
    rocks::render::RenderMaterialDesc lit;
    // 구간 2의 머티리얼이다(M_PolyteAttributes — UV 1의 y가 metallic이다).
    rocks::render::RenderMaterialDesc attributes;
    // 편집 메시가 색을 보일 때 쓰는 엔진 머티리얼이다(M_VertexColor).
    rocks::render::RenderMaterialDesc vertexColor;
};

// 세 단계를 그려 깊이와 색을 대조하고 첫 단계를 ProceduralMesh_<장치>.png로 쓴다: (a) 구간 셋이
// 저마다의 머티리얼로 그려지고 UV 1이 다른 두 반쪽의 색이 다름, (b) 한 프레임에 정점을 앞으로
// 옮기고 구간 하나를 숨기고 카메라 뒤의 메시를 화면 안으로 옮김, (c) 되돌리면 (a)와 같음.
void RunProceduralMeshScene(const ProceduralMeshSceneInput& input,
                            TerrainWorldSceneCheck check) noexcept;

} // namespace sandbox
