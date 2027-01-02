#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Prefab/PrefabOverride.h>
#include <World/Level.h>

// 레벨 배치 기록(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절, 3.6절 PrefabPlacement)이다.
// UE 5.8 Level Instance 액터가 world asset·Transform을 레벨에 저장하는 것과 같은 자리이고, 펼친
// Actor는 저장하지 않는다(실행 중 생성 목록 — 12.2.1절).
namespace rocks {

class PrefabAsset;

// 레벨 하나의 프리팹 배치 수 한도다(3.8절 — World Level 배치 기록 한도와 같다).
inline constexpr uint32 MaxPrefabPlacementsPerLevel = MaxLevelPlacements;

// 레벨에 놓은 추적 프리팹 인스턴스 하나다(prefab 에셋의 본문 중첩 인스턴스 PrefabAsset::nested도
// 같은 struct다 — 15.3절, instanceGuid = 중첩 NodeGuid, transform은 바깥 prefab 공간, overrides는
// 중첩 prefab 기준). World Level::Placements의 InstancedStruct 원소로
// 저장된다(World는 이 타입을 모른다 — Prefab 배치 hook이 읽는다). 저장 직전 동기화가 추적
// 인스턴스 항목에서 만들고(편집기), 레벨 편입 뒤 spawn hook이 이 값으로 추적 spawn한다.
//
// 필드:
// - instanceGuid: 레벨 지역 인스턴스 Guid다(펼친 Actor의 레벨 지역 Entity ID =
//   PrefabInstanceEntity(instanceGuid, entityFrame, 노드 Entity) — 틀이 비면
//   DerivePrefabEntityId(instanceGuid, 노드 Entity), 레벨 인스턴스 안이면 World가 한 번 더
//   유도한다).
// - prefab: 원형 프리팹 에셋이다(Required가 아니다 — 지운 prefab이 레벨 저장 전체를 막지 않게,
//   대상 없음은 의존 분류 경고·로드 때 배치 실패). 본문 Soft 값이라 레벨의 Hard 의존이 된다.
// - baseRevision: 저장 때 인스턴스의 해석 키(PrefabInstanceRecord::resolvedRevision — Editor 구성
//   값)다. Editor 구성 spawn은 비교만 한다(다르면 지금 원형으로 spawn하고 Warning). 레벨 쿠킹이
//   이 값을 그 prefab의 쿠킹 키로 바꾸고, Cooked 구성 spawn은 다르면 그 배치를 펼치지 않는다
//   (Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B3·B4).
// - layerRevisions: overrides의 NestedInstance 추가 노드 순서로 그 prefab의 쿠킹 키다(레벨 쿠커만
//   채운다 — 편집기 저장·캡처는 비운다). Cooked 구성 spawn은 수와 값이 층 원형의 G 키와 다르면 그
//   배치를 펼치지 않는다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9 4).
// - transform: 인스턴스 원점(Level 루트 기준 — 1차 배치는 부착 부모가 없다)이다.
// - overrides: 수집한 override 집합이다(PrefabOverrideSet 한도 — PrefabLimits.h).
// - entityFrame: 파생 틀이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2). 비면
//   [instanceGuid]이고, 노드 Entity = DerivePrefabAddressEntity(틀, e)다(PrefabInstanceEntity).
//   한 층 풀기가 남긴 인스턴스만 채운다(바깥 인스턴스 Guid부터 — 풀기 전 Entity를 그대로 낸다).
//   prefab 안 중첩 배치면 그 prefab 안 상대 사슬이다. 원소 0·MaxPrefabEntityPathDepth 초과·
//   [instanceGuid] 한 원소(정규형은 빈 배열)는 CorruptData·CorruptPackage다.
// - levelInstanceGuid: 바깥 레벨 셀에 구운 레벨 인스턴스의 Guid다(Docs/Design/WorldStreaming 3.8절
//   9). 레벨 쿠커만 채운다(편집기 저장·prefab 안 중첩 배치는 비운다). 비지 않으면 펼친 Actor의
//   Entity ID와 추적 열쇠를 그 레벨 인스턴스를 별도 Level로 읽었을 때와 같게 유도한다.
// - label·folderId: 편집기에 보이는 인스턴스의 이름과 레벨 폴더다(Docs/Design/Prefab/
//   37-Pf10LevelEditing.ko.md E10 — Actor::label_·folderId_와 같은 뜻, 쿠킹 데이터에 없다). 루트
//   Actor의 값이 아니라 배치의 값이라 override가 생기지 않는다. 이름이 비면 편집기는 에셋 이름을
//   쓴다.
//
// 크기: 배치 기록 전체가 Level 레코드 하나라 레벨 값 한도(LevelBody MaxLevelValueBytes 256MB)를
// 함께 쓴다 — override 없는 배치는 약 100byte라 한도는 override payload가 큰 레벨에서 먼저 닿는다.
ROCKS_STRUCT()
struct PrefabPlacement {
    ROCKS_GENERATED_BODY()

    explicit PrefabPlacement(Allocator& allocator) noexcept
        : prefab(allocator), layerRevisions(allocator), overrides(allocator), entityFrame(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          label(allocator)
#endif
    {
    }

    ROCKS_PROPERTY() Guid instanceGuid;
    ROCKS_PROPERTY() SoftObjectRef<PrefabAsset> prefab;
    ROCKS_PROPERTY() ContentHash baseRevision;
    ROCKS_PROPERTY(MaxElements = 1024) Array<ContentHash> layerRevisions;
    ROCKS_PROPERTY() Transform transform;
    ROCKS_PROPERTY() PrefabOverrideSet overrides;
    ROCKS_PROPERTY(MaxElements = 64) Array<Guid> entityFrame;
    ROCKS_PROPERTY() Guid levelInstanceGuid;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) String label;
    ROCKS_PROPERTY(EditorOnly) Guid folderId;
#endif
};

// frame이 instanceGuid 배치의 정규 파생 틀인지다(빈 배열 또는 원소 0 없음·길이
// MaxPrefabEntityPathDepth 이하·[instanceGuid] 한 원소가 아님 — 16.33.2절 O2). 배치 검증이 쓴다.
//
// 사용 예:
//   if (!IsCanonicalPrefabEntityFrame(placement.instanceGuid, placement.entityFrame.View())) {
//       /* CorruptData·CorruptPackage */
//   }
ROCKS_PREFAB_API bool IsCanonicalPrefabEntityFrame(const Guid& instanceGuid,
                                                   Span<const Guid> frame) noexcept;

} // namespace rocks
