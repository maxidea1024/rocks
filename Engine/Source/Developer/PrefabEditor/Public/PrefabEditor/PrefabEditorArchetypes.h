#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabLevelPlacements.h>

// 편집기 배치 원형 공급이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2). 레벨 배치를
// 펼칠 때 PrefabPlacement::prefab의 원형을 EditorPackageSet에서 편집기 구성으로 해석해 준다.
//
// 사용 예(편집기 — 레벨을 열기 전에):
//   PrefabEditorArchetypes source{&set, &cache, &types, &allocator};
//   auto placements = PrefabLevelPlacements::Create(allocator, prefabs,
//                                                   MakePrefabPlacementArchetypes(source));
//
// 스레드: 편집기 게임 스레드(EditorPackageSet·World 소유 스레드) 전용이다.
namespace rocks {

// 원형 공급 입력이다. 모든 포인터는 PrefabLevelPlacements보다 오래 산다. cache는 PrefabWorld의
// 캐시와 같아야 한다(편집기 구성 하나).
struct PrefabEditorArchetypes {
    EditorPackageSet* set = nullptr;
    PrefabArchetypeCache* cache = nullptr;
    TypeRegistry* types = nullptr;
    // 해석한 원형 메모리다(캐시와 캐시 밖에서 쥔 원형보다 오래 산다).
    Allocator* allocator = nullptr;
};

// source를 쓰는 배치 원형 공급을 만든다(user = &source). resolve는 set->Open(asset)으로 패키지를
// 열고(연 패키지 수명은 set이 갖는다 — 닫기 정리는 ST) 대표 객체가 PrefabAsset인지 본 뒤
// GetPrefabArchetype(Editor 구성)이다.
//
// resolve 오류: source 칸이 null InvalidArgument, 패키지 열기 오류(그대로), 대표 객체가
// PrefabAsset 아님 TypeMismatch(Error 로그), GetPrefabArchetype의 오류.
ROCKS_PREFABEDITOR_API PrefabPlacementArchetypes
MakePrefabPlacementArchetypes(PrefabEditorArchetypes& source) noexcept;

} // namespace rocks
