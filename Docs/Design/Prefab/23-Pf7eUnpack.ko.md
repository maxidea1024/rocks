# Prefab 23. PF7e Unpack

[README](README.ko.md)의 16.32절이다. 개정 125에서 PF7e 상세(구현 전 확인)를 적었고, 개정 126에서 리뷰(필수 1·권장 8·사소 7)를 반영하고 PF7e1을 구현했으며, 구현 리뷰(필수 1·권장 4·사소 4)도 반영했다(16.32.8절). 개정 127에서 PF7e2 상세를 적고 교차검증을 반영했다(16.32.6절). 16.4절 P7-D9와 16.31절(PF7e0 — `ObjectRegistry::SetOrigin`)을 잇는다.

### 16.32 PF7e — 인스턴스 풀기(Unpack)

Unpack은 추적 prefab 인스턴스를 평범한 본문 객체로 바꾼다. 같은 객체가 그대로 남되 prefab과의 연결(추적 항목·배치 기록·생성 출처·앵커)만 없어진다. 그 뒤 prefab을 고쳐도 이 객체들은 따라가지 않는다.

#### 16.32.1 UE·Unity 대조

UE 5.8.4(commit `f45729c0b6f097038e72b52d366a62baeca3275b`):

- `ULevelInstanceSubsystem::BreakLevelInstance(LevelInstance, Levels = 1, OutMovedActors, Flags)`(Engine/Private/LevelInstance/LevelInstanceSubsystem.cpp:1640). 기본은 한 층이다.
- `BreakLevelInstance_Impl`(:1686)은 Level Instance의 Actor를 모아 `EditorLevelUtils::CopyActorsToLevel`(:1785)로 현재 Level에 복사한다. 새 Actor라 정체성이 바뀐다. 그 뒤 Level Instance Actor를 파괴한다.
- `Levels > 1`이면 옮긴 Actor 가운데 Level Instance를 다시 깬다(:1855 루프, :1857 재귀). `Levels = 1`이면 안쪽 Level Instance는 Level Instance Actor로 남는다.
- undo가 되지 않는다. 깨기 중에 `GEditor->Trans->Reset`(:1844)으로 undo 버퍼를 비운다.
- Level Script가 있는 Level Instance는 깨지 않는다(:1705의 검사 — 경고 뒤 돌아간다).

Unity(`PrefabUtility.UnpackPrefabInstance(root, PrefabUnpackMode, InteractionMode)`):

- `OutermostRoot`는 바깥 한 층만 푼다(안쪽 prefab 인스턴스는 인스턴스로 남는다). 편집기 기본 메뉴 "Unpack"이 이것이다. `Completely`는 모두 푼다.
- 같은 GameObject가 남고 undo가 된다.

#### 16.32.2 결정

- **U1 — 완전 풀기 먼저, 한 층 풀기는 PF7e3**: PF7e1·PF7e2의 Unpack은 인스턴스와 그 안 중첩 인스턴스를 모두 푼다(Unity `Completely`, UE `Levels` 무한).
  - 지금 배치 형식으로는 한 층 풀기가 Entity를 지키지 못한다. 안쪽 중첩 N의 노드 Entity는 `Derive(I, AddressEntity([N], X))` = `Derive(I, Derive(N, X))`다. instanceGuid 하나 J로 `Derive(J, X)`가 이 값이 되게 할 수 없다(파생 식 12.4·15.2절 — 합성 `Derive(Derive(I, N), X)`와도 다르다).
  - 파생이 합성형이므로 배치 기록에 파생 기준을 더하면 된다. 안쪽 N을 "파생 기준 (I, [N])을 가진 추적 인스턴스"로 남기고, 노드 Entity를 `Derive(I, AddressEntity([N] ++ path, X))`로 계산한다. I의 override 가운데 [N, …] 주소 항목은 접두를 떼어 N의 새 기록으로 옮긴다.
  - 이것이 **PF7e3(한 층 풀기 — Unity `OutermostRoot`, UE `Levels = 1`)**이다. 배치 기록 `entityBase`, spawn·수집·저장·복제(PF5g)의 파생 기준 처리가 필요하므로 PF7e2 뒤에 상세를 적고 구현한다. 그때 기본 동작을 한 층 풀기로 할지도 정한다(UE·Unity 기본은 한 층).
- **U2 — 대상과 단계**:
  - PF7e1은 편집 World의 레벨 배치 추적 인스턴스다.
  - PF7e2는 prefab 편집 세션의 중첩 인스턴스(`Nested()` 원소)다. 풀린 노드가 prefab 본문 노드가 되어 NodeGuid와 다른 인스턴스 override 주소가 함께 바뀐다(16.32.6절 — 주소 별칭 표로 잇는다).
  - 세션 `Variant()`(variant 편집의 기준 인스턴스)는 풀지 않는다(InvalidArgument). 그것을 풀면 variant가 기준 없는 prefab이 된다. 그것은 별도 기능이다.
  - 추적하지 않은 spawn(무효 id)·게임·Tryout World는 Unsupported다(편집기 기능 — UE·Unity도 편집기 전용). 낡은 id는 StaleHandle이다.
- **U3 — 정체성 유지**: 객체 handle·이름·Outer·Actor `entityGuid`(레벨 지역 파생 값 `Derive(I, AddressEntity(path, X))`)·World Entity 색인을 그대로 둔다.
  - 레벨 본문의 `SoftEntityId`와 세이브 참조가 그대로 맞는다.
  - 다음 저장부터 이 값은 평범한 본문 Actor의 영속 Entity Guid다(P7-D9).
  - UE는 복사라 정체성이 바뀐다. Rocks가 더 낫다.
- **U4 — 생성 출처**: Settle 뒤 인스턴스 Actor마다 부분 트리(`World::CollectSubtree`)를 훑는다.
  - `PrefabNode`·`InstanceAdded` 객체는 `SetOrigin(Default)`로 바꾼다.
  - `ClassSubobject`는 그대로다.
  - 생존이 아닌 객체(`RequestDestroy`만 받은 Inner — `InspectLifecycle`이 Alive 아님)는 건너뛴다(16.31.4절).
  - 중첩 인스턴스 노드도 같은 부분 트리 안이라 모두 바뀐다(U1, 16.31.4절의 "전체를 한 번에").
  - 추적 항목 `nodes`·`added`의 살아 있는 handle이 훑은 부분 트리 밖에 있으면 그 노드는 출처를 바꾸지 못해 어느 인스턴스에도 속하지 않는 prefab 노드로 남는다. 아무것도 바꾸기 전이므로 InvalidArgument(Error 로그)로 거부한다(불변식 — 노드는 인스턴스 Actor 아래에만 있다).
- **U5 — Transform 굽기**: 추적 인스턴스의 root는 앵커로 놓인다(14.6절). 앵커는 저장되지 않으므로 풀 때 relative에 굽는다.
  - 대상은 인스턴스 Actor 부분 트리의 앵커 있는 Component **모두**다. World는 "앵커는 Actor root에만 있다"를 보장하지 않는다(`Actor::SetRootComponent`는 앵커를 옮기지도 지우지도 않는다). root만 보면 남은 앵커가 저장·다시 열기에서 위치를 바꾼다.
  - 굽기는 World 기본 연산 `World::BakeComponentAnchor`다(16.32.3절). relative 쓰기와 앵커·frame 지우기를 한 번에 하고 Transform 통지를 한 번만 낸다. 그래서 관찰자는 중간 상태(구운 relative × 남은 앵커)를 보지 않는다.
  - 구운 relative는 `BakeAnchoredRelative(relative, frame, anchor)`이고, 절대 성분(`absoluteLocation`·`Rotation`·`Scale`)은 옛 relative 성분을 그대로 둔다. 월드 행렬에서 절대 성분은 앵커와 부모를 보지 않고 relative 성분이기 때문이다(SceneComponent `WorldMatrix`). 이것은 AttachTo KeepWorld의 절대 성분 규칙(지금 월드 값 = relative 성분)과 같다.
    - 부착 부모가 있고 부모 frame scale이 비균일이면 절대 성분이 근사다. 절대 scale이면 곱의 회전 분해가, 절대 회전이면 scale 분해가 자식 성분에 따라 달라진다. 부모가 없는 root는 정확하다. AttachTo KeepWorld와 같은 한계이고 UE도 같다(주의만 둔다).
  - 앵커와 frame이 모두 항등이면 곱하지 않고 relative bit를 그대로 둔다(저장 byte가 바뀌지 않는다).
  - shear라 굽지 못하면 Unsupported·`PrefabTransformShear`이고 아무것도 바꾸지 않는다. 모든 대상을 먼저 계산한다(`World::ComputeComponentAnchorBake`).
