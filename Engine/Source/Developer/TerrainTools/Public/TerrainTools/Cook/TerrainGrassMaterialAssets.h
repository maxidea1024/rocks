#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
struct AssetIndexEntry;

// 색인 항목이 지형에 놓을 수 있는 머티리얼(Material, MaterialInstance)인지다. 아니면 엔진 기본
// 머티리얼로 그리고 grass가 없다.
ROCKS_TERRAINTOOLS_API bool IsTerrainGrassMaterial(const AssetIndexEntry& entry) noexcept;

// material의 grass를 정하는 에셋이다(Docs/Design/Terrain 6.8.2절): 저장된 의존을 따라간 머티리얼,
// instance, 함수, 함수 instance, aggregate의 id를 id 순서로 out에 담는다(먼저 비운다). 이 에셋들의
// 지문이 모두 같으면 TerrainGrassMaterial::Read의 결과도 같다. 색인에 없는 의존도 담는다(나중에
// 생기면 결과가 바뀐다). material이 null이면 빈 목록이다. 에디터와 쿠커가 함께 쓴다.
//
// 오류: 할당 실패 OutOfMemory(out은 쓰다 만 상태다).
//
// 사용 예:
//   Array<AssetId> assets(TerrainAllocator());
//   if (auto found = CollectTerrainGrassMaterialAssets(index, material, assets); !found) {
//       return found;
//   }
ROCKS_TERRAINTOOLS_API Result<void> CollectTerrainGrassMaterialAssets(const AssetIndex& index,
                                                                      const AssetId& material,
                                                                      Array<AssetId>& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
