#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Display/TerrainLayerColorSource.h>

namespace rocks {

namespace editor {
class EditorWorldServices;
} // namespace editor

// 에디터의 칠 layer 표시 색 소스다(Docs/Design/Terrain 7.8.4절 TN6a4). Layer Usage 보기 모드가
// 물으면 편집 World 서비스 목록으로 layer info 에셋을 열어 layerUsageDebugColor를 답한다. 여는
// 방식과 부를 수 있는 자리는 TerrainEditorPaintLayers와 같다.
//
// 사용 예(편집 World 서비스가 표시에 빌려준다):
//   TerrainEditorLayerColors layerColors(services);
//   TerrainWorldDisplay display(world, layerColors);
//
// 수명: services를 빌리고 그보다 먼저 부순다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorLayerColors final : public TerrainLayerColorSource {
public:
    explicit TerrainEditorLayerColors(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    TerrainEditorLayerColors(const TerrainEditorLayerColors&) = delete;
    TerrainEditorLayerColors& operator=(const TerrainEditorLayerColors&) = delete;

    // 오류: 패키지 열기와 대표 에셋 찾기의 오류(TerrainEditorPaintLayers::Find와 같다), layer
    // info가 아니면 InvalidArgument.
    Result<LinearColor> Find(const AssetId& layerInfo) noexcept override;

private:
    editor::EditorWorldServices& services_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
