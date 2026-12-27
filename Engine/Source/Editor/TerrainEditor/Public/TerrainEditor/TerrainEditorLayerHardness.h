#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/World/TerrainLayerHardnessSource.h>

namespace rocks {

namespace editor {
class EditorWorldServices;
} // namespace editor

// 에디터의 칠 layer 단단함 소스다(Docs/Design/Terrain 8.9.5절). Erosion 도구가 물으면 편집 World
// 서비스 목록으로 layer info 에셋을 열어 hardness를 답한다. 여는 방식과 부를 수 있는 자리는
// TerrainEditorPaintLayers와 같다.
//
// 사용 예(편집 World 서비스가 도구에 빌려준다):
//   TerrainEditorLayerHardness hardness(services);
//   stroke.SetHardnessSource(&hardness);
//
// 수명: services를 빌리고 그보다 먼저 부순다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorLayerHardness final : public TerrainLayerHardnessSource {
public:
    explicit TerrainEditorLayerHardness(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    TerrainEditorLayerHardness(const TerrainEditorLayerHardness&) = delete;
    TerrainEditorLayerHardness& operator=(const TerrainEditorLayerHardness&) = delete;

    // 오류: 패키지 열기와 대표 에셋 찾기의 오류(TerrainEditorPaintLayers::Find와 같다), layer
    // info가 아니거나 값이 0–1 밖이면 InvalidArgument.
    Result<float> FindHardness(const AssetId& layerInfo) noexcept override;

private:
    editor::EditorWorldServices& services_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