- **U6 — Level 목록과 장부**:
  - 인스턴스 Actor를 Level `spawnedActors`(Transient)에서 `actors`(영속) 끝으로 옮긴다. 순서는 추적 항목 `actors` 순서다.
  - Actor 장부 칸 둘(`ledgerEntry`·`ledgerInstance`)은 0으로 한다(통지 없음 — PrefabWorld가 직접 센다).
  - 원형 사용 계수는 옮긴 Actor 수만큼 내리고 0이면 자리를 비운다(lease 반납). 자리가 lease를 쥐면 떼기는 계수와 무관하게 그 사본을 undo 상태로 넘긴다. 다시 넣기는 그 사본으로 자리를 얻거나 lease 없는 자리를 채운다. 계수가 남아도 사본을 뜨는 까닭은 둘이다. 풀어 둔 동안 다른 인스턴스가 모두 사라져 자리가 lease를 반납해도 되돌리기가 같은 상주를 얻는다. Restore 실패 뒤 다시 떼기도 채운 lease를 돌려받는다(편집기 공급은 lease 없는 spawn이지만 계약은 일반으로 둔다).
  - 추적 항목은 표에서 떼어 undo 상태로 넘긴다. id는 낡는다(`FindInstance`·`InstanceOf` 무효).
  - World 쪽은 새 API `World::MoveActorsToList`다(16.32.3절).
  - 풀린 Actor는 더 이상 hold가 아니므로 `DestroyActor`가 받는다(일반 삭제·undo). 되돌린 뒤에는 다시 거부한다.
- **U7 — override와 편집기 표**: 적용한 값은 이미 객체에 있으므로 사라지는 것은 기록뿐이다.
  - 적용하지 못한 항목(`unapplied` — 고아·검토)은 쓸 곳이 없어 버린다. 결과에 수를 담고 Warning 한 줄을 남긴다. undo 상태에는 남는다.
  - 다음은 편집기(ST)가 쥐는 인스턴스 귀속이다. 편집기가 Unpack 편집 안에서 지우고 undo 기록에 둔다.
    - 명시 override 표지(`PrefabExplicitOverrides`).
    - sync fill의 `addedRoots`(편집 세션이 인스턴스에 귀속시킨 평범한 Placed Actor — 추적 항목 `actors`에 없어 U4·U6이 보지 않는다). 풀린 뒤 이 Actor는 귀속 없는 본문 Actor다.
    - `PrefabInstanceId`를 열쇠로 쓰는 편집기 표는 Restore가 준 새 id로 다시 매긴다.
  - 외곽선(outliner)의 prefab 표시는 편집기가 Unpack·Restore 결과로 갱신한다. `MoveActorsToList`는 통지가 없고 EditorBackend는 prefab을 모른다. 선택은 handle이 같아 유지된다.
- **U8 — 배치 기록·행**:
  - 다음 sync가 이 인스턴스를 내지 않아 Level 배치 원소가 빠진다.
  - 본문 → 인스턴스 노드 참조 행(`expandedReferences`)은 다음 저장에서 평범한 객체 참조가 된다(대상이 본문이 되었다 — 행은 저장 때 그래프에서 다시 만들고 소속은 Level 목록으로 판정한다).
  - 풀린 객체 → 다른 추적 인스턴스 노드 참조는 그 인스턴스로 가는 본문 행이 된다.
  - 풀린 root가 다른 추적 인스턴스의 Component에 부착되어 있으면 `attachParent` 자리가 행이 될 수 없어 저장이 `ExpandedPrefabReference`로 거부된다. 풀기 전에도 부착 인스턴스는 저장할 수 없었으므로(수집 InvalidArgument) 퇴행은 아니다. 부모가 본문 Actor면 저장된다.
  - sync 기본 NodeGuid 표(handle 열쇠)는 그대로 둔다. undo로 되살아난 인스턴스의 추가 노드가 같은 NodeGuid를 다시 받는다.
  - 보관 원소(spawn 실패 `CollectFailed`·`KeepPlacement`)는 추적 항목이 없어 풀 수 없다. 풀린 뒤 같은 instanceGuid의 보관 원소를 다시 시도하면 Entity가 겹치고, 편입이 World Entity 유일성으로 거부한다(AlreadyExists — 보관 원소는 남는다).
- **U9 — undo**: `PrefabUnpackState`가 다음을 쥔다.
  - 떼어 낸 추적 항목(원형·override 기록·노드 표·`unapplied`·원점·부착 부모째)과 원형 사용 자리의 lease 사본
  - 바꾼 출처 표 (handle, 옛 출처)
  - 구운 Component 표 (component, 옛 relative, 앵커, frame, 구운 relative, 부착 부모)
  - 인스턴스 Actor 부분 트리의 살아 있는 handle 전체
  - `RestorePrefabUnpack`이 같은 handle로 되돌린다. Actor를 다시 `spawnedActors`로 옮기고, 장부 칸을 다시 쓰고, 계수를 올리고, 항목을 다시 넣고(새 id), 출처·relative·앵커를 되쓴다.
  - redo는 Unpack을 다시 부른다.
  - undo 순서(뒤 편집을 먼저 되돌림)가 되돌릴 때의 상태를 풀었을 때와 같게 만든다는 전제다. 다음이 어긋나면 아무것도 바꾸지 않고 InvalidArgument(Error 로그)다.
    - 출처를 바꾼 객체가 살아 있고 출처가 Default다.
    - 구운 Component에 앵커가 없고, 지금 relative가 구운 값과 같고(다르면 옛 relative로 덮을 때 사용자 변경을 조용히 잃는다), 부착 부모가 풀 때와 같다(다른 부모 frame에 옛 앵커를 두면 월드가 틀린다).
    - 인스턴스 Actor가 Level `actors`의 끝 N개이고 순서가 같다(redo가 다시 끝에 붙이므로 저장 byte 왕복의 전제다).
    - 각 Actor 부분 트리의 살아 있는 handle 집합이 풀 때와 같다(풀린 뒤 더한 Component가 남으면 되살아난 인스턴스의 수집이 새 추가 노드로 잡아 배치 기록이 바뀐다).
    - 같은 열쇠의 추적 항목이 없다(AttachInstance AlreadyExists — 그대로 돌려준다). Level이 살아 있고 파괴 대기가 아니다(MoveActorsToList Destroyed — 그대로 돌려준다).
  - 풀어 둔 동안 원형이 저장되면 전파(`RebasePrefabWorldInstances`)는 PrefabWorld에 없는 이 인스턴스를 건너뛰었다. 에셋 저장은 레벨 undo 밖이다. 그래서 Restore는 되돌린 뒤 같은 인스턴스 전파 `RebasePrefabInstance`를 이어 부른다(키가 같으면 바꾸지 않는다). 전파 결과는 Restore 결과에 담는다. 기존 인스턴스 삭제 undo가 다시 spawn으로 늘 새 원형을 쓰는 것과 같은 결과다.
    - 주의: 그 전파가 노드를 다시 spawn하면 풀기 전 undo 기록이 가리키던 handle은 낡는다. 일반 전파와 같은 한계다.
  - UE는 undo를 지운다. Rocks가 더 낫다.
- **U10 — 순서와 원자성**:
  1. 검사(세션 원소·World·id)와 Settle
  2. 대상 모으기: 살아 있는 Actor, 부분 트리, 출처 표, 구울 Component와 구운 값 계산(shear 포함), 용량 확보
  3. 항목 떼기(목록·장부·계수·표 — `DetachInstance`, 실패하면 아무것도 바뀌지 않음)
  4. 출처(실패 없음 — 2에서 생존·바꿀 수 있는 출처를 확인했다)
  5. 굽기(마지막 — 통지가 나간다)
  - 통지 안 관찰자는 이미 풀린 최종 상태(항목 없음·출처 Default·앵커 없음)만 본다. 관찰자가 그 안에서 다음 대상 Component를 바꾸거나 없애는 것은 계약 위반이다. 그 Component의 굽기 실패는 Error 로그를 남기고 나머지를 계속한 뒤 첫 오류를 돌려준다(인스턴스는 풀린 상태이고 undo 상태는 결과에 있다 — 되돌리기는 앵커 남음으로 거부된다). relative가 쓰였는데 통지만 실패한 경우는 굽기가 끝났으므로 성공으로 센다(World 기본 연산이 Warning을 남기고 성공을 돌려준다).
  - **부른 쪽은 Unpack이 오류여도 `out.before.detached.record`가 있으면 undo를 기록해야 한다.** 기록하지 않으면 풀린 인스턴스를 되돌릴 길이 없다.
  - Restore 순서: 상태 확인 → 항목 다시 넣기(`AttachInstance`) → 출처 → 앵커(`World::RestoreComponentAnchor` — 마지막) → 전파. 앵커 되쓰기가 실패하면(할당 실패·관찰자 계약 위반) 다음 순서로 되돌린다.
    1. 항목을 먼저 다시 뗀다(`DetachInstance`). 실패한 되쓰기는 앵커를 남기지 않는다(World 계약).
    2. 다시 떼기가 성공하면 출처를 Default로 돌리고, 앞서 되쓴 Component를 구운 값으로 다시 굽고, state는 다시 뗀 항목을 담는다.
    3. 다시 떼기마저 실패하면 인스턴스 쪽으로 일관되게 둔다. 추적된 채 출처는 되돌렸고 앵커는 실패한 칸 앞까지 되썼다. Error 로그를 남기고, `out.restored`가 그 id이며 state는 빈다. 출처만 Default인 추적 인스턴스를 남기면 다음 수집이 모든 노드를 추가 노드로 잡으므로 그렇게 두지 않는다.
- **U11 — 레벨 인스턴스 Level**: 편집 World의 `OpenLevel`에는 레벨 인스턴스 Guid가 없다(11-Pf5Placement 14.7절). 그래서 PF7e1에서는 생기지 않는 경우다. 편집 World에 레벨 인스턴스 Level이 생기면 같은 규칙이다(Actor 저장 값 `entityGuid`는 레벨 지역 값이고 World 안 ID는 그대로다).
- **U12 — 추가 중첩(층 원형) 인스턴스**: 층 원형 인스턴스도 같은 길이다. 레벨 저장이 거부하던 추가 중첩이 본문 객체가 되므로 저장할 수 있게 된다.

