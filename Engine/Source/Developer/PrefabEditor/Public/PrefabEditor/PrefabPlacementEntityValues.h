#pragma once

#include <AssetRuntime/AssetTypeHooks.h>

// 레벨 저장·쿠킹이 프리팹 배치 override payload 안 SoftEntityId 값을 찾는 hook이다(Docs/Design/
// Prefab/31-GroupDuplicate.ko.md 16.39.2절 PA1f3c4, LevelPackage 4.4절 entityLevels). 리플렉션
// 인코딩은 override payload byte 안을 보지 못하므로 다른 Level을 가리키는 payload 값이 entityLevels
// 행을 얻지 못했다. 이 hook이 PrefabPlacement::overrides를 레벨 복제가 다시 매기는 곳과 같게 걷고,
// 값마다 배치 노드일 때의 World 값(PrefabInstanceEntity(instanceGuid, entityFrame, 값))을 함께
// 낸다. 편집기 기능이라 Developer 모듈이다.
//
// 사용 예(제품 hook 묶음 — RegisterPrefabPlacementSoftValues 다음):
//   auto entities = RegisterPrefabPlacementEntityValues(table);
//   if (!entities) { return Result<void>::Failure(entities.Error()); }
//   tokens.TryPushBack(Move(entities.Value()));   // 표를 쓰는 동안 쥔다
//
// 스레드: 등록은 hook 표 소유 스레드, hook 자체는 원소만 읽으므로 어느 스레드에서나 불린다.
namespace rocks {

// PrefabPlacement 원소의 Entity 값 수집 hook을 table에 등록한다(LevelAssetsEditor
// RegisterLevelPlacementEntityValues). 원소가 PrefabPlacement가 아니면 hook이 TypeMismatch다.
// 오류: 그 함수의 오류(같은 표에 두 번 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<AssetTypeHookRegistration>
RegisterPrefabPlacementEntityValues(AssetTypeHookTable& table) noexcept;

} // namespace rocks
