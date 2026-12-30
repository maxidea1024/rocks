#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataHeader.h>
#include <Terrain/Polyte/TerrainPolyteSource.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class PackageBulkSource;
struct LevelComponentData;
struct TerrainPolyteRecipe;

// 저장된 레벨에서 읽은 묶음 하나의 재료다(Docs/Design/Terrain 16.3절 "레벨에서 읽는 것은 편집
// 데이터 행뿐이다"). 레벨 본문은 풀지 않는다.
//
// 사용 예:
//   TerrainPolyteRows rows;
//   if (auto read = rows.Load(*store, level.componentData.View(), levelId, recipe); !read) {
//       return read;
//   }
//   auto built = TerrainPolyteMesh::Build(recipe.settings, rows.Sources(), mesh);
class TerrainPolyteRows {
public:
    TerrainPolyteRows() noexcept = default;
    TerrainPolyteRows(const TerrainPolyteRows&) = delete;
    TerrainPolyteRows& operator=(const TerrainPolyteRows&) = delete;

    // 레시피의 묶음을 읽는다. 한 번만 부른다. bulk는 rows를 저장한 패키지의 것이다. 내용 해시는
    // 보지 않는다. 까닭마다 Error 로그를 남긴다.
    //
    // 묶음의 component만 bulk에서 읽는다. 다른 행이 깨졌어도 묶음을 찾으면 만든다.
    //
    // 오류: 묶음의 component가 없거나 읽을 수 없으면 CorruptData, 병합이 남았거나 주인을 적지 않은
    // 데이터만 있으면 NotReady, 새 판의 데이터 Unsupported, bulk 읽기와 할당의 오류.
    Result<void> Load(PackageBulkSource& bulk, Span<const LevelComponentData> rows, AssetId level,
                      const TerrainPolyteRecipe& recipe) noexcept;

    // 묶음의 component다(칸의 행 우선 순서). 이 객체가 사는 동안 유효하다.
    Span<const TerrainPolyteSource> Sources() const noexcept {
        return sources_.View();
    }

private:
    // 레시피의 지형에 속한 행 하나다.
    struct Owned {
        const LevelComponentData* row = nullptr;
        TerrainEditDataHeader header;

        bool IsAt(IntVec2 cell) const noexcept {
            const int64 quads = header.componentSizeQuads;
            return header.owner.sectionBase.x == cell.x * quads &&
                   header.owner.sectionBase.y == cell.y * quads;
        }
    };

    // terrain의 행을 owned에 모은다. 행의 앞 byte 사본만 보고 bulk는 읽지 않는다. otherwise는 찾는
    // 묶음이 owned에 없을 때의 오류다: 주인을 적지 않은 행이 있으면 NotReady, 새 판의 행이 있으면
    // Unsupported, 그 밖은 CorruptData. 오류: 할당 실패.
    static Result<void> FindOwned(Span<const LevelComponentData> rows, const Guid& terrain,
                                  Array<Owned>& owned, ErrorCode& otherwise) noexcept;

    Result<TerrainComponentEditData> ReadData(PackageBulkSource& bulk,
                                              const LevelComponentData& row) noexcept;

    Array<uint8> scratch_{TerrainAllocator()};
    Array<TerrainComponentEditData> data_{TerrainAllocator()};
    Array<TerrainPolyteSource> sources_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
