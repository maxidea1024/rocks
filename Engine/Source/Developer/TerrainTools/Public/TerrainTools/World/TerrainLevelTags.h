#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 지형이 그릴 머티리얼을 레벨 패키지 태그로 내는 hook이다(Docs/Design/Terrain 3.10.4절 TN4d).
// 태그는 머티리얼마다 TerrainMaterial(material::TerrainMaterialTagKey) = AssetId 표준 문자열이고,
// 머티리얼 쿠킹이 그 머티리얼에 지형 정점 입력을 더한다(UE는 bUsedWithLandscape가 없고 머티리얼
// 인스턴스가 정점 팩토리를 고른다). 대상은 proxy의 terrainMaterial·perLodOverrideMaterials와
// component의 overrideMaterial·perLodOverrideMaterials다. 빈 칸은 내지 않는다.
//
// 스레드: 등록은 hook 테이블 소유 스레드다.
namespace rocks {

// TerrainProxy(Terrain·TerrainRegion)와 TerrainComponent의 태그 hook을 table에 등록하고 등록
// handle을 tokens 끝에 더한다. handle은 테이블을 쓰는 동안 쥔다.
//
// 사용 예(제품 hook 묶음):
//   if (auto terrain = RegisterTerrainLevelTags(table, tokens); !terrain) { return terrain; }
//
// 오류: RegisterLevelNodeTags의 오류(같은 테이블에 두 번 AlreadyExists 등), 할당 실패.
ROCKS_TERRAINTOOLS_API Result<void>
RegisterTerrainLevelTags(AssetTypeHookTable& table,
                         Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