#### 16.32.3 World — 목록 옮기기와 앵커 굽기

```cpp
// actors(이 편집 World의 한 Level에 든 Actor)를 그 Level의 목록 list로 옮긴다(Docs/Design/Prefab
// 16.32절 — prefab Unpack과 그 undo). 원래 목록에서 떼고(편집 World의 actors는 순서를 지켜 뗀다)
// list 끝에 actors 순서로 붙이며 레코드의 목록 표지·위치와 외부 장부 칸 둘을 ledgerEntry·
// ledgerInstance로 바꾼다(통지 없음 — 장부 주인이 직접 센다). Placed로 옮길 때 장부 칸은 0이어야
// 한다(영속 목록 Actor는 장부 칸이 없다). 레코드의 다른 칸(Entity ID·클러스터·hook 상태·앵커)은
// 그대로다. 모두 검사하고 붙인 뒤 떼므로 실패하면 아무것도 바뀌지 않는다.
//
// 오류: 편집 World가 아님 Unsupported, Created InvalidArgument, 종료 이후 ShuttingDown, hook 안
// Busy, 빈 actors·중복·Level이 섞임·이미 list에 있음·Placed인데 장부 칸·ledgerInstance만 있음·장부를
// 묶지 않았는데 장부 칸 InvalidArgument, 이 World의 Actor가 아님 StaleHandle, 파괴 대기 Actor·
// 파괴 대기 Level Destroyed, Level 배열 한도 초과(MaxElements)·할당 실패는 그 오류.
Result<void> MoveActorsToList(Span<const ObjectHandle> actors, ActorAdoptList list,
                              uint32 ledgerEntry = 0, uint32 ledgerInstance = 0) noexcept;

// component 앵커를 relative에 구운 값이다(바꾸지 않는다 — 굽기 전 검사). 값은 BakeAnchoredRelative
// (relative, frame, anchor)이고 절대 성분은 relative 성분 그대로다. 앵커·frame이 모두 항등이면
// relative 그대로다. 오류: 레코드 없음·SceneComponent 아님·Mobility 위반 InvalidArgument, 파괴 대기
// Destroyed, 앵커 없음 NotFound, shear Unsupported.
Result<Transform> ComputeComponentAnchorBake(ObjectHandle component) noexcept;

// component 앵커를 relative에 굽고 앵커·frame을 지운다(16.32절 U5). relative 쓰기는 생성 setter라
// 변경 통지가 나가고 Transform 효과(월드 행렬 dirty·Transform 통지)는 한 번이다. relative가
// null이 아니면 계산하지 않고 그 값을 쓴다(Restore 실패 되돌림 — 지난 굽기 값). 구운 relative를
// 돌려준다. 오류는 ComputeComponentAnchorBake와 같고 relative 쓰기 오류(Busy 등)면 바뀌지 않는다.
// 통지 안 관찰자가 앵커를 다시 걸면 InvalidArgument(Error 로그 — 그 앵커를 둔다). 쓰였는데 통지만
// 실패했으면 성공(Warning 로그)이다.
Result<Transform> BakeComponentAnchor(ObjectHandle component,
                                      const Transform* relative = nullptr) noexcept;

// 앵커 없는 component에 relative·앵커·frame을 함께 둔다(굽기의 undo). 앵커·frame 표를 먼저 넣고
// (할당) relative를 쓴 뒤 Transform 효과는 한 번이다. 오류: 앵커가 이미 있음·무효 Transform
// InvalidArgument, 그 밖은 SetComponentAnchor와 같다 — 실패하면 바뀌지 않는다(앵커를 남기지
// 않는다). 쓰였는데 통지만 실패했으면 성공(Warning 로그)이다.
Result<void> RestoreComponentAnchor(ObjectHandle component, const Transform& relative,
                                    const Transform& anchor,
                                    const ComponentAnchorFrame& frame) noexcept;
```

- 굽기·되쓰기는 앵커 표지(`anchored_`)를 먼저 바꾸고 relative를 쓴다. 쓰기의 변경 통지 안 관찰자는 최종 월드 행렬을 본다. 쓰기가 실패하면 표지를 되돌린다(표 지우기는 쓰기 성공 뒤라 다시 넣는 할당이 없다). 그래서 굽기 통지 동안 `GetComponentAnchor`는 아직 앵커를 돌려준다. 관찰자는 앵커를 바꾸지 않는다는 계약이고, 굽기는 쓰기 뒤 표지를 다시 보아 관찰자가 앵커를 다시 걸었으면 표를 지우지 않고 Error 로그와 InvalidArgument다.

#### 16.32.4 PrefabWorld — 항목 떼기·다시 넣기

```cpp
// 뗀 추적 항목과 원형 사용 자리의 lease 사본이다(Unpack undo 상태).
struct PrefabDetachedInstance {
    UniquePtr<PrefabInstanceRecord> record;
    AssetLease lease;  // 떼기 때 자리가 쥐던 lease의 사본(없었으면 무효)
};

// id 추적 항목을 떼어 돌려준다(16.32절 — Unpack). 살아 있는 인스턴스 Actor(World 레코드가 있는
// 것 — 항목 actors를 그것으로 줄인다)를 World::MoveActorsToList(Placed)로 영속 목록에 옮기고(장부
// 칸 0) 원형 사용 계수를 그 수만큼 내린 뒤(0이면 자리를 비운다 — 자리가 lease를 쥐면 계수와
// 무관하게 사본을 먼저 뜬다) 항목을
// 표에서 뺀다(id 낡음, liveActors = 옮긴 수). 소유 스레드에서 부른다. 오류: 무효·낡은 id
// StaleHandle, 살아 있는 Actor 없음 InvalidArgument(Error 로그), MoveActorsToList의 오류, lease
// 사본·할당 실패 — 실패하면 아무것도 바뀌지 않는다.
Result<PrefabDetachedInstance> DetachInstance(PrefabInstanceId id) noexcept;

// DetachInstance가 뗀 항목을 다시 넣는다(Unpack undo): 원형 사용 자리를 얻어(lease가 유효하면 그
// 사본으로) 계수를 올리고 항목을 표에 넣은 뒤 actors를 World::MoveActorsToList(Spawned, 사용 자리
// + 1, 항목 자리 + 1)로 실행 중 생성 목록에 되돌린다. 새 id를 돌려주고 detached는 빈다. 오류:
// null·actors가 빔·liveActors가 actors 수와 다름 InvalidArgument, 같은 열쇠의 항목이 있음
// AlreadyExists, MoveActorsToList의 오류, 할당 실패 — 실패하면 아무것도 바뀌지 않고 detached는
// 그대로다.
Result<PrefabInstanceId> AttachInstance(PrefabDetachedInstance& detached) noexcept;
```

#### 16.32.5 PrefabEditor — `UnpackPrefabInstance`·`RestorePrefabUnpack`

```cpp
// 풀기에서 바꾼 객체 하나의 옛 생성 출처다.
struct PrefabUnpackOrigin {
    ObjectHandle object;
    ObjectOrigin origin = ObjectOrigin::Default;
};

// 풀기에서 구운 Component 하나다.
struct PrefabUnpackAnchor {
    ObjectHandle component;
    Transform relative;        // 옛 relative
    Transform anchor;
    ComponentAnchorFrame frame;
    Transform baked;           // 구운 relative
    ObjectHandle attachParent; // 풀 때의 부착 부모
};

// 풀기의 undo 상태다(RestorePrefabUnpack이 소비한다).
struct PrefabUnpackState {
    PrefabDetachedInstance detached;
    Array<PrefabUnpackOrigin> origins;
    Array<PrefabUnpackAnchor> anchors;
    Array<ObjectHandle> subtree;  // 인스턴스 Actor 부분 트리의 살아 있는 handle(Actor 순)
};

struct PrefabUnpackResult {
    PrefabUnpackState before;
    uint32 actors = 0;            // 옮긴 Actor 수
    uint32 objects = 0;           // 출처를 바꾼 객체 수
    uint32 bakedAnchors = 0;      // 앵커를 구운 Component 수
    uint32 droppedUnapplied = 0;  // 버린 unapplied 항목 수
};

// placements World의 레벨 배치 추적 인스턴스 instance를 푼다(16.32.2절 U1–U12).
// 오류: 편집 World·Editor 구성 아님 Unsupported(Error 로그), Settle 오류, 무효 id Unsupported,
// 낡은 id StaleHandle, sessions에 null이 있거나 instance가 그 Variant()·Nested() 원소
// InvalidArgument(Error 로그 — PF7e2 전), shear Unsupported(PrefabTransformShear), 굽기 검사 오류,
// 추적 노드가 Actor 부분 트리 밖 InvalidArgument(Error 로그), DetachInstance의 오류, 할당 실패 —
// 여기까지는 아무것도 바뀌지 않는다. 굽기 단계의 실패(관찰자 계약 위반)는 Error 로그 뒤 첫 오류이고
// 인스턴스는 풀린 상태다(out.before 유효 — 부른 쪽은 오류여도 undo를 기록한다).
Result<void> UnpackPrefabInstance(PrefabLevelPlacements& placements,
                                  Span<PrefabEditSession* const> sessions,
                                  PrefabInstanceId instance, PrefabUnpackResult& out,
                                  AssetDiagnostic* failure = nullptr) noexcept;

struct PrefabUnpackRestoreResult {
    PrefabInstanceId restored;   // 다시 넣은 id
    PrefabRebaseResult rebase;   // 이어 부른 전파의 결과(rebase.current가 지금 id)
};

// state(풀기의 before)로 되돌리고 같은 인스턴스 전파를 이어 부른다(U9). 성공하면 state는 빈다.
// 오류: 빈 state·상태 어긋남 InvalidArgument(Error 로그), 편집 World 아님 Unsupported, Settle
// 오류, AttachInstance의 오류 — 실패하면 아무것도 바뀌지 않고 state는 그대로다. 앵커 되쓰기 오류는
// 항목을 다시 떼고 되돌린 뒤 그 오류다(U10 — 다시 떼기마저 실패하면 추적된 채 out.restored). 전파
// 오류는 out.rebase.error(되돌리기는 끝났다 — Warning 로그)다.
Result<void> RestorePrefabUnpack(PrefabPlacementSync& sync,
                                 Span<PrefabEditSession* const> sessions,
                                 PrefabUnpackState& state, PrefabUnpackRestoreResult& out,
                                 AssetDiagnostic* failure = nullptr) noexcept;
```

