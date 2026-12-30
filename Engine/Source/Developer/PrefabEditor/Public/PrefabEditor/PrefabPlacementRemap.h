#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <World/EntityRemap.h>

// 레벨 복제의 프리팹 배치 다시 매기기 hook이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절).
// 레벨 복제 hook(LevelAssetsEditor DuplicateLevel)이 Level 본문의 PrefabPlacement 원소마다 부른다:
// 배치 instanceGuid를 새 값으로 바꾸고 파생 틀을 비우며, 펼친 노드 파생 ID의 옛
// (PrefabInstanceEntity(instanceGuid, entityFrame, e)) → 새(DerivePrefabEntityId(새 값, e)) 대응을
// 더하고(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O4), override payload(wire byte —
// 리플렉션 훑기가 보지 못한다)
// 안의 SoftEntityId 값을 대응표로 고친다. 편집기 기능이라 Developer 모듈이다.
//
// 사용 예(제품 hook 묶음 — RegisterPrefabAssetHooks 다음):
//   auto remap = RegisterPrefabPlacementRemap(table);
//   if (!remap) { return Result<void>::Failure(remap.Error()); }
//   tokens.TryPushBack(Move(remap.Value()));   // 표를 쓰는 동안 쥔다
//
// 스레드: 복제 hook 스레드(EditorPackageSet 소유 스레드) 전용이다.
namespace rocks {

// PrefabPlacement 원소의 다시 매기기 hook이다(이름 공간 상수 — 프로그램 수명).
//
// - instance: PrefabPlacement::instanceGuid(원소가 PrefabPlacement가 아니면 TypeMismatch).
// - derive: 대응할 NodeGuid = 원형 PrefabAsset::nodeInfo의 Object 노드 ∪ override 주소 전부
//   (instancePath가 빈 주소 — 중첩은 PF6). 원형은 assets->find(prefab)로 찾는다. 원형이 없으면
//   (NotFound·assets null·빈 prefab) Warning(PrefabPlacementRemapNoPrefab) 뒤 주소만으로 대응한다.
//   대표 객체가 PrefabAsset이 아니면 Error 뒤 TypeMismatch. 그 밖의 조회 오류는 그대로다.
// - apply: instanceGuid = fresh, override 값 항목(단위 끝 필드가 SoftEntityId::entity이고 wire
//   Guid면 그 Guid, 아니면 payload 안 SoftEntityId Record)·key 항목 값·추가 노드 record의
//   SoftEntityId entity를 table로 고친다. 오류: payload 손상 CorruptData, 할당 실패.
ROCKS_PREFABEDITOR_API const EntityRemapPlacementHook& PrefabPlacementRemapHook() noexcept;

// PrefabPlacementRemapHook을 table에 PrefabPlacement 타입으로 등록한다(LevelAssetsEditor
// RegisterLevelPlacementRemap). 오류: 그 함수의 오류(같은 표에 두 번 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<AssetTypeHookRegistration>
RegisterPrefabPlacementRemap(AssetTypeHookTable& table) noexcept;

} // namespace rocks
