#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/Grass/TerrainGrassMaterialSource.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;

namespace editor {
class EditorWorldServices;
} // namespace editor

// 편집 World 서비스의 에셋에서 읽는 TerrainGrassMaterialSource다(Docs/Design/Terrain 6.8.2절과
// TND32). 저장한 내용만 답한다: 화면과 쿠킹이 저장한 머티리얼을 쓰기 때문이다. 머티리얼에서 따라간
// 에셋(CollectTerrainGrassMaterialAssets)의 지문이 바뀌면 그 머티리얼만 다시 읽는다.
//
// 수명: services를 빌린다. 스레드: 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorGrassMaterials final
    : public TerrainGrassMaterialSource {
public:
    explicit TerrainEditorGrassMaterials(editor::EditorWorldServices& services) noexcept;
    ~TerrainEditorGrassMaterials() override;

    uint64 Refresh() noexcept override;
    Result<const TerrainGrassMaterial*> Find(const AssetId& material) noexcept override;

    // 읽어 둔 것을 모두 잊는다(편집 World를 닫을 때).
    void Clear() noexcept;

private:
    // 머티리얼이 쓰는 에셋 하나를 읽은 때의 상태다.
    struct Dependency {
        AssetId asset{};
        ContentHash digest{};
        bool isIndexed = false;
        bool isUnsaved = false;
    };

    struct Known {
        AssetId material{};
        Array<Dependency> dependencies{TerrainAllocator()};
        // null이면 grass가 없거나 읽지 못했다(error).
        UniquePtr<TerrainGrassMaterial> grass;
        ErrorCode error = ErrorCode::None;
    };

    static Dependency StateOf(const EditorPackageSet& packages, const AssetIndex& index,
                              const AssetId& asset) noexcept;

    // made의 의존과 grass를 채운다. 읽지 못한 까닭은 made.error에 둔다. 오류: 할당 실패.
    Result<void> Read(const EditorPackageSet& packages, const AssetIndex& index,
                      Known& made) noexcept;

    editor::EditorWorldServices& services_;
    Array<Known> known_{TerrainAllocator()};
    uint64 revision_ = 1;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
