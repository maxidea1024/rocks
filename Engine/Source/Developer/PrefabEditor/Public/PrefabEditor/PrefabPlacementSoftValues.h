#pragma once

#include <AssetRuntime/AssetTypeHooks.h>

// 레벨 저장·쿠킹이 프리팹 배치 override payload 안 Soft 값을 찾는 hook이다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.3절 N3). 리플렉션 인코딩은 override payload byte 안을 보지
// 못하므로 레벨 의존 표가 그 값을 놓친다. 이 hook이 PrefabPlacement::overrides를 걷고, EditorOnly
// 필드에만 있는 값은 EditorOnly 쓰임으로 낸다. 편집기 기능이라 Developer 모듈이다.
//
// 사용 예(제품 hook 묶음 — RegisterPrefabPlacementRemap 다음):
//   auto soft = RegisterPrefabPlacementSoftValues(table);
//   if (!soft) { return Result<void>::Failure(soft.Error()); }
//   tokens.TryPushBack(Move(soft.Value()));   // 표를 쓰는 동안 쥔다
//
// 스레드: 등록은 hook 표 소유 스레드, hook 자체는 원소만 읽으므로 어느 스레드에서나 불린다.
namespace rocks {

// PrefabPlacement 원소의 Soft 값 수집 hook을 table에 등록한다(LevelAssetsEditor
// RegisterLevelPlacementSoftValues). 원소가 PrefabPlacement가 아니면 hook이 TypeMismatch다.
// 오류: 그 함수의 오류(같은 표에 두 번 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<AssetTypeHookRegistration>
RegisterPrefabPlacementSoftValues(AssetTypeHookTable& table) noexcept;

} // namespace rocks
