#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Prefab/PrefabBody.h>
#include <World/World.h>
#include <WorldBodyEditor/WorldBodyReferences.h>

// 편집기 프리팹 저장이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절 PF2c). 편집 World의
// 최상위 Actor 몇 개를 원형으로 프리팹 패키지에 쓴다.
//
// 사용 예(편집기 — 선택한 Actor로 프리팹 만들기):
//   auto created = set.Create(path, GeneratedType<PrefabAsset>::Id(), prefabId, &diagnostic);
//   auto saved = SavePrefab(allocator, set, lock, world, selection, guids, prefabId, &diagnostic);
//
// 스레드: 편집기 게임 스레드(World·EditorPackageSet 소유 스레드) 전용이다.
namespace rocks {

// 저장 결과다.
struct PrefabSaveResult {
    // 본문 노드 수와 root 수다.
    uint32 objects = 0;
    uint32 roots = 0;
    // 색인에 없는 대상이라 의존 표에 넣지 않은 Soft 값 수다(경고 — 값은 그대로).
    uint32 missingReferences = 0;
    // 본문이 원형 자신을 가리키는 Soft 값을 가졌는지다(contentRevision을 표지로 바꿔 셌다).
    bool selfReference = false;
};

// 프리팹 본문의 의존 분류 규칙이다(11.4절): Soft로 내리는 대표 타입이 없고(프리팹이 쓰는 다른
// 프리팹은 spawn 대상이라 Hard다) 자기 자신(asset)은 None이다.
ROCKS_PREFABEDITOR_API WorldBodyReferenceRules PrefabReferenceRules(AssetId asset) noexcept;

// roots(world의 최상위 Actor — 모두 같은 Level 소속)를 asset 프리팹 패키지에 원형으로 저장한다
// (asset이 열려 있지 않으면 연다). lock은 쥔 에셋 DB 잠금이다. guids는 Actor가 더한 Component의
// NodeGuid를 묻는 콜백이다(EncodePrefabBody). 순서: 색인·hook 표 → 패키지 열기 → 대표 타입 →
// 읽기 전용 → 안전 지점 → Level 소속 → 인코딩 → 노드 정보 자기 검사 → 의존 분류 → contentRevision
// (자기 참조는 PrefabSelfReference로 바꾼 본문) → bulk·칸 쓰기 → 저장. 칸 쓰기 전 실패는 패키지
// 객체를 바꾸지 않는다. 칸 쓰기 뒤 디스크 저장이 실패하면 메모리 객체는 새 값이고 dirty로 남는다.
// failure는 들어올 때 비우고, 진단 없는 실패도 failure.error에 담는다.
//
// 오류(처음 걸린 것, failure 진단): set에 색인·hook 표 없음·asset 0 InvalidArgument, 패키지 열기
// 오류, 대표 타입이 PrefabAsset이 아님 TypeMismatch·TypeMismatch, 읽기 전용 패키지
// Unsupported·NewerVersion, 안전 지점 밖(미룬 편집 효과·파괴 대기·Tick 안) Busy, 서로 다른 Level
// 소속 root InvalidArgument·PrefabUnsaveableNode(이 World의 Actor가 아닌 root는 인코딩 입력 검사가
// 그 코드로 거부한다), EncodePrefabBody의 오류(그 진단), 노드 정보 자기 검사 실패, Required Soft
// 대상 없음 MissingDependency, 의존 패키지 열기 오류, 저장 오류, 할당 실패.
ROCKS_PREFABEDITOR_API Result<PrefabSaveResult>
SavePrefab(Allocator& allocator, EditorPackageSet& set, AssetDatabaseLock& lock, World& world,
           Span<const ObjectHandle> roots, const PrefabNodeGuids& guids, AssetId asset,
           AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
