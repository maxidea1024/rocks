#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Grass/TerrainGrassTypeSource.h>

namespace rocks {

namespace editor {
class EditorWorldServices;
} // namespace editor

// 에디터에서 열어 둔 grass 종류를 답하는 TerrainGrassTypeSource다(Docs/Design/Terrain 6.8.4절 "편집
// 중인 종류", TND33). 저장하지 않은 값을 그대로 준다. 패키지를 새로 열지 않는다.
//
// 사용 예(편집 World가 열릴 때):
//   subsystem->Grass().SetTypeSource(&grassTypes_);
//
// 수명: services를 빌린다. 스레드: 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorGrassTypes final : public TerrainGrassTypeSource {
public:
    explicit TerrainEditorGrassTypes(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    Result<bool> Read(const AssetId& id, const Visitor& visit) noexcept override;

private:
    editor::EditorWorldServices& services_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