#### 16.32.6 PF7e2 — 세션 중첩 풀기

prefab P 편집 세션의 중첩 인스턴스 N(`Nested()` 원소)을 풀면 N의 노드가 P의 본문 노드가 된다. 개정 127에서 상세를 적고 교차검증(필수 3·권장 5·사소 4)을 반영했다. 두 단계로 나눈다.

- **PF7e2a**: 주소 별칭 표(asset `aliases`), 원형의 별칭 해석, 편집 파이프라인 정규화.
- **PF7e2b**: 세션 풀기·되돌리기와 저장이 별칭을 쓰기.

**대조**: Unity는 prefab 에셋 안의 중첩 인스턴스를 풀어도 객체의 fileID가 그대로다. 중첩 객체의 P 지역 fileID가 이미 (인스턴스 fileID, 원본 fileID)의 합성값이라, 바깥 인스턴스의 override가 풀린 뒤에도 같은 객체를 가리킨다. Rocks 원형의 노드 색인 열쇠도 주소 Entity(`DerivePrefabAddressEntity(path, X)` — 합성형)라 같은 성질이 있다. 다만 색인은 찾은 노드의 경로가 요청 경로와 같은지 확인하므로, 별칭 표로 그 확인을 대신한다. UE는 Level Instance 깨기가 복사라 해당 기능이 없다.

##### NodeGuid 규칙(U13)

- **전제**: 세션은 중첩 N을 배치의 instanceGuid N으로 추적 spawn한다(`SpawnPrefabPlacement`). 풀린 노드의 인스턴스 안 주소가 ([N] ++ p, X)이면, 그 Actor의 `entityGuid`는 `Derive(N, AddressEntity(p, X))` = `AddressEntity([N] ++ p, X)`다. 연 Level에 레벨 인스턴스 Guid가 있어도 저장 값 `entityGuid`는 지역 값이라 같다.
- "N 원형"은 N 추적 항목의 `record.archetype`이다. N이 층 원형(추가 중첩이 있는 집합)으로 spawn됐으면 층 원형이고, 그래서 [N, G, …] 노드도 포함한다.
- 풀린 노드의 새 본문 NodeGuid는 다음과 같다.
  - Actor: `entityGuid`(세션 본문 Actor 규칙 — 값이 이미 `AddressEntity([N] ++ p, X)`다).
  - 선언 subobject가 아닌 나머지 노드(Component·Inner Object): `AddressEntity([N] ++ p, X)`. 세션 대응표에 넣는다.
  - 선언 subobject: 본문 규칙 `PrefabSubobjectNodeGuid(소유 노드의 새 NodeGuid, id)`. 본문 검증(`ValidatePrefabNodeInfo`)이 이 규칙을 강제하므로 다른 값을 쓸 수 없다. 옛 주소 ([N] ++ p, `PrefabSubobjectNodeGuid(X, id)`)의 Entity와 다르다. 그래서 별칭이 필요하다.
  - N 집합의 추가 노드 G(원형 안 주소 ([N], G)): 같은 규칙에 p = []를 쓴다(Actor는 `entityGuid` = `Derive(N, G)`). 추가 Object의 선언 subobject는 원형 안 주소가 ([N], `PrefabSubobjectNodeGuid(G, id)`)(15.29.11절)이고 새 NodeGuid는 `PrefabSubobjectNodeGuid(G의 새 NodeGuid, id)`다. NestedInstance 추가 노드는 객체가 없어 대상이 아니다(그 안 노드는 층 원형 노드로 위 규칙을 따른다).
- 결과: P의 다른 인스턴스 I에서 Actor Entity `Derive(I, 새 NodeGuid)`가 풀기 전 `Derive(I, AddressEntity([N] ++ p, X))`와 같다. 레벨의 `SoftEntityId`가 그대로 맞는다.
- 선언 subobject가 아닌 노드는 옛 주소와 새 주소의 주소 Entity 열쇠가 같다. 어긋나는 것은 선언 subobject뿐이다. 주소 Entity를 열쇠로 쓰는 표(명시 표지·교차 행 대상 표·병합 `slots`)가 이 차이를 다뤄야 한다(U14).
- 새 본문 NodeGuid가 기존 본문 NodeGuid와 겹치면 풀기가 InvalidArgument(Error 로그 — 해시라 드물지만 불변식)다.

##### 주소 별칭 표(U14 — PF7e2a)

P를 둔 다른 곳(레벨 배치 override·행, 다른 prefab Q의 중첩 override·교차 행, P variant의 overrides)의 옛 주소 ([N] ++ p, X)는 원형에 그 경로가 없어 고아가 된다. 이 주소를 새 본문 노드로 잇는 것이 별칭이다.

- **형식**: `PrefabAsset::aliases`(ReadOnly, 실행 데이터 — 쿠킹한 레벨의 옛 주소도 해석해야 한다).

  ```cpp
  ROCKS_STRUCT()
  struct PrefabNodeAlias {
      PrefabNodeAddress from;  // 옛 주소(경로가 비지 않는다 — 풀린 중첩 NodeGuid로 시작)
      Guid to;                 // 이 prefab 본문 노드의 NodeGuid(빈 경로)
  };
  ```

  - 정렬은 (from 경로 사전 순, from 노드)이고 같은 from은 하나다.
  - variant(base 있음)와 본문 없는 prefab은 별칭이 없다(별칭은 본문 노드를 가리킨다).
  - 별칭은 구성 칸이 아니다(`HasPrefabComposition`이 보지 않는다). 풀기 뒤 P에 중첩·교차 행·override가 모두 없으면 본문만 있는 해석 길(`ResolvePrefabArchetype`)을 탄다. 그래서 그 길도 별칭을 싣는다. `PrefabArchetypeInput::aliases`를 두고, `CopyPrefabArchetypeInput`이 복사하며, `ResolvePrefabArchetype`이 검증하고 `FinishPrefabArchetype`(부품 `PrefabArchetypeParts::aliases`)이 색인을 짓는다. 펼치기는 본문 층 입력에 별칭을 넘긴다.
- **해석**: `PrefabArchetype::FindNode(path, node)`는 정상 색인을 먼저 본다.
  - 없고 경로가 비지 않았으면 별칭 색인(열쇠 `DerivePrefabAddressEntity(path, node)`)을 본다. 그 열쇠의 별칭 가운데 from 경로·노드가 요청과 같은 것을 찾는다(다른 주소의 우연한 같은 열쇠로 답하지 않는다). 있으면 그 대상 노드 번호다.
  - 주소 Entity는 합성이라 `([Q], AddressEntity([M], X))`와 `([Q, M], X)`가 한 열쇠다(같은 Entity). 그래서 한 열쇠에 같은 대상의 별칭이 여럿일 수 있고 함께 둔다. 한 열쇠의 별칭이 다른 대상이면 한 Entity가 두 노드로 풀리므로 원형 해석이 거부한다(InvalidArgument·`PrefabDuplicateNodeGuid`).
  - 빈 경로 요청은 별칭을 보지 않는다. 그래서 추가 노드 NodeGuid 모호성 검사(`FindNode(guid)`)와 본문 노드 찾기는 바뀌지 않는다.
  - 별칭은 정상 노드보다 뒤다. 별칭 from과 같은 주소의 노드가 원형에 다시 생기면 그 노드가 답이다.
  - 원형은 펼친 별칭 표를 `Aliases()`(from 주소, 대상 노드 번호)로 보인다. 펼치기·명시 표지·정규화가 쓴다.
- **펼친 원형**: 별칭은 층마다 접두를 붙여 올린다.
  - 본문 층은 그 asset의 `aliases`(대상 = (빈 경로, to))다.
  - 접두 S인 층(중첩 배치·추가 중첩·variant 기준·층 원형)은 층 원형의 펼친 별칭 (from, 대상 주소)를 (S ++ from, S ++ 대상 주소)로 올린다.
  - 올린 from이 경로 한도(`MaxPrefabNestingDepth`)를 넘으면 버린다. 풀기 전에는 그 깊이의 주소를 만들 수 없었으므로(입력 경로 한도) 그 별칭을 쓰는 저장 주소는 없다. P가 풀려 얕아진 뒤 더 깊이 중첩한 Q를 해석 불가로 만들지 않는다.
  - 대상은 원형을 다 지은 뒤 정상 색인으로 번호를 찾는다. 층 집합이 대상 노드를 지웠으면 그 별칭은 없는 것으로 둔다(지운 노드를 가리키는 옛 주소는 고아 — 지운 원형 노드 주소와 같은 결과다).
  - 본문만 있는 원형의 별칭 대상이 본문에 없으면 CorruptData(`PrefabNodeTableMismatch`)다. 저장이 대상 있는 별칭만 쓰기 때문이다.
