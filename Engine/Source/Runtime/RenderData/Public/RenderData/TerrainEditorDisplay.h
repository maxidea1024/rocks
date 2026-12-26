#pragma once

#include <Core/Containers/Span.h>
#include <RenderData/RenderIds.h>

// 지형 편집 표시의 렌더 값이다(Docs/Design/Renderer 45.2.14절 TNR5 — UE
// FLandscapeEditToolRenderData와 지형 보기 모드의 렌더 몫). 렌더러는 어떤 머티리얼로 무엇을
// 덮을지만 받는다. 붓과 mask의 모양은 머티리얼 안에 있다. editor view(ViewDesc::editorView)에만
// 보인다.
//
// 사용 예:
//   const render::TerrainEditorOverlay overlays[] = {{brushMaterial}, {wireMaterial, true}};
//   displays[0] = render::RenderTerrainEditorDisplayUpdate{terrainId, {}, overlays};
//   changes.terrainEditorDisplayUpdates = displays;
namespace rocks::render {

// 지형 위에 한 번 더 그리는 투명 머티리얼이다.
struct TerrainEditorOverlay {
    // 투명 머티리얼이다. 다른 blend mode면 그리지 않고 Error를 남긴다.
    RenderMaterialId material;
    // 삼각형 모서리만 그린다(UE FMeshBatch::bWireframe). 장치에
    // DeviceFeatures::wireframeFill이 없으면 이 항목을 그리지 않는다. 이웃한 삼각형이 같은
    // 모서리를 저마다 그리므로 opacity가 1보다 작으면 선의 농도가 고르지 않다.
    bool wireframe = false;
};

// component 하나의 편집 표시 전체를 바꾼다. 두 목록이 모두 비면 표시를 없앤다. 지형을 빼면 표시도
// 사라진다. 그림자 캐시와 voxel에는 영향이 없다.
struct RenderTerrainEditorDisplayUpdate {
    RenderTerrainId id;
    // 원래 머티리얼 대신 그릴 불투명·마스크 머티리얼이다. LOD n은 min(n, 수 - 1)번을 쓴다. 비면
    // 원래 머티리얼이다.
    Span<const RenderMaterialId> baseMaterials;
    // 이 순서로 덧그린다. 머티리얼의 투명 pass(TranslucencyPass)가 다르면 pass 순서가 먼저다.
    Span<const TerrainEditorOverlay> overlays;
};

} // namespace rocks::render
