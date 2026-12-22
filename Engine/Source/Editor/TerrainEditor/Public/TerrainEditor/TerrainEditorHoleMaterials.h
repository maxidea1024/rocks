#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainEditor/TerrainHoleMaterialSource.h>

namespace rocks {

namespace editor {
class EditorWorldServices;
} // namespace editor

// 편집 World 서비스로 머티리얼 패키지를 열어 답하는 구멍 머티리얼 소스다(Docs/Design/Terrain
// 14.7.4절 TN5f2). 저장하지 않은 편집도 보인다. 답을 기억해 두지 않는다.
//
// 사용 예:
//   TerrainEditorHoleMaterials materials(services);
//   TerrainEditorHoleCheck holes(world, history, materials);
//
// 수명: services를 빌리고 그보다 먼저 부순다. 게임 스레드 전용이고, 서비스 목록이 에셋을 열 수 있는
// 자리에서 부른다(EditorWorldServices::OpenAsset).
class ROCKS_TERRAINEDITOR_API TerrainEditorHoleMaterials final : public TerrainHoleMaterialSource {
public:
    explicit TerrainEditorHoleMaterials(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    TerrainEditorHoleMaterials(const TerrainEditorHoleMaterials&) = delete;
    TerrainEditorHoleMaterials& operator=(const TerrainEditorHoleMaterials&) = delete;

    // 오류: OpenAsset의 오류(열린 World 없음 NotReady, 없는 id NotFound 등), 대표 에셋이 머티리얼이
    // 아님 InvalidArgument, ResolveTerrainHoleMasking의 그 밖의 오류.
    Result<TerrainHoleMasking> Find(const AssetId& material) noexcept override;

private:
    editor::EditorWorldServices& services_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