- **검증**(본문 해석 — 패키지에서 읽은 값): from 경로가 비지 않고 `MaxPrefabNestingDepth` 이하이며 원소 0 없음, from·to 노드 0 아님, 정렬·중복 없음, variant·본문 없는 prefab에 별칭 없음. 위반은 CorruptData·CorruptPackage다. 한도 `MaxPrefabNodeAliases`(65536 — 한 prefab의 별칭 수)다.
- **내용 해시**: `ComputePrefabContentRevision`은 별칭이 있을 때만 별칭 칸(표지 + 항목)을 더한다. 별칭 없는 prefab의 해시는 그대로다(기존 쿠킹 결과를 다시 만들지 않는다). 해석 원형 열쇠는 내용 해시에서 오므로 따라 바뀌고, P를 쓰는 Q의 해석 열쇠도 바뀐다(다시 해석·쿠킹). `IsEmptyPrefabAsset`은 영향이 없다(본문 없는 prefab의 별칭은 검증이 거부한다).
- **쿠킹**: 쿠킹 평탄화(PF8)는 asset 별칭이 아니라 층 접두를 올린 펼친 별칭 표 전체를 써야 한다. 쿠킹한 레벨의 옛 주소가 평탄화한 원형에서도 해석되어야 하기 때문이다.
- **쓰는 곳**: 저장물의 주소는 다시 쓰지 않는다. 길은 두 갈래다.
  - spawn 적용(값·key·지우기·추가 노드 parent)과 행 찾기(`FindPrefabNode`)는 `FindNode`의 별칭 해석을 그대로 쓴다.
  - 편집 파이프라인은 입구에서 정규화한 사본을 쓴다(아래 `CanonicalizePrefabOverrideSet`). 주소 동등·주소 Entity 열쇠·경로 머리로 판정하는 곳이 있기 때문이다.
    - 병합(`MergePrefabOverrideSets` — apply 주소를 base 칸에 잇는 `slots` 열쇠가 주소 Entity라, 선언 subobject의 옛 주소와 정규 주소가 이어지지 않는다).
    - Apply plan(`PrefabApplyPlan` — 층을 `instancePath[0]`로 정해 옛 주소가 없는 층 N으로 분류된다).
    - carry(`PrefabOverrideCarry`).
  - 다음 수집(레벨 sync·prefab 저장)이 원형의 정규 주소로 다시 쓴다.
  - Apply 대상 사슬(`StepFrom` — 없는 [N] 행에서 멈춰 P에 닿는다)과 기대 Entity 비교(Actor만)는 그대로 맞다.
- **정규화**: `CanonicalizePrefabOverrideSet(const PrefabArchetype&, const PrefabOverrideSet& in, PrefabOverrideSet& out)`.
  - 원형 노드 주소마다 `FindNode`(별칭 포함)로 찾아 그 노드의 정규 주소(`Paths()[NodePaths()[i]]`, `NodeInfo()[i].node`)로 바꾼다. 찾지 못한 주소(고아)는 그대로 둔다.
  - 두 주소가 한 노드로 풀리면 InvalidArgument(`PrefabAliasCollision`, Error 로그)다.
  - 추가 노드·값·key·지우기 항목은 주소 번호로 가리키므로 그대로이고, 주소 표만 바뀐다. 정렬 규칙(값·key는 주소 번호 순)은 번호가 그대로라 지켜진다.
  - 원형에 별칭이 없으면 그대로 복사한다.
  - 병합(O·S 입력), Apply plan 입력, carry 입력이 쓴다.
- **두 주소 → 한 노드(spawn)**: spawn 적용이 한 집합의 두 원형 노드 주소가 같은 노드로 풀린 것을 보면 Error 로그를 남긴다. 뒤 주소의 항목은 적용하지 않고 검토 진단 `PrefabAliasCollision`으로 `unapplied`에 둔다(조용히 나중 값이 이기게 두지 않는다).
- **교차 행 대상**: 펼치기의 교차 행 쓰기(`WriteCrossReferences`)는 주소 Entity 표로 대상을 찾는다. 찾지 못하면 펼친 별칭 표로 한 번 더 찾는다(from 확인 — `FindNode`와 같은 규칙). Q의 행이 [Pi, N, …]의 선언 subobject를 가리켜도 이어진다.
- **명시 표지**: `PrefabExplicitOverrides`는 노드 열쇠로 주소 Entity만 쥔다(경로가 없다). 선언 subobject가 아닌 노드는 열쇠가 그대로라 고칠 것이 없다. `PrefabExplicitOverrides::ApplyAliases(const PrefabArchetype&)`가 원형의 펼친 별칭을 돌며 표지 열쇠를 `AddressEntity(from)` → `AddressEntity(대상 정규 주소)`로 옮긴다. 두 열쇠가 같으면 건너뛴다. 대상 열쇠에 이미 표지가 있으면 합친다. 편집기는 전파 뒤 바뀐 인스턴스마다 부른다.
- **저장**: `PrefabSaveInput::aliases`(세션이 준다)를 정렬한 사본으로 쓴다.
  - 대상이 이번 본문에 없는 별칭은 버린다. 풀린 노드를 뒤에 지운 경우로, 지운 노드의 옛 주소는 고아가 맞다.
  - 같은 from에 다른 대상이 있거나, from이 달라도 주소 Entity 열쇠가 같은데(합성 주소) 대상이 다르면 InvalidArgument(Error 로그 — 다음 해석이 거부할 저장물이다, 세션 풀기가 미리 거부하므로 계약 위반만 온다)다.
  - variant 저장은 별칭이 비어야 한다(아니면 InvalidArgument — variant 세션은 `Nested()`가 비어 별칭이 생기지 않는다).
  - 본문 없는 저장은 별칭을 모두 버린다(대상이 본문에 없다 — 중첩을 풀고 풀린 Actor를 모두 지운 경우).

##### 세션 풀기(U15 — PF7e2b)

```cpp
// prefab 편집 세션의 중첩 인스턴스 nested를 푼다(16.32.6절).
Result<void> UnpackPrefabSessionNested(PrefabLevelPlacements& placements,
                                       PrefabEditSession& session, PrefabInstanceId nested,
                                       PrefabSessionUnpackResult& out,
                                       AssetDiagnostic* failure = nullptr) noexcept;

// state(풀기의 before)로 되돌린다(같은 handle — 세션 자리·대응표·별칭도 되돌린다).
Result<void> RestorePrefabSessionUnpack(PrefabLevelPlacements& placements,
                                        PrefabEditSession& session,
                                        PrefabSessionUnpackState& state,
                                        PrefabSessionUnpackRestoreResult& out,
                                        AssetDiagnostic* failure = nullptr) noexcept;
```

- **대상**: `session.Nested()`의 원소만이다. 아니면 InvalidArgument다. `Variant()` 세션은 `Nested()`가 비므로 늘 InvalidArgument다(U2). 편집 World·편집기 구성이 아니면 Unsupported다.
- **본체**: PF7e1과 같은 핵심을 쓴다(검사·Settle → 모으기 → 떼기 → 출처 → 굽기 마지막). 핵심을 내부 함수로 모아 레벨 풀기와 함께 쓴다.
  - 세션 중첩 root의 앵커는 중첩 transform이고, 더 깊은 중첩은 경로 frame이다. 구우면 본문 relative가 된다.
- **모으기에 더하는 것**(바꾸기 전 — 실패하면 아무것도 바뀌지 않는다):
  - 새 NodeGuid 계산과 대응표·별칭 용량 확보.
  - 새 NodeGuid 충돌 검사: 세션 본문 NodeGuid(Actor `entityGuid`, 대응표 값, 그 아래 선언 subobject — 소유 NodeGuid에서 파생)·이번 새 NodeGuid끼리. 세션 `actors_`의 이미 파괴된 Actor는 건너뛴다(세션은 Actor 목록 변경을 따라가지 않고, 그 Actor는 저장되지 않는다).
  - 풀린 Actor의 `entityGuid`가 파생값 `DerivePrefabEntityId(N, NodeEntity)`와 다르면 InvalidArgument(Error 로그)다. 다른 인스턴스의 옛 주소 Entity가 이어지지 않기 때문이다.
  - 별칭 충돌 검사: 이번 별칭의 from 주소 Entity 열쇠에 세션 `aliases_`(또는 이번 별칭)가 다른 대상으로 있으면 InvalidArgument(Error 로그). 같은 from·같은 대상이면 더하지 않고, 다른 from·같은 대상(합성 주소)은 더한다.
