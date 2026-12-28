#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 지형 component가 그릴 조합 머티리얼을 레벨 패키지의 파생 에셋 태그로 내는 hook이다
// (Docs/Design/Terrain 14.7.1절). 레시피는 TerrainCombinations가 고르며, 실행 중의 그리기와 같은
// 에셋을 가리킨다. 쿠킹은 태그의 조합을 만들어 레벨과 함께 싣고, 레벨은 원본 머티리얼을 Hard로
// 참조한다. 머티리얼이 없는 component는 내지 않는다.
//
// Polyte로 그리는 지형은 저장된 묶음(TerrainProxy::polyteGroups)마다 메시 하나도 낸다(16.2절).
// 원본은 묶음이 가리키는 레벨이다. 자기 레벨은 의존이 되지 않는다.
//
// 스레드: 등록은 hook 테이블 소유 스레드다.
namespace rocks {

// TerrainComponent와 TerrainProxy의 태그 hook을 table에 등록하고 등록 handle을 tokens 끝에 더한다.
// handle은 테이블을 쓰는 동안 쥔다. 실패하면 앞의 handle은 tokens에 남아 있을 수 있다.
//
// 사용 예(제품 hook 묶음):
//   if (auto terrain = RegisterTerrainLevelTags(table, tokens); !terrain) { return terrain; }
//
// 오류: RegisterLevelNodeTags의 오류(같은 테이블에 두 번 AlreadyExists 등), 할당 실패.
ROCKS_TERRAINTOOLS_API Result<void>
RegisterTerrainLevelTags(AssetTypeHookTable& table,
                         Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
