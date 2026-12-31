#pragma once

#include <AssetRuntime/AssetTypeHooks.h>

namespace rocks {

// 레벨에 놓은 prefab이 덮어쓴 값과 추가한 노드의 기록에서 색인 태그를 모으는 hook을 table에
// 등록한다(LevelAssetsEditor RegisterLevelPlacementRecordTags, Docs/Design/Prefab 16.44절).
//
// 사용 예(제품 hook 묶음 — RegisterPrefabPlacementSoftValues 다음):
//   auto records = RegisterPrefabPlacementRecordTags(table);
//   if (!records) { return Result<void>::Failure(records.Error()); }
//
// 오류: 그 함수의 오류(같은 표에 두 번 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<AssetTypeHookRegistration>
RegisterPrefabPlacementRecordTags(AssetTypeHookTable& table) noexcept;

} // namespace rocks