- **세션 갱신**(떼기 뒤·굽기 전 — 실패 없는 단계):
  - `nested_`에서 N을 뺀다(자리 번호는 undo 상태에 둔다).
  - N의 산 Actor를 `actors_` 끝에 붙인다(추적 항목 `actors` 순).
  - 선언 subobject가 아닌 Actor 아닌 노드의 새 NodeGuid를 대응표 `nodes_`에 넣는다.
  - 별칭 `aliases_` 끝에 덧붙인다(세션 별칭은 덧붙이기만 한다 — 정렬은 저장 사본에서 한다. 그래서 undo가 "더하기 전 수로 줄이기"다).
    - N 원형(`record.archetype`) 노드마다 (([N] ++ p, X) → 새 NodeGuid).
    - N 집합 추가 Object 노드와 그 선언 subobject마다 (([N], G 또는 `PrefabSubobjectNodeGuid(G, id)`) → 새 NodeGuid).
    - N 원형의 펼친 별칭마다 (([N] ++ from), 대상 노드의 새 NodeGuid). N이 전에 푼 중첩의 옛 주소도 P 수준으로 잇는다(합성). 경로 한도를 넘는 것은 버린다(위와 같은 근거).
    - 지운 원형 노드(N 집합 `removed`)는 노드가 없어 별칭도 없다.
- **세션 별칭의 시작**: 열기가 저장물 `aliases`를 세션에 복사한다. 그래서 다시 저장해도 지난 풀기의 별칭이 남는다. `SaveInput`이 `aliases`로 준다.
- **버리는 것**: N 집합의 적용하지 못한 항목(`unapplied`) — 결과에 수와 Warning(U7과 같다).
- **undo 상태**(`PrefabSessionUnpackState`): PF7e1 `PrefabUnpackState`에 다음을 더한다.
  - `nested_` 자리 번호
  - 붙인 Actor 수
  - 대응표에 넣은 handle
  - 별칭을 더하기 전 수
- **되돌리기**: 핵심 되돌리기(확인 → `AttachInstance` → 출처 → 앵커)로 새 id를 얻는다. 그 뒤 세션을 고친다.
  - 확인 단계에 더한다: `actors_` 끝이 붙인 Actor들이고, `aliases_` 수가 더한 뒤 수와 같으며, 대응표에 넣은 칸이 아직 넣은 값이다(아니면 상태 어긋남 InvalidArgument).
  - `nested_`의 같은 자리에 새 id를 넣는다.
  - `actors_` 끝의 붙인 Actor를 뺀다.
  - 대응표에서 넣은 handle을 뺀다.
  - 별칭을 더하기 전 수로 줄인다.
  - 풀어 둔 동안 중첩 원형이 저장됐으면 전파가 이 인스턴스를 건너뛰었다(PF7e1 U9와 같다). 그래서 세션을 고친 뒤 세션 인스턴스 전파 `RebasePrefabEditInstance(session, placements, 새 id, capture{guids = session.Guids()})`를 잇는다(키가 같으면 바꾸지 않는다). 결과는 `out.rebase`이고 실패는 Warning이다(되돌리기는 끝났다). 다시 spawn하면 세션 자리가 새 id가 된다.
- **한계(주의)**: 풀고 P를 저장한 사이에 레벨이 다시 수집되면 그 주소는 정규 주소 ([], Y)가 된다. 그 뒤 undo로 N을 되살려 P를 다시 저장하면 그 레벨 주소는 고아다(역별칭이 없다). 편집기 undo가 에셋 저장을 넘지 않는 한 생기지 않는다.
- **세션 저장**: 풀린 Actor는 `actors_`에 있어 본문 root로 저장된다.
  - P의 교차 행 가운데 N 대상인 것은 열 때 이미 본문 참조로 적용됐다. 풀린 뒤 저장에서는 본문 안 참조가 되어 행이 자연히 빠진다.
  - 다른 중첩 M의 override는 M 원형 상대 주소라 형제 N을 가리킬 수 없다(행은 P 본문 referrer만 — 구성 검증). 그래서 이 경우는 없다.
  - `nested`는 N 없이 저장된다.
  - `aliases`가 써진다.

##### 시험(PF7e2)

- PF7e2a(Prefab):
  - 별칭 해석: 옛 주소가 별칭으로 본문 노드를 찾는다. 빈 경로·다른 노드는 찾지 않는다. 같은 주소의 정상 노드가 먼저다.
  - 검증: 정렬·중복·빈 경로·0·variant 별칭·대상 없음이 CorruptData다.
  - 펼친 원형: Q가 P를 중첩하면 [Pi] ++ 별칭이 해석된다. 층 집합이 대상을 지우면 별칭이 없다. 경로 한도를 넘는 올린 별칭은 버린다.
  - 본문만 있는 해석 길도 별칭을 싣는다.
  - 내용 해시: 별칭 없는 prefab은 해시가 같고, 별칭을 더하면 바뀐다.
  - spawn: 옛 주소 값·key·지우기·추가 노드 parent가 적용된다. 두 주소가 한 노드면 뒤 주소 항목이 `PrefabAliasCollision`으로 `unapplied`다.
  - `CanonicalizePrefabOverrideSet`: 옛 주소가 정규 주소가 되고 고아는 그대로이며 충돌은 InvalidArgument다.
  - 교차 행: 선언 subobject 옛 대상이 이어진다.
- PF7e2b(PrefabEditor):
  - 세션 풀기: 같은 handle·Entity이고 출처 Default·앵커가 구워진다. 세션 `Nested()`에서 빠지고 `Actors()`에 붙고 대응표·별칭이 찬다.
  - 저장·다시 열기: N이 본문이 되고 별칭이 저장된다. Actor·Component·선언 subobject·추가 노드(와 그 선언 subobject) NodeGuid가 U13 규칙이다.
  - 다른 인스턴스: P를 둔 레벨 배치의 선언 subobject 값 override가 전파 뒤 별칭으로 맞고 Entity가 같으며, 다음 수집은 정규 주소로 쓴다. 항목 종류별(값·지우기·추가 노드 parent·key) 별칭 적용과 Q가 P를 중첩한 [Pi] ++ 별칭은 PF7e2a 시험(spawn 적용·펼친 원형)이 같은 `FindNode` 길로 덮는다.
  - 층 원형 N: 추가 중첩 [N, G, …] 노드도 별칭으로 이어진다.
  - 합성: N이 전에 푼 중첩의 옛 주소가 P 수준에서도 해석된다.
  - 병합·Apply: 수집이 늘 정규 주소로 쓰므로 Apply 계획 입력에 옛 주소는 생기지 않는다. 입구 정규화는 PF7e2a `PrefabAlias_CanonicalizeOverrideSet`이 덮는다.
  - 명시 표지 `ApplyAliases`: 전파 뒤 부르면 선언 subobject 옛 주소 표지가 정규 주소로 옮겨진다.
  - 되돌리기: 세션 자리·대응표·별칭이 되돌아오고 다시 저장한 byte가 풀기 전과 같다.
  - 거부: 세션 원소 아님·variant 세션·편집 World 아님·별칭 충돌.
  - 합성 주소: 한 열쇠의 같은 대상 별칭 둘이 각자 찾히고, 다른 대상이면 거부한다(Prefab).

#### 16.32.7 시험(PF7e1)

World(`WorldActorListTests.cpp`·`WorldComponentAnchorBakeTests.cpp`):

- `World_MoveActorsToListPlacedAndBack`: 옮기면 목록·위치·장부 칸이 바뀌고 통지가 없다. 편집 World `actors` 순서가 지켜진다. 되돌리면 장부 칸과 함께 실행 중 생성 목록 끝에 붙는다. 옮긴 뒤 파괴의 목록 떼기가 맞는 원소를 뗀다.
- `World_MoveActorsToListRejects`: 다음은 모두 실패이고 아무것도 바뀌지 않는다.
  - 게임 World·Created·Shutdown 뒤
  - hook 안(Subsystem Initialize)
  - 파괴 대기 Actor·파괴 대기 Level
  - Level 섞임·중복·이미 그 목록·기록 없는 handle
  - Placed인데 장부 칸·ledgerInstance만·장부 없음
- `World_BakeComponentAnchor`: 앵커·frame이 있는 root와 root 아닌 Component를 구우면 월드 행렬이 그대로이고 앵커가 없으며 Transform 통지는 한 번이다. 절대 위치·회전·scale root도 월드가 같다. 항등 앵커는 relative bit가 같다. shear는 Unsupported이고 바뀌지 않는다. `RestoreComponentAnchor`는 옛 relative·앵커·frame을 되살리고 앵커가 있으면 InvalidArgument다.
- `World_BakeComponentAnchorObserverReanchors`: 굽기 통지 안 관찰자는 최종 월드 행렬(굽기 전과 같다)을 본다. 관찰자가 앵커를 다시 걸면 InvalidArgument이고 그 앵커가 남는다.

Prefab(`PrefabUnpackRecordTests.cpp`):

- `PrefabWorld_DetachAndAttachInstance`: 떼면 `FindInstance`·`InstanceOf`가 무효, `LiveActors`가 줄고(같은 원형의 다른 인스턴스는 그대로) 목록이 옮겨진다. 일부 Actor를 지운 인스턴스(liveActors < actors)도 산 Actor만 옮긴다. 다시 넣으면 새 id, 계수·장부 칸이 되살아난다. 풀린 Actor는 `DestroyActor`가 받고 다시 넣은 뒤에는 거부한다.
- `PrefabWorld_AttachRejectsKeyInUse`: 같은 열쇠 항목이 있으면 AlreadyExists이고 detached가 그대로다. 파괴 대기 Actor면 Destroyed이고 기존 자리 계수는 그대로, 새로 만든 자리는 비운다.

