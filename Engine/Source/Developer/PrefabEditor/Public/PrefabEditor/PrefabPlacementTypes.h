#pragma once

#include <AssetRuntime/AssetTypeHooks.h>

// 레벨 저장이 프리팹 배치가 펼칠 때 더하는 노드 타입을 찾는 hook이다(Docs/Design/Prefab/
// 29-Pf8Cook.ko.md 16.37.3절 B5). 배치 override 집합의 추가 Object 노드 타입은 레벨 본문 표에 없어
// 레벨 쿠킹 키가 그 타입 기본값을 보지 못한다. 이 hook이 PrefabPlacement::overrides를
// AppendPrefabAddedTypes로 걷는다. 편집기 기능이라 Developer 모듈이다.
//
// 사용 예(제품 hook 묶음 — RegisterPrefabPlacementSoftValues 다음):
//   auto types = RegisterPrefabPlacementTypes(table);
//   if (!types) { return Result<void>::Failure(types.Error()); }
//   tokens.TryPushBack(Move(types.Value()));   // 표를 쓰는 동안 쥔다
//
// 스레드: 등록은 hook 표 소유 스레드, hook 자체는 원소만 읽으므로 어느 스레드에서나 불린다.
namespace rocks {

// PrefabPlacement 원소의 노드 타입 수집 hook을 table에 등록한다(LevelAssetsEditor
// RegisterLevelPlacementTypes). 원소가 PrefabPlacement가 아니면 hook이 TypeMismatch다. 오류: 그
// 함수의 오류(같은 표에 두 번 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<AssetTypeHookRegistration>
RegisterPrefabPlacementTypes(AssetTypeHookTable& table) noexcept;

} // namespace rocks
