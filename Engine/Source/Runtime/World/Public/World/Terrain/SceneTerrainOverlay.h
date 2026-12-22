#pragma once

#include <World/Materials/SceneMaterialRef.h>

namespace rocks {

// 편집기가 지형 component 위에 덧그리는 머티리얼 하나다(Docs/Design/Renderer 45.2.14절 TNR5 —
// RenderTerrainScene::SetEditorDisplay). 붓, 선택 영역, mask처럼 지형 표면을 따라 칠하는 표시에
// 쓴다.
//
// 사용 예:
//   const SceneTerrainOverlay overlays[] = {{brushMaterial}, {wireMaterial, true}};
//   scene->SetEditorDisplay(component, {}, overlays);
struct SceneTerrainOverlay {
    // 투명 머티리얼이다(에셋 또는 런타임 머티리얼).
    SceneMaterialRef material;
    // 삼각형 모서리만 그린다. OpenGL ES처럼 wireframe 채우기가 없는 장치에서는 그리지 않는다.
    // 모서리가 겹쳐 그려지므로 opacity 1인 머티리얼을 쓴다.
    bool wireframe = false;

    bool operator==(const SceneTerrainOverlay&) const noexcept = default;
};

} // namespace rocks