PrefabEditor(`PrefabSpawnLeaseTests.cpp` — lease 장면, 편집 World):

- `PrefabWorld_DetachKeepsLeaseCopy`: lease를 쥔 자리에서 떼면 사본이 남는다. lease 없는 자리에 다시 넣으면 사본을 채운다. 다른 인스턴스가 남아도 다시 떼면 사본을 돌려받는다. 그 인스턴스가 사라져 자리가 lease를 반납해도 사본이 상주를 붙잡고 다시 넣기가 lease를 쥔다. `Acquire` 뒤 실패하면 채운 lease를 비우고 사본은 detached에 남는다.

PrefabEditor(`PrefabUnpackTests.cpp`):

- `PrefabUnpack_KeepsIdentity`: handle·이름·`entityGuid`·World Entity ID가 그대로다.
- `PrefabUnpack_OriginsBecomeDefault`: PrefabNode·InstanceAdded는 Default가 되고 ClassSubobject는 그대로다. 중첩 인스턴스 노드도 바뀐다.
- `PrefabUnpack_BakesAnchors`: 월드 행렬이 그대로이고 앵커가 없다(중첩 경로 frame root 포함).
- `PrefabUnpack_ShearRejects`: 아무것도 바뀌지 않는다.
- `PrefabUnpack_LevelSaveRoundTrip`: 저장 뒤 배치 원소가 없고 Actor가 본문에 있다. 다시 읽으면 Entity·Transform이 같다.
- `PrefabUnpack_DropsUnapplied`: 고아 항목 수가 결과에 있다.
- `PrefabUnpack_RestoreRoundTrip`: 되돌리면 항목 값·앵커·출처·목록·계수가 같고, sync 기록 byte가 풀기 전과 같다. 다시 풀기(redo) 뒤 저장 byte가 첫 풀기와 같다.
- `PrefabUnpack_RestoreRejectsDrift`: 구운 root가 움직임·앵커 있음·출처 다름·부분 트리에 Component 더함·목록 끝이 다름·Actor 파괴면 실패이고 그대로다. 어긋남을 되돌리면 되돌리기가 된다(열쇠 재사용은 `PrefabWorld_AttachRejectsKeyInUse`).
- `PrefabUnpack_RestoreRollsBackAnchorFailure`: 관찰자가 다음 Component에 앵커를 걸어 되쓰기가 실패하면 그 오류이고, 항목을 다시 떼고 출처가 Default이며 앞서 되쓴 앵커는 다시 구워진다(월드 같음). 원인을 치우면 되돌리기가 된다.
- `PrefabUnpack_RestoreRebases`: 풀어 둔 동안 원형을 다시 저장하면 Restore가 전파해 새 원형 값이다.
- `PrefabUnpack_Rejects`: 다음은 거부된다.
  - 세션 원소·null 세션
  - 편집 World가 아님(Tryout — 풀기·되돌리기)·빈 state 되돌리기
  - 낡은 id(StaleHandle)·무효 id(Unsupported)
- `PrefabUnpack_LayeredInstance`: 추가 중첩 인스턴스를 풀면 저장할 수 있다.
- `PrefabUnpack_AttachedInstance`: 부착 부모 기준 앵커를 굽고 부모는 그대로다. 부모가 본문 Actor면 풀린 뒤 저장되고, 다른 추적 인스턴스의 Component면 그 인스턴스도 풀어야 저장된다(U8).

#### 16.32.8 PF7e1 구현 메모(개정 126)

- **World**: `MoveActorsToList`는 `WorldActorLists.cpp`, 앵커 굽기·되쓰기는 `WorldComponentAnchorBake.cpp`다.
  - 굽기는 앵커 표지(`anchored_`)를 먼저 내리고 생성 setter로 relative를 쓴 뒤 표를 지운다. 쓰기가 실패하면 표지만 되돌린다(표를 다시 넣는 할당이 없다). 되쓰기는 표를 먼저 넣고(할당) 표지를 올린 뒤 쓴다. 쓰기의 Transform 효과는 `SetRelativeTransform`처럼 잡아 두었다가 한 번 낸다.
  - 쓰였는데 통지가 실패한 경우는 굽기·되쓰기가 끝났으므로 Warning 로그 뒤 성공이다. 오류로 돌려주면 Unpack은 끝난 굽기를 실패로 세고, Restore 되돌림은 그 칸을 앵커 있는 채 남긴다(`SetRelativeTransform`은 오류를 돌려주지만 여기서는 그 이유가 없다).
  - 통지 안 관찰자가 앵커를 다시 걸면(계약 위반) 굽기는 그 앵커를 지우지 않고 InvalidArgument다(표지와 표가 어긋나지 않게).
  - `MoveActorsToList`의 Level 배열 한도는 `AddReference`가 막는다(붙인 것을 떼고 그 오류).
- **Unpack은 계산한 값을 그대로 쓴다**: 2단계에서 `ComputeComponentAnchorBake`로 얻은 값을 5단계에서 `BakeComponentAnchor(component, &baked)`로 쓴다. 다시 계산하지 않으므로 되돌리기의 "relative = 구운 값" 확인이 bit로 맞는다.
- **AttachInstance의 lease 채움**: 이미 있는 사용 자리에 lease가 없고 떼기 사본이 있으면 `Acquire`가 사본을 채운다. 뒤 단계가 실패하면 그 채움도 지운다. 기존 자리는 계수가 0보다 크다는 전제다(spawn 도중에는 부르지 않는다).
- **떼기의 lease 사본**: 처음에는 계수가 0이 될 때만 사본을 떴다. 그러면 채운 lease를 다시 떼기가 돌려받지 못하고, 풀어 둔 동안 다른 인스턴스가 사라지면 되돌리기가 상주를 잃는다. 그래서 자리가 lease를 쥐면 늘 사본을 뜬다.
- **열쇠 충돌 시험**: 같은 instanceGuid로 새로 spawn하면 풀린 Actor와 Entity가 겹쳐 편입이 먼저 거부한다. 그래서 `PrefabWorld_AttachRejectsKeyInUse`는 떼어 낸 record의 열쇠를 다른 항목 열쇠로 바꿔 만든다.
- **시험이 닿지 않는 길**:
  - 쓰였는데 통지만 실패한 경우. 통지 실패는 관찰자 Resolve 오류 정도라 주입할 수 없다.
  - Restore 되돌림의 다시 떼기 실패.
  - 추적 노드가 Actor 부분 트리 밖에 있는 경우. 객체를 부분 트리 밖으로 옮기는 API가 없다.
  - 되쓰기 할당 실패. 관찰자 계약 위반 경로(`PrefabUnpack_RestoreRollsBackAnchorFailure`)가 같은 되돌림을 지난다.
- 시험: World 다섯(`WorldActorListTests.cpp` 둘, `WorldComponentAnchorBakeTests.cpp` 셋), Prefab 둘(`PrefabUnpackRecordTests.cpp`), PrefabEditor 열넷(`PrefabUnpackTests.cpp` 열셋, `PrefabSpawnLeaseTests.cpp` 하나). 회귀: Prefab 547·ComponentAnchor 7·World_Adopt 10·LevelPlacement 13.

#### 16.32.9 PF7e2a 구현 메모(개정 128)

- **형식**: `PrefabNodeAlias`(Prefab.rocksids 등록)와 `PrefabAsset::aliases`(ReadOnly, `MaxElements = 65536` = `MaxPrefabNodeAliases`), 진단 `PrefabAliasCollision`(AssetRuntime 이름 표 포함)이다.
- **원형**: `PrefabArchetypeInput::aliases`·`CopyPrefabArchetypeInput` 복사, 부품 `PrefabArchetypeParts::aliases`(from → 대상 주소)와 `aliasTargetsRequired`다.
  - 본문만 있는 해석은 대상 없는 별칭이 CorruptData·`PrefabNodeTableMismatch`이고, 펼친 원형은 그 별칭을 버린다.
  - Finish가 대상을 정상 색인으로 번호로 바꾸고 별칭 색인(from 주소 Entity → 별칭)을 짓는다. 정상 노드에 가려진 별칭(from과 같은 주소의 정상 노드)은 표에 넣지 않는다 — `Aliases()`를 쓰는 표지 옮기기·층 올리기가 정상 노드 표지를 옮기지 않는다. 한 주소 Entity에 별칭 둘(같은 from 반복 포함 — 본문 별칭 from 머리가 지금 배치 instanceGuid인 도구 밖 데이터)은 InvalidArgument·`PrefabDuplicateNodeGuid`와 Error 로그다. PF7e2b에서 대상이 같으면 함께 두도록 고쳤다(16.32.10절 합성 주소).
  - 공개 `Aliases()`·`NodeAddress(node, out)`(정규 주소)를 더했다.
