#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabSpawn.h>

// 편집기 프리팹 override 수집이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.7절·13.7.1절 PF4e —
// UE 인스턴스 property override 기록 대응). spawn한 인스턴스 노드의 값을 원형 값과 단위마다 byte로
// 비교해 override 집합(PrefabOverrideSet)을 만든다. 같은 집합으로 다시 spawn하면 같은 인스턴스
// 상태가 된다(spawn 13.6절과 짝).
//
// 스레드: World 소유 스레드(편집기 게임 스레드) 전용이다.
namespace rocks {

// 명시 override 집합이다(13.8.1절 PF4e2 — 같은 값이어도 기록할 단위·key,
// PrefabExplicitOverrides.h).
class PrefabExplicitOverrides;

// 수집이 다음 집합으로 옮길 항목이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6절 PF7a1 —
// spawn이 적용하지 못한 고아·검토 항목). set은 그 인스턴스를 spawn한 집합(추적 항목 overrides)이고
// entries는 그 집합의 항목 번호다(추적 항목 unapplied — 값·key·추가만). 수집은 평소 결과를 만든 뒤
// 이 항목과 옮길 추가 노드를 주소로 둔 값·key를 옛 주소째 옮긴다: 지금 원형에 없는 원형 주소는
// 원형 부분 끝, 옮긴 추가 노드는 추가 부분 끝에 두고 옛 번호 → 새 번호로 주소·부모·payload 참조를
// 다시 쓴다. 같은 단위(값 (주소, 사슬)·key (주소, 사슬, keyKind, key)·추가 NodeGuid)나 사슬 접두가
// 겹치는 평소 항목이 있으면 평소가 이긴다.
struct PrefabCollectCarried {
    const PrefabOverrideSet* set = nullptr;
    Span<const PrefabOverrideEntryRef> entries{};
    // entries가 모자라다(추적 항목 unappliedIncomplete — 스크립트 재생성 listener가 잃은 노드의
    // override를 다 넣지 못했다, Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절 c6b-D4).
    // 참이면 수집은 Error 로그 뒤 InvalidArgument다(고아 override를 조용히 잃지 않는다).
    bool incomplete = false;
    // 이번 수집에서 빼는 추가 중첩 층의 NodeGuid G다(Docs/Design/Prefab 16.18절 — 세션의 층 빼기).
    // 경로 머리가 G인 옛 원형 주소는 원형 부분 끝에 넣지 않고 사용자가 지운 대상으로 본다: 그
    // 주소의 값·key와 그 아래 추가 노드는 Warning 뒤 버리고, payload 참조는 null과
    // PrefabReferenceToRemovedNode 진단이다. 옮긴 추가 노드 가운데 G 자신(NestedInstance)도
    // 버린다(남기면 다음 집합의 층 목록이 spawn 원형과 어긋난다).
    Span<const Guid> removedLayers{};
};

// 수집 입력이다(인스턴스 하나).
struct PrefabCollectInput {
    // 인스턴스 Guid다(spawn 결과 instanceGuid — 파생 Entity ID를 NodeGuid로 되돌린다).
    Guid instanceGuid;
    // 인스턴스 파생 틀이다(추적 항목 entityFrame — 비면 [instanceGuid], Docs/Design/Prefab/
    // 24-Pf7e3OneLevel.ko.md 16.33.2절 O2). World Entity를 인스턴스 지역 Entity로 되돌릴 때 쓴다.
    Span<const Guid> entityFrame{};
    // 원형 노드 순서의 인스턴스 handle이다(spawn의 nodes 출력 — 길이 = 원형 노드 수). null·죽은
    // handle·World 파괴 요청(정리 전) 노드와 지운 노드의 Outer 자손은 지운 노드다.
    Span<const ObjectHandle> nodes{};
    // spawn이 만든 추가 노드 대응이다(spawn의 added 출력 — 주소 순, null·죽은 handle은 지운 추가
    // 노드). 이 순서가 추가 노드 주소의 앞부분이라 수집 → spawn → 수집이 같은 주소다.
    Span<const PrefabSpawnedNode> added{};
    // 스크립트 재생성이 잃은 원형 노드 번호다(추적 항목 lostNodes — 오름차순, 원형 노드 수 미만,
    // Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절 c6b-D4). 그 노드는 nodes에서 null이어도
    // 삭제로 적지 않고(선언 subobject도 오류가 아니다), 최상위 root면 뿌리로 센다. 그 노드를
    // 가리키는 옮긴 항목(carried)은 버리지 않고 옛 주소째 옮긴다. 범위 밖이거나 정렬되지 않았으면
    // Error 로그 뒤 InvalidArgument다.
    Span<const uint32> lostNodes{};
    // 편집 중 더한 최상위 Actor다(그 아래 객체도 모은다 — 원형 노드는 넣지 않는다, 회수·파괴
    // 요청한 루트와 이미 모은 루트는 건너뛴다).
    Span<const ObjectHandle> addedRoots{};
    // 새로 모은 추가 노드(대응에 없는 노드 — Actor 포함, 선언 subobject는 파생 식이라 묻지
    // 않는다)의 NodeGuid를 묻는 콜백이다(편집 세션이 기억한다 — 같은 노드에 늘 같은 값).
    PrefabNodeGuids guids;
    // 명시 override다(null 가능 — 노드는 주소(경로 + NodeGuid)로 찾는다, 수집 동안 바꾸지 않는다).
    const PrefabExplicitOverrides* explicitOverrides = nullptr;
    // 선택 출력: 주소 번호 대응이다(null 가능 — Docs/Design/Prefab 15.29.3절 PF6e1). 들어올 때
    // 비우고, 성공하면 살아 있는 원형 노드·모은 추가 노드 handle → 수집 집합 주소 번호(1부터 —
    // out.addresses[번호 - 1])를 담는다. 실패하면 빈다. 추가 노드 번호는 spawn added 순번과 다를
    // 수 있다(죽은 추가 노드 건너뜀·추가 Actor 아래 새 객체·addedRoots).
    HashMap<ObjectHandle, uint32>* numbers = nullptr;
    // 선택 출력: 경로 frame과 다른 앵커 frame을 가진 앵커 root 수다(null 가능 — 수집이 그 root의
    // relative를 기록하되 다시 spawn하면 자리가 바뀐다고 Warning을 내는 경우, Docs/Design/Prefab/
    // 16-Pf7bInPlace.ko.md 16.24.2절 C4). 들어올 때 0으로 두고 수집이 성공하면 센 값을 담는다.
    uint32* frameMismatches = nullptr;
    // spawn에 준 집합이다(null 가능 — 추적 항목 overrides, Docs/Design/Prefab 15.29.15절). 원형이
    // 층 원형(LayeredNested() 비지 않음)이면 있어야 하고 그 NestedInstance 목록이 층 표와 같아야
    // 한다. 수집은 그 NestedInstance 추가 노드를 spawned의 상대 순서로 다른 추가 노드보다 앞에
    // 그대로 낸다(NodeGuid·prefab·transform — 객체가 없다). 평범한 원형이면 spawned에
    // NestedInstance가 없어야 한다.
    const PrefabOverrideSet* spawned = nullptr;
    // 흡수한 추가 중첩 층 G다(비어도 된다 — Docs/Design/Prefab/19-Pf7c2Apply.ko.md 추가 중첩 흡수:
    // 다음 기준 원형이 같은 중첩 배치 [G]를 가진 층). 수집은 그 G의 NestedInstance 항목만 내지
    // 않는다. 층 노드 주소는 경로 [G] 그대로라 다음 기준 원형의 중첩 노드로 풀린다. 원소마다
    // spawned NestedInstance(층 표)에 있어야 한다(없으면 Error 로그 뒤 InvalidArgument).
    Span<const Guid> absorbedNested{};
    // 인스턴스에서 빼는 객체다(null 가능 원소 — Docs/Design/Prefab 15.29.20절: 세션이 추가 중첩
    // 층을 뺄 때 그 층 노드와 그 아래 추가 노드). 수집하지 않고, 수집한 값이 그 객체를 가리키면
    // 파괴 대기 객체처럼 null과 PrefabReferenceToRemovedNode 진단이다. nodes·added·addedRoots와
    // 겹치지 않아야 한다(호출자 계약 — 겹치면 Error 로그 뒤 InvalidArgument).
    Span<const ObjectHandle> removed{};
    // 옮길 고아·검토 항목이다(빈 항목이면 옮기지 않는다 — PrefabCollectCarried).
    PrefabCollectCarried carried{};
    // 선택 출력: 옮긴 항목의 결과 위치다(null 가능 — Docs/Design/Prefab/17-Pf7cApply.ko.md
    // 16.29.5절, Apply가 옮긴 항목을 Carried로 분류한다). 들어올 때 비우고, 성공하면 out 안에서
    // carried가 옮겨 넣은 값·key·추가 항목의 (종류, out 위치)를 종류·위치 순으로 담는다. 평소 수집
    // 결과가 이겨 버린 옮긴 항목은 들지 않는다. 실패하면 빈다.
    Array<PrefabOverrideEntryRef>* carriedOut = nullptr;
    // 선택 출력: 원형 최상위 root(아래 수집 규칙의 원형 기준 판정 — 살아 있는 것만)의 out 주소
    // 번호다(null 가능 — Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.10절, Apply가 Placement를
    // 분류한다). 들어올 때 비우고, 성공하면 오름차순으로 담는다. 실패하면 빈다.
    Array<uint32>* topRoots = nullptr;
};

// prefabs World에 spawn한 archetype 인스턴스 하나의 override 집합을 out에 만든다(13.7.1절). out은
// 들어올 때 비우고 실패하면 빈다. issues는 진단을 끝에 붙인다(null이면 코드마다 Warning 로그 한
// 줄). failure는 들어올 때 비우고 실패하면 진단(없으면 None)과 오류를 담는다.
//
// 기록: 살아 있는 원형 노드마다 인스턴스 Record(참조 = 주소 번호, SoftEntityId = NodeGuid로
// 되돌림)와 원형 값(본문 노드 Record → 노드 기준 Record)을 override 단위마다 비교해 다르면 값
// 항목(Set·key 단위 Map 필드는 key 항목), 지운 노드는 부분 트리 꼭대기만 removed, 기록한 노드
// 타입의 버전은 typeVersions다. 추가 노드(13.7.2절 — 대응 → 원형 Actor·대응 Actor·추가 루트
// 아래 새 객체 순, 부모가 늘 앞)는 종류·부모·타입·이름·버전과 전부 저장 Record(소유 목록·Actor
// entityGuid·추가 루트 root 부착(앵커 없으면 relativeTransform도)·복제 제외 필드·Event 빼고)다.
// 모으지 않는 객체: 원형 노드 아래 선언 subobject, 저장 불가 클래스, 파괴 요청(자손도). 건너뛰는
// 단위: 소유 목록 필드, spawn이 정하는 단위(Actor entityGuid, 복제 제외 필드, 최상위 root의
// attachParent — relativeTransform은 인스턴스 root에 앵커가 있을 때만 비교한다,
// Docs/Design/Prefab 14.6절 PF5d3), Transient. explicitOverrides가 있으면 그 노드의 명시 단위는
// 원형과 같아도 값 항목, 명시 key는 이미 기록한 key·필드 통째 값이 아니면 인스턴스에 있을 때 지금
// 값의 넣기·쓰기, 없을 때 지움으로 기록한다 (13.8.1절). 지운 노드·주소 표 밖 NodeGuid의 명시 항목은
// 쓰지 않는다.
//
// 진단(issues — 수집은 계속한다): Event 필드 바인딩 차이(spawn이 만들지 않는 원형 바인딩 — 지운
// 노드 대상·사라진 함수 — 는 차이가 아니다), 원형 최상위 root를 인스턴스 노드에 붙인 변경, 원형
// Actor의 root를 다른 객체로 바꾼 변경, 원형에서 붙어 있던 root를 떼었는데 앵커가 없는 변경(그
// relative는 prefab 공간 값이 아니다 — Docs/Design/Prefab 14.6절)은 {PrefabOverridePathInvalid,
// Value, PrefabOverrideBodyEntry, 노드}(기록하지 않는다), 빼낸 객체(지운 노드·모으지 않는 객체·
// 파괴 요청 객체)를 가리키는 참조는 null로 쓰고 {PrefabReferenceToRemovedNode, Value|Added,
// PrefabOverrideBodyEntry|추가 노드 위치, 노드}, 추가 루트를 인스턴스 노드에 붙인 배치는
// {PrefabOverridePathInvalid, Added, 추가 노드 위치, 노드}(기록하지 않는다 — PF5),
// EditScope = Archetype 필드의 항목은 {PrefabEditScopeViolation, Value|Key, 정렬 뒤 항목 위치,
// 노드}(값은 기록한다), 추가 노드의 Event 바인딩(대상이 인스턴스 밖이어도)은
// {PrefabOverridePathInvalid, Added, 추가 노드 위치, 노드}(Record는 Event 없이 기록), 쓰지 못한
// 명시 단위·key(건너뛰는 단위·스키마가 바뀐
// 필드)는 노드마다 {PrefabOverridePathInvalid, Value|Key, PrefabOverrideBodyEntry, 노드}(기록하지
// 않는다). 최상위 root는 원형 기준(원형 Actor 노드의 원형 rootComponent 중 원형 attachParent가
// null인 것 — 인스턴스 root가 아니다)이다.
//
// 옮기기(input.carried — Docs/Design/Prefab 16.6절·16.15절): 옮긴 항목은 새 진단을 내지 않는다
// (spawn 때 냈다). 예외: 옮긴 payload 참조가 새 표에 없는 노드를 가리키면 null로 쓰고
// {PrefabReferenceToRemovedNode, Value|Added, PrefabOverrideBodyEntry|추가 노드 위치, 노드},
// 번호를 다시 쓸 수 없는 payload(옛 스키마 멤버·버전이 다른 자리의 참조)와 같은 타입을 다른
// 버전으로 쓰는 평소 항목이 있는 옮긴 항목은 Error 로그 뒤 버리고 {PrefabOverrideNeedsReview,
// Value|Key|Added, PrefabOverrideBodyEntry, 노드}다. 사용자가 지운 노드(부모가 사라진 옮긴 추가
// 노드·대상이 없는 옮긴 값·key)의 항목은 Warning 로그 뒤 버린다.
//
// 사용 예(편집기 — spawn한 인스턴스를 고친 뒤):
//   PrefabCollectInput input;
//   input.instanceGuid = spawned.instanceGuid;
//   input.entityFrame = record->entityFrame.View();   // 추적 항목 틀(빠뜨리면 InvalidArgument)
//   input.nodes = nodes;
//   PrefabOverrideSet set(allocator);
//   AssetDiagnostic failure;
//   if (auto collected = CollectPrefabOverrides(prefabs, *archetype, input, set, &issues,
//                                               &failure);
//       !collected) {
//       return collected;
//   }
//
// 오류(failure 진단): 원형이 Editor 구성이 아니거나 nodes 길이가 원형 노드 수와 다름·살아 있는 원형
// Actor의 entityGuid가 instanceGuid·entityFrame으로 계산한 값과 다름 InvalidArgument, 층 원형에
// spawned 없음·spawned NestedInstance 목록이 층 표와 다름·평범한 원형에 NestedInstance 있는
// spawned·spawned 층 표에 없는 absorbedNested InvalidArgument(Error 로그), carried 항목이
// 값·key·추가가 아니거나 그 목록 범위 밖이거나 set 없이 항목이 있음 InvalidArgument(Error 로그),
// 같은 handle이 두 노드 자리에 옴·원형 Outer 아래에 있지 않은 노드(옮긴 노드 — PF5)
// InvalidArgument, 추가 노드 모양 위반(Outer가 표 밖인 Actor 아닌 객체·노드 아래 Actor — 옮긴 노드,
// 부모 있는 노드의 빈 이름, 소유 타입 표에 없는 선언 subobject, 추가 선언 subobject 아래 선언
// subobject)·added의 handle 중복·addedRoots의 null·원형 노드(지운 것 포함)·Actor 아닌 객체·NodeGuid
// 0 InvalidArgument, 이 인스턴스 표에 없는 PrefabNode 출처 객체(다른 인스턴스의 노드)가 대응
// 항목·추가 루트이거나 노드 아래에 있음 InvalidArgument(Docs/Design/Prefab 14.4절 — Runtime 출처
// 객체는 저장 불가 클래스처럼 부분 트리째 모으지 않는다), NodeGuid 겹침
// InvalidArgument·PrefabDuplicateNodeGuid, 다른 Registry의 added·addedRoots WrongContext, 살아 있는
// 노드가 다른 Registry의 handle WrongContext, 노드 타입이 원형 노드 타입과 다름 InvalidArgument,
// 선언 subobject 노드 삭제·실효 루트 0개 InvalidArgument·PrefabRemoveNotAllowed, 주소 표 밖의 살아
// 있는 대상을 가리키는 참조 InvalidArgument·PrefabExternalReference, 원형 rootComponent 번호 범위
// 밖 CorruptData, 원형 본문 읽기·기준 Record·인코딩 오류(그대로), 집합 검증 실패
// (ValidatePrefabOverrideSet — 한도 CapacityExceeded·PrefabOverrideLimit), 할당 실패 OutOfMemory.
ROCKS_PREFABEDITOR_API Result<void>
CollectPrefabOverrides(PrefabWorld& prefabs, const PrefabArchetype& archetype,
                       const PrefabCollectInput& input, PrefabOverrideSet& out,
                       Array<PrefabOverrideIssue>* issues = nullptr,
                       AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
