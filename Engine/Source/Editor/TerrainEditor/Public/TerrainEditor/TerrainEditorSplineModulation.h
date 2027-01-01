#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Spline/TerrainAssetSplineModulation.h>
#include <TerrainTools/World/TerrainOpenedAsset.h>

namespace rocks {

namespace editor {

class EditorWorldServices;

} // namespace editor

// 칠 layer info의 spline 감쇠 변조를 편집 World의 에셋에서 읽는다(Docs/Design/Terrain 8.12.3절).
// 읽는 규칙과 오류는 TerrainAssetSplineModulation과 같다.
//
// 사용 예(지형 편집 World 서비스):
//   TerrainEditorSplineModulation modulation(services);
//   TerrainEditorMerge merge(world, history, paintLayers, collision, modulation, meshes);
//
// 수명: services를 빌린다. 게임 스레드 전용이고, 서비스 목록이 에셋을 열 수 있는 자리에서 부른다.
class ROCKS_TERRAINEDITOR_API TerrainEditorSplineModulation final
    : public TerrainAssetSplineModulation {
public:
    explicit TerrainEditorSplineModulation(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

private:
    Result<TerrainOpenedAsset> Open(const AssetId& asset) noexcept override;

    editor::EditorWorldServices& services_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