- **검증 위치**: 형식 검사 `CheckPrefabAssetAliases`(Private `PrefabAlias.cpp`)는 본문 해석(`ResolvePrefabArchetype`)과 펼치기 입력(`BuildLayers` — variant·본문 없는 입력)이 부른다. 둘 다 CorruptData·`CorruptPackage`다.
- **펼치기**: 경로 표 뒤 `BuildAliases`가 층마다 `AppendPrefabLayerAliasParts`(층 원형 별칭을 접두로 올림 — 대상도 접두 ++ 정규 주소)를 모은다. 교차 행 쓰기는 이 표를 from 확인과 함께 다시 찾는다.
- **내용 해시**: `PrefabCompositionView::aliases`가 늘었다. 별칭이 있으면 표지 1 byte(1) + 수 + 원소(from 경로·노드, to)다. `ComputePrefabNormalizedRevision`의 구성 판정과 복제 hook(`DuplicatePrefab`)도 별칭을 본다. 저장(`SavePrefab`)은 PF7e2b까지 빈 별칭을 넘긴다(PF7e2b에서 연결 — 16.32.10절).
- **spawn**: 계획(`BuildOverridePlan`)이 층 원형에 별칭이 있을 때만 두 주소 겹침을 본다(`OverridePlan::collided` — 뒤 주소는 MissingNode). 적용은 그 주소의 고아 진단을 `PrefabAliasCollision`으로 바꾸고, 부모가 겹친 추가 노드와 겹친 주소의 삭제 항목도 같은 진단이다. 셋 다 `unapplied`에 들고 Cooked는 거부한다.
- **정규화**: 공개 `Prefab/PrefabAlias.h`의 `PrefabNodeAliasLess`(별칭 정렬)·`CanonicalizePrefabOverrideSet`(실패 진단 `failure` 선택 인자 — 겹침이면 out은 빈 집합)다.
  - 병합·빼기(`MergePrefabOverrideSets`·`SubtractPrefabOverrideSet`)는 층 원형에 별칭이 있을 때 두 입력을 정규화한 사본을 쓴다.
  - Apply plan은 분류 전에 수집 결과를 정규화한다. 수집은 원형 노드를 정규 주소로 쓰고 carry가 정규화하므로 보통 그대로지만, 계약을 입구에서 맞춘다.
  - carry(`PrefabCarry::Prepare`)는 원형에 별칭이 있을 때 옛 집합을 정규화한 사본(`canonical_`)을 쓴다. 겹침은 거부하지 않고(`CanonicalizePrefabOverrideSet`의 `collided` 표시) 뒤 주소(spawn이 `PrefabAliasCollision`으로 `unapplied`에 둔 주소)의 항목을 옮기지 않는다 — 빼는 층 안 주소처럼 번호 0이고 정규화가 Error 로그를 남긴다. 겹친 집합 때문에 레벨 수집·저장이 막히지 않는다. Apply plan은 겹침을 거부한다(사용자가 고를 항목이 둘이다).
- **명시 표지**: `PrefabExplicitOverrides::ApplyAliases`를 PF7e2a에 넣었다. 대상이 비면 항목을 옮기고, 있으면 단위·key를 합친다(할당이 모두 끝난 뒤 바꾼다). 전파 뒤 호출 연결은 PF7e2b 세션 풀기와 함께다.
- **PF7e2b 넘김**: 저장이 별칭을 넘기기 시작하면 `SavePrefab`의 본문만 해시 길은 별칭이 없을 때만 탄다(조건을 미리 넣었다 — 별칭이 있으면 구성 해시 `MakePrefabCompositionView` 기준과 같은 길). 추가 노드의 선언 subobject 별칭도 PF7e2b다.
- 시험: Prefab 열(`PrefabAliasTests.cpp` — 해석, 검증 열한 경우, 펼친 원형 올리기·지운 대상·한도, 정상 노드 먼저·가려진 별칭 빠짐, 본문만 길, 해시, spawn 적용·겹침, 정규화·`collided` 표시, 교차 행 선언 subobject), PrefabEditor 하나(`PrefabExplicitOverrides_ApplyAliasesMovesMarks`). 회귀: Prefab 561·PackageLoad 4·LevelPlacement 13.

#### 16.32.10 PF7e2b 구현 메모(개정 129)

- **핵심 나누기**: PF7e1 본체를 `Private/PrefabUnpackCore.h`(`CollectPrefabUnpack`·`DetachPrefabUnpack`·`BakePrefabUnpack`·`CheckPrefabUnpackRestore`·`ApplyPrefabUnpackRestore` 등)로 옮겨 레벨 풀기와 세션 풀기가 함께 쓴다. 레벨 풀기의 동작은 그대로다. 세션 풀기는 `Private/PrefabSessionUnpack.cpp`(세션 friend `PrefabSessionUnpackAccess`)다.
- **새 NodeGuid 계산**(모으기 뒤·떼기 전):
  - 원형 노드는 `DerivePrefabEntityId(N, NodeEntity(i))`이고, Actor면 그 Actor `entityGuid`(같은 값)이며 대응표에 넣지 않는다.
  - 집합 추가 Object 노드 G는 `DerivePrefabEntityId(N, G)`다.
  - 선언 subobject는 부분 트리(Outer가 먼저)를 돌며 소유 노드의 새 NodeGuid에서 `PrefabSubobjectNodeGuid(소유 새 값, id)`다. id는 원형 노드 정보에서, 추가 노드의 선언 subobject는 소유 스키마의 `EffectiveToolName`과 자식 이름 대조로 얻는다. 소유가 풀린 노드가 아니면(세션에서 더한 객체) 건너뛴다.
- **대응표**: `nodes_`에 이미 칸이 있던 handle(세션이 대응을 쥔 추가 노드)은 옛 값을 undo 상태(`PrefabSessionUnpackNode::previous`)에 두고 덮는다. 되돌리기가 옛 값을 다시 넣거나 칸을 지운다.
- **합성 주소의 별칭 사슬**: `([Q], AddressEntity([M], X))`와 `([Q, M], X)`는 주소 Entity가 같고 같은 노드를 뜻한다. P가 전에 푼 M의 별칭을 Q 풀기가 접두를 붙여 올리면 이 두 from이 한 열쇠에 온다. 그래서 별칭 색인은 한 열쇠에 같은 대상의 별칭 여럿을 사슬(`aliasNext_`)로 둔다. 원형 `Finish`·펼치기 교차 행 표·세션 풀기가 같은 규칙이다.
  - 같은 열쇠에 다른 대상이 오면 거부한다(원형: InvalidArgument·`PrefabDuplicateNodeGuid`, 세션 풀기: InvalidArgument). 같은 from·같은 대상은 하나로 둔다.
  - 찾기는 사슬을 돌며 from이 요청과 같은 별칭을 답한다.
- **저장**: `PrefabSaveInput::aliases`를 `BuildSaveAliases`가 정리한다. 검사(from 경로·0·김이) → 대상이 본문에 없는 별칭 버림(본문 없는 저장은 모두) → 정렬 → 같은 from·같은 대상 합침, 같은 from·다른 대상 InvalidArgument → 주소 Entity 열쇠마다 대상 하나(아니면 InvalidArgument) → 한도 `MaxPrefabNodeAliases` 넘음 CapacityExceeded 순이다. variant 저장에 별칭이 있으면 InvalidArgument(Error 로그)다.
- **리뷰 반영**: 본문 없는 저장은 별칭을 거부하지 않고 버린다(풀고 모두 지운 세션이 저장을 못 하던 문제). 저장이 열쇠 단위 대상 하나를 본다. 충돌 검사가 본문 선언 subobject NodeGuid를 넣고 세션 Actor Entity 읽기 실패(파괴 외)를 오류로 돌린다. 풀린 Actor Entity와 파생값을 대조한다. 되돌리기가 대응표 칸 값을 확인한다(`PrefabSessionUnpackNode::fresh`). 사슬 끝 상수는 공개 `PrefabArchetype::AliasChainEnd`, 경로 비교는 공개 `SamePrefabInstancePath`(`Prefab/PrefabAlias.h`) 하나다. 원형 선언 subobject 별칭 경로는 원형 경로 번호다.
- **열기**: `OpenAsset`이 저장물 `aliases`를 spawn 전에 깊이 복사해 두었다가 성공하면 세션에 옮긴다.
- **명시 표지 호출**: 표지(`PrefabExplicitOverrides`)는 편집기가 인스턴스마다 쥐고 엔진 전파는 표지를 받지 않는다. 그래서 `ApplyAliases`는 표지를 쥔 쪽이 전파(`PrefabRebaseResult::rebased`) 뒤 새 원형으로 부른다(여러 번 불러도 같다). 엔진 안에서 표지를 받는 Apply·Make variant는 저장한 prefab의 별칭을 바꾸지 않으므로 부를 곳이 없다. 끝-끝 시험이 이 흐름(전파 → `ApplyAliases` → 정규 주소 표지)을 확인한다.
- **byte 비교 공용화**: unity 묶음이 바뀌며 `BytesLess`·`SameBytes`가 겹쳐, `PrefabOverrideOrder.h`의 `OverrideBytesLess`·`OverrideSameBytes`를 쓰게 했다(InPlaceUpdate·OverrideCarry·OverrideCollect).
- 시험: Prefab 하나(`PrefabAlias_ComposedKeysShareTarget` — 합성 열쇠 둘이 각자 찾음·다른 from은 없음·다른 대상 거부), PrefabEditor 열하나(`PrefabSessionUnpackTests.cpp` — 풀기·저장·다시 열기, 되돌리기 왕복, 거부, 저장 별칭 규칙(합성 열쇠 다른 대상·본문 없는 저장 버림), 풀고 지운 저장, 합성, 층 원형 N, 레벨 배치의 옛 주소 선언 subobject 값·Entity·명시 표지, 추가 노드(추가 Actor·그 선언 subobject·추가 Component, 대응표 옛 값 되돌림·칸 어긋남 거부), 되돌리기 순서 어긋남, 굽기 실패 뒤 상태). 회귀: Prefab 573·PackageLoad 4·LevelPlacement 13.
